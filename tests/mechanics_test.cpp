#include <wb/analysis/elastic_test.hpp>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace wb::analysis;

void require(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}

ElasticSolution solve(const ElasticTestSpec& spec) {
    auto result = evaluate_elasticity(spec);
    if (result.status != ElasticStatus::solved || !result.solution)
        throw std::runtime_error("Expected a solved MFEM specimen: " + result.diagnostic);
    return std::move(*result.solution);
}

void affine_bar(double modulus, double expected_force, double expected_energy) {
    auto spec = reference_bar();
    spec.material.young_modulus.value = wb::model::Pressure::from_si(modulus);
    const auto solution = solve(spec);
    const double left = solution.left_reaction.si_value();
    const double right = solution.right_reaction.si_value();
    require(std::abs(left + expected_force) <= 1e-7 && std::abs(right - expected_force) <= 1e-7,
            "Signed end reactions exceed the frozen 1e-7 N analytical gate");
    require(std::abs(left + right) <= 1e-7, "End reactions do not balance");
    require(std::abs(solution.strain_energy_joules - expected_energy) <= 1e-7 * expected_energy,
            "Elastic energy failed its analytical gate");
    require(solution.degrees_of_freedom == 297 && solution.iterations > 0 &&
                solution.free_residual_newtons < 1e-7,
            "Unexpected mesh, solver or free equilibrium residual");

    double max_affine_error{}, max_tip_error{};
    std::size_t tip_nodes{};
    for (const auto& node : solution.nodes) {
        const wb::model::Vec3 expected{0.001 * node.position_m[0], -0.0003 * node.position_m[1],
                                       -0.0003 * node.position_m[2]};
        for (std::size_t d = 0; d < expected.size(); ++d)
            max_affine_error =
                std::max(max_affine_error, std::abs(node.displacement_m[d] - expected[d]));
        if (std::abs(node.position_m[0] - 0.1) < 1e-12) {
            max_tip_error = std::max(max_tip_error, std::abs(node.displacement_m[0] - 0.0001));
            ++tip_nodes;
        }
    }
    require(tip_nodes == 9 && max_tip_error <= 1e-12 && max_affine_error <= 1e-10,
            "Nodal solution disagrees with the independent axial and Poisson displacement field");
    std::cout << "E_Pa=" << modulus << " left_N=" << left << " right_N=" << right
              << " net_N=" << left + right << " energy_J=" << solution.strain_energy_joules
              << " affine_error_m=" << max_affine_error << " tip_error_m=" << max_tip_error
              << " end_nodes=" << tip_nodes << " free_residual_N=" << solution.free_residual_newtons
              << " dofs=" << solution.degrees_of_freedom << " iterations=" << solution.iterations
              << '\n';
}

void rigid_translation() {
    auto spec = reference_bar();
    // Rotate the specimen's local x direction to world y and move its origin.
    // The scalar support reactions are local axial forces; displacements are world vectors.
    spec.grid.axes = {{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}};
    spec.grid.origin = {0.03, -0.04, 0.02};
    spec.left_displacement = spec.right_displacement = wb::model::Length::from_si(0.0001);
    const auto solution = solve(spec);
    double max_error{};
    for (const auto& node : solution.nodes)
        max_error =
            std::max(max_error, std::hypot(node.displacement_m[0], node.displacement_m[1] - 0.0001,
                                           node.displacement_m[2]));
    require(max_error <= 1e-10 && std::abs(solution.strain_energy_joules) <= 1e-12 &&
                std::abs(solution.left_reaction.si_value()) <= 1e-7 &&
                std::abs(solution.right_reaction.si_value()) <= 1e-7,
            "Rigid translation produced spurious strain, energy or support load");
    std::cout << "rigid_displacement_error_m=" << max_error
              << " energy_J=" << solution.strain_energy_joules
              << " reactions_N=" << solution.left_reaction.si_value() << ','
              << solution.right_reaction.si_value() << '\n';
}

void floating_body() {
    auto spec = reference_bar();
    spec.grid.shape = {10, 5, 5};
    spec.occupancy.assign(spec.grid.cell_count(), 0.0);
    for (std::size_t x = 0; x < 10; ++x)
        for (std::size_t y = 0; y < 2; ++y)
            for (std::size_t z = 0; z < 2; ++z)
                spec.occupancy[spec.grid.offset({x, y, z})] = 1.0;
    spec.occupancy[spec.grid.offset({4, 3, 3})] = 1.0;
    const auto singular = evaluate_elasticity(spec);
    require(singular.status == ElasticStatus::underconstrained && !singular.solution &&
                singular.diagnostic.find("Component 2") != std::string::npos &&
                singular.diagnostic.find("0 of 6") != std::string::npos,
            "A floating component was not diagnosed with its restraint rank");
    // Three face-connected voxels now give the detached cube a physical connection.
    for (auto cell : {wb::model::CellIndex{4, 2, 1}, wb::model::CellIndex{4, 3, 1},
                      wb::model::CellIndex{4, 3, 2}})
        spec.occupancy[spec.grid.offset(cell)] = 1.0;
    const auto restored = solve(spec);
    require(std::abs(restored.left_reaction.si_value() + restored.right_reaction.si_value()) <=
                1e-7,
            "Reconnected specimen failed equilibrium after resolving the restraint defect");
    std::cout << "singular_diagnostic=" << singular.diagnostic
              << " reconnected_right_N=" << restored.right_reaction.si_value() << '\n';
}

