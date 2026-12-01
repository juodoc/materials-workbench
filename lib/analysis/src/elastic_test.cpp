#include <wb/analysis/elastic_test.hpp>

#include <mfem.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>

namespace wb::analysis {
namespace {
using model::CellIndex;
using model::Vec3;
using Hex = std::array<int, 8>;

struct Topology {
    std::vector<CellIndex> vertices;
    std::vector<Hex> hexes;
    std::vector<std::size_t> component_ends;
};

void validate(const ElasticTestSpec& spec) {
    spec.grid.validate();
    spec.material.validate();
    const auto count = spec.grid.cell_count();
    if (spec.occupancy.size() != count ||
        !std::ranges::all_of(spec.occupancy, [](double x) { return x >= 0 && x <= 1; }) ||
        !(spec.occupancy_threshold > 0 && spec.occupancy_threshold <= 1) ||
        !std::isfinite(spec.left_displacement.si_value()) ||
        !std::isfinite(spec.right_displacement.si_value()) ||
        !std::isfinite((spec.right_displacement - spec.left_displacement).si_value()))
        throw std::invalid_argument("Invalid elastic specimen occupancy, threshold or grips");
}

// Cells meeting only at an edge or a corner belong to separate solids. Use a separate
// vertex map for each face-connected component so a shared coordinate cannot weld them.
Topology occupied_mesh(const ElasticTestSpec& spec) {
    constexpr std::array<CellIndex, 8> offsets{
        {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}}};
    Topology out;
    std::vector<bool> visited(spec.occupancy.size());
    const auto& g = spec.grid;
    for (std::size_t i = 0; i < visited.size(); ++i) {
        if (visited[i] || spec.occupancy[i] < spec.occupancy_threshold)
            continue;
        const CellIndex seed{i % g.shape[0], (i / g.shape[0]) % g.shape[1],
                             (i / g.shape[0]) / g.shape[1]};
        std::map<CellIndex, int> ids;
        std::vector<CellIndex> work{seed};
        visited[i] = true;
        for (std::size_t j = 0; j < work.size(); ++j) {
            const auto cell = work[j];
            Hex element{};
            for (std::size_t k = 0; k < offsets.size(); ++k) {
                CellIndex point{};
                for (std::size_t d = 0; d < 3; ++d)
                    point[d] = cell[d] + offsets[k][d];
                if (out.vertices.size() >= std::numeric_limits<int>::max() / 3)
                    throw std::invalid_argument("Mesh exceeds backend degree-of-freedom range");
                const auto [it, inserted] =
                    ids.try_emplace(point, static_cast<int>(out.vertices.size()));
                if (inserted)
                    out.vertices.push_back(point);
                element[k] = it->second;
            }
            if (out.hexes.size() >= std::numeric_limits<int>::max() / 12)
                throw std::invalid_argument("Mesh exceeds backend connectivity range");
            out.hexes.push_back(element);
            for (std::size_t d = 0; d < 3; ++d) {
                for (int sign : {-1, 1}) {
                    auto neighbor = cell;
                    if ((sign < 0 && cell[d] == 0) || (sign > 0 && cell[d] == g.shape[d] - 1))
                        continue;
                    if (sign < 0)
                        --neighbor[d];
                    else
                        ++neighbor[d];
                    const auto n = g.offset(neighbor);
                    if (!visited[n] && spec.occupancy[n] >= spec.occupancy_threshold) {
                        visited[n] = true;
                        work.push_back(neighbor);
                    }
                }
            }
        }
        out.component_ends.push_back(out.vertices.size());
    }
    if (out.hexes.empty())
        throw std::invalid_argument("The threshold selected an empty specimen");
    return out;
}

Vec3 local_point(const CellIndex& index, const model::GridGeometry& grid) {
    return {static_cast<double>(index[0]) * grid.spacing[0],
            static_cast<double>(index[1]) * grid.spacing[1],
            static_cast<double>(index[2]) * grid.spacing[2]};
}

bool restrained(const CellIndex& point, std::size_t axis, const model::GridGeometry& grid) {
    return point[axis] == 0 || (axis == 0 && point[0] == grid.shape[0]);
}

// Each row evaluates one constrained displacement component of t + omega cross x.
// Modified Gram-Schmidt on six columns tests independent restraints on each component.
int restraint_rank(const Topology& mesh, std::size_t begin, std::size_t end,
                   const model::GridGeometry& grid) {
    using Row = std::array<double, 6>;
    std::array<Row, 6> basis{};
    int rank = 0;
    const auto origin = local_point(mesh.vertices[begin], grid);
    double length = 0;
    for (std::size_t i = begin; i < end; ++i) {
        const auto point = local_point(mesh.vertices[i], grid);
        for (std::size_t d = 0; d < 3; ++d)
            length = std::max(length, std::abs(point[d] - origin[d]));
    }
    for (std::size_t i = begin; i < end && rank < 6; ++i) {
        auto p = local_point(mesh.vertices[i], grid);
        for (std::size_t d = 0; d < 3; ++d)
            p[d] = (p[d] - origin[d]) / length;
        const std::array<Row, 3> rows{
            {{1, 0, 0, 0, p[2], -p[1]}, {0, 1, 0, -p[2], 0, p[0]}, {0, 0, 1, p[1], -p[0], 0}}};
        for (std::size_t d = 0; d < 3 && rank < 6; ++d) {
            if (!restrained(mesh.vertices[i], d, grid))
                continue;
            auto row = rows[d];
            for (int k = 0; k < rank; ++k) {
                const auto& q = basis[k];
                const double projection = std::inner_product(row.begin(), row.end(), q.begin(), 0.);
                for (std::size_t j = 0; j < row.size(); ++j)
                    row[j] -= projection * q[j];
            }
            const double norm =
                std::sqrt(std::inner_product(row.begin(), row.end(), row.begin(), 0.));
            if (norm > 1e-12) {
                for (auto& x : row)
                    x /= norm;
                basis[rank++] = row;
            }
        }
    }
    return rank;
}

ElasticSolution solve(const ElasticTestSpec& spec, const Topology& topology) {
    const auto& grid = spec.grid;
    mfem::Mesh mesh(3, static_cast<int>(topology.vertices.size()),
                    static_cast<int>(topology.hexes.size()));
    for (const auto& v : topology.vertices)
        mesh.AddVertex(local_point(v, grid).data());
    for (const auto& hex : topology.hexes)
        mesh.AddHex(hex.data());
    mesh.FinalizeHexMesh(1, 0, true);

    mfem::H1_FECollection elements(1, 3);
    mfem::FiniteElementSpace space(&mesh, &elements, 3);
    const auto e = spec.material.young_modulus.value.si_value();
    const auto nu = spec.material.poisson_ratio;
    mfem::ConstantCoefficient mu(e / (2 * (1 + nu))), lambda(e * nu / ((1 + nu) * (1 - 2 * nu)));
    mfem::BilinearForm form(&space);
    form.AddDomainIntegrator(new mfem::ElasticityIntegrator(lambda, mu));
    form.Assemble();
    form.Finalize(0);
    const auto& original = form.SpMat();
    mfem::SparseMatrix system(original);
    const int size = space.GetVSize();
    mfem::Vector rhs(size), displacement(size), reactions(size);
    rhs = 0.;
    displacement = 0.;
    std::vector<std::array<int, 3>> vertex_dofs(topology.vertices.size());
    std::vector<bool> fixed(size);
    mfem::Array<int> scalar_dofs;
    for (int i = 0; i < mesh.GetNV(); ++i) {
        space.GetVertexDofs(i, scalar_dofs);
        const auto& point = topology.vertices[i];
        for (int d = 0; d < 3; ++d) {
            const int dof = space.DofToVDof(scalar_dofs[0], d);
            vertex_dofs[i][d] = dof;
            if (restrained(point, d, grid)) {
                const double prescribed =
                    d == 0 ? (point[0] == 0 ? spec.left_displacement : spec.right_displacement)
                                 .si_value()
                           : 0.;
                system.EliminateRowCol(dof, prescribed, rhs);
                fixed[dof] = true;
            }
        }
    }
    mfem::GSSmoother preconditioner(system);
    mfem::CGSolver solver;
    solver.SetPreconditioner(preconditioner);
    solver.SetOperator(system);
    solver.SetRelTol(ElasticSolution::relative_solver_tolerance);
    solver.SetAbsTol(0.);
    solver.SetMaxIter(ElasticSolution::iteration_limit);
    solver.SetPrintLevel(-1);
    solver.Mult(rhs, displacement);
    if (!solver.GetConverged())
        throw std::runtime_error("MFEM conjugate gradients did not converge");

    // No body force or applied traction. The unconstrained Ku contains the support loads.
    original.Mult(displacement, reactions);
    ElasticInputs inputs{grid,
                         {},
                         spec.occupancy_threshold,
                         spec.material.id,
                         spec.material.young_modulus,
                         spec.material.poisson_ratio,
                         spec.left_displacement,
                         spec.right_displacement,
                         spec.source_step};
    inputs.occupied_cells.reserve(spec.occupancy.size());
    for (double occupancy : spec.occupancy)
        inputs.occupied_cells.push_back(occupancy >= spec.occupancy_threshold);
    ElasticSolution result{std::move(inputs), mfem::GetVersionStr()};
    result.degrees_of_freedom = size;
    result.iterations = solver.GetNumIterations();
    result.strain_energy_joules = 0.5 * (displacement * reactions);
    for (int i = 0; i < size; ++i) {
        if (!std::isfinite(displacement[i]) || !std::isfinite(reactions[i]))
            throw std::runtime_error("MFEM returned nonfinite displacement or reaction");
        if (!fixed[i])
            result.free_residual_newtons = std::hypot(result.free_residual_newtons, reactions[i]);
    }
    for (std::size_t i = 0; i < topology.vertices.size(); ++i) {
        const auto& index = topology.vertices[i];
        const auto& dofs = vertex_dofs[i];
        const auto reaction = model::Force::from_si(reactions[dofs[0]]);
        if (index[0] == 0)
            result.left_reaction = result.left_reaction + reaction;
        if (index[0] == grid.shape[0])
            result.right_reaction = result.right_reaction + reaction;
        Vec3 world_displacement{};
        for (std::size_t d = 0; d < 3; ++d)
            for (std::size_t j = 0; j < 3; ++j)
                world_displacement[j] += grid.axes[d][j] * displacement[dofs[d]];
        result.nodes.push_back({grid.world(local_point(index, grid)), world_displacement});
    }
    const model::Length extension = spec.right_displacement - spec.left_displacement;
    if (extension.si_value() != 0.0)
        result.axial_stiffness_n_per_m = result.right_reaction.si_value() / extension.si_value();
    if (!std::isfinite(result.strain_energy_joules) ||
        !std::isfinite(result.free_residual_newtons) ||
        !std::isfinite(result.left_reaction.si_value()) ||
        !std::isfinite(result.right_reaction.si_value()) ||
        (result.axial_stiffness_n_per_m && !std::isfinite(*result.axial_stiffness_n_per_m)))
        throw std::runtime_error("Elastic response exceeds the finite result range");
    for (double fraction : {0.0, 0.5, 1.0})
        result.reaction_curve.push_back({fraction, extension * fraction,
                                         result.left_reaction * fraction,
                                         result.right_reaction * fraction});
    return result;
}
} // namespace

ElasticTestSpec reference_bar() {
    return {{model::GeometryId{"uniform-bar-v1"}, {10, 2, 2}, {0.01, 0.005, 0.005}},
            std::vector<double>(40, 1.),
            model::optical_medium(false),
            {},
            model::Length::from_si(0.0001)};
}

ElasticResult evaluate_elasticity(const ElasticTestSpec& spec) {
    try {
        validate(spec);
        const auto mesh = occupied_mesh(spec);
        std::size_t begin = 0;
        for (std::size_t i = 0; i < mesh.component_ends.size(); ++i) {
            const auto end = mesh.component_ends[i];
            const auto rank = restraint_rank(mesh, begin, end, spec.grid);
            if (rank < 6)
                return {ElasticStatus::underconstrained,
                        "Component " + std::to_string(i + 1) + " constrains " +
                            std::to_string(rank) + " of 6 rigid-body modes",
                        {}};
            begin = end;
        }
        return {ElasticStatus::solved, "Converged", solve(spec, mesh)};
    } catch (const std::invalid_argument& e) {
        return {ElasticStatus::invalid_input, e.what(), {}};
    } catch (const std::exception& e) {
        return {ElasticStatus::solver_failure, e.what(), {}};
    }
}
} // namespace wb::analysis
