#pragma once

#include <wb/model/geometry.hpp>
#include <wb/model/material.hpp>

#include <optional>
#include <string>
#include <vector>

namespace wb::analysis {

struct ElasticTestSpec {
    model::GridGeometry grid;
    std::vector<double> occupancy;
    model::MaterialRevision material;
    model::Length left_displacement{}, right_displacement{};
    double occupancy_threshold = 0.5;
};

struct ElasticNode {
    model::Vec3 position_m, displacement_m;
};
struct ElasticSolution {
    model::Force left_reaction, right_reaction;
    std::vector<ElasticNode> nodes;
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
