#pragma once

#include <wb/model/geometry.hpp>
#include <wb/model/material.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wb::analysis {

struct ElasticTestSpec {
    model::GridGeometry grid;
    std::vector<double> occupancy;
    model::MaterialRevision material;
    model::Length left_displacement{}, right_displacement{};
    double occupancy_threshold = 0.5;
    std::optional<model::StepKey> source_step{};
};

struct ElasticNode {
    model::Vec3 position_m, displacement_m;
};
struct ElasticInputs {
    model::GridGeometry grid;
    std::vector<bool> occupied_cells; // exact thresholded element support, grid order
    double occupancy_threshold;
    model::MaterialRevisionId material_revision;
    model::MaterialProperty<model::Pressure> young_modulus;
    double poisson_ratio;
    model::Length left_displacement, right_displacement;
    std::optional<model::StepKey> source_step;
};
struct ReactionPoint {
    double load_fraction;
    model::Length extension;
    model::Force left_reaction, right_reaction;
};
struct ElasticSolution {
    static constexpr std::string_view response_kind = "small-strain axial stiffness";
    static constexpr std::string_view curve_method = "linear superposition of solved endpoint";
    static constexpr std::string_view boundary_conditions =
        "prescribed axial end displacement; normal symmetry on low y and z faces; other faces "
        "traction-free";
    static constexpr double relative_solver_tolerance = 1e-13;
    static constexpr int iteration_limit = 5000;
    ElasticInputs inputs;
    std::string backend_version;
    model::Force left_reaction{}, right_reaction{};
    std::vector<ElasticNode> nodes{};
    std::vector<ReactionPoint> reaction_curve{};
    std::optional<double> axial_stiffness_n_per_m{};
    double strain_energy_joules{};
    int degrees_of_freedom{}, iterations{};
    double free_residual_newtons{};
};
enum class ElasticStatus { solved, invalid_input, underconstrained, solver_failure };
struct ElasticResult {
    ElasticStatus status;
    std::string diagnostic;
    std::optional<ElasticSolution> solution;
};

// The constraints prescribe local x displacement on the x ends and restrain normal
// displacement on the y=0 and z=0 symmetry planes. Reactions are support-on-specimen.
[[nodiscard]] ElasticResult evaluate_elasticity(const ElasticTestSpec& spec);
[[nodiscard]] ElasticTestSpec reference_bar();

} // namespace wb::analysis