void result_metadata() {
    auto baseline = reference_bar();
    baseline.source_step = wb::model::StepKey{wb::model::RunId{"elastic-evidence"}, 17};
    const auto original = solve(baseline);

    auto cavity = baseline;
    cavity.occupancy[cavity.grid.offset({4, 1, 1})] = 0.0;
    const auto changed_geometry = solve(cavity);
    auto stiffer = baseline;
    stiffer.material.id = wb::model::MaterialRevisionId{"elastic-solid-20-MPa"};
    stiffer.material.young_modulus.value = wb::model::Pressure::from_si(2.0e7);
    const auto changed_material = solve(stiffer);
    require(original.inputs.grid == changed_geometry.inputs.grid &&
                original.inputs.occupied_cells != changed_geometry.inputs.occupied_cells &&
                original.inputs.material_revision == changed_geometry.inputs.material_revision &&
                original.inputs.young_modulus == changed_geometry.inputs.young_modulus &&
                original.inputs.occupied_cells == changed_material.inputs.occupied_cells &&
                original.inputs.material_revision != changed_material.inputs.material_revision &&
                original.inputs.young_modulus != changed_material.inputs.young_modulus &&
                original.inputs.source_step == baseline.source_step &&
                original.backend_version.find("4.10") != std::string::npos,
            "Elastic evidence lost independent geometry, material or backend provenance");
    require(original.response_kind == "small-strain axial stiffness" &&
                original.axial_stiffness_n_per_m && changed_geometry.axial_stiffness_n_per_m &&
                changed_material.axial_stiffness_n_per_m &&
                std::abs(*original.axial_stiffness_n_per_m - 10000) < 1e-6 &&
                *changed_geometry.axial_stiffness_n_per_m < *original.axial_stiffness_n_per_m &&
                std::abs(*changed_material.axial_stiffness_n_per_m - 20000) < 1e-6,
            "Wrong stiffness observable");
    require(original.reaction_curve.size() == 3 &&
                original.reaction_curve.front().extension.si_value() == 0.0 &&
                original.reaction_curve.front().right_reaction.si_value() == 0.0 &&
                original.reaction_curve.back().right_reaction == original.right_reaction,
            "Reaction curve endpoints must represent the unloaded and solved states");
    auto half = baseline;
    half.right_displacement = half.right_displacement * 0.5;
    const auto checked_midpoint = solve(half);
    const auto& middle = original.reaction_curve[1];
    require(middle.extension == half.right_displacement &&
                std::abs(middle.right_reaction.si_value() -
                         checked_midpoint.right_reaction.si_value()) < 1e-7,
            "Linear curve midpoint disagrees with a separately solved half load");
    const auto& last = *std::ranges::max_element(
        original.nodes, {}, [](const ElasticNode& node) { return node.position_m[0]; });
    const double display_coordinate_m = last.position_m[0] + 100.0 * last.displacement_m[0];
    require(std::abs(display_coordinate_m - last.position_m[0]) > 0.005 &&
                std::abs(last.displacement_m[0] - 0.0001) < 1e-12 &&
                std::abs(original.reaction_curve.back().extension.si_value() - 0.0001) < 1e-15,
            "A visualization magnification changed the real displacement or force curve");
    auto unsupported = baseline;
    unsupported.material.young_modulus.state = wb::model::MaterialState::liquid;
    const auto failed = evaluate_elasticity(unsupported);
    require(failed.status == ElasticStatus::invalid_input && !failed.solution &&
                !failed.diagnostic.empty(),
            "Unsupported material state published a normal result");
    auto zero = baseline;
    zero.right_displacement = {};
    const auto unloaded = solve(zero);
    require(!unloaded.axial_stiffness_n_per_m,
            "A zero-extension test reported a stiffness quotient");
    std::cout << "stiffness_N_per_m=" << *original.axial_stiffness_n_per_m << ','
              << *changed_geometry.axial_stiffness_n_per_m << ','
              << *changed_material.axial_stiffness_n_per_m
              << " half_load_N=" << middle.right_reaction.si_value()
              << " backend=" << original.backend_version << '\n';
}
} // namespace

int main() {
    try {
        std::cout << std::setprecision(15);
        affine_bar(1.0e7, 1.0, 0.00005);
        affine_bar(2.0e7, 2.0, 0.0001);
        rigid_translation();
        floating_body();
        result_metadata();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
