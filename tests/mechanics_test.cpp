#include <wb/analysis/elastic_test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>

int main() {
    const auto spec = wb::analysis::reference_bar();
    const auto result = wb::analysis::evaluate_elasticity(spec);
    if (result.status != wb::analysis::ElasticStatus::solved || !result.solution) {
        std::cerr << result.diagnostic << '\n';
        return EXIT_FAILURE;
    }
    const auto& solution = *result.solution;
    const auto left = solution.left_reaction.si_value();
    const auto right = solution.right_reaction.si_value();
    const auto length = static_cast<double>(spec.grid.shape[0]) * spec.grid.spacing[0];
    const double extension_m = 0.0001;
    double max_right_error = 0;
    int right_node_count = 0;
    for (const auto& node : solution.nodes) {
        if (std::abs(node.position_m[0] - length) < 1e-12) {
            max_right_error =
                std::max(max_right_error, std::abs(node.displacement_m[0] - extension_m));
            ++right_node_count;
        }
    }
    std::cout << std::setprecision(15) << "left_N=" << left << " right_N=" << right
              << " end_nodes=" << right_node_count << " max_end_error_m=" << max_right_error
              << " energy_J=" << solution.strain_energy_joules
              << " free_residual_N=" << solution.free_residual_newtons
              << " dofs=" << solution.degrees_of_freedom << " iterations=" << solution.iterations
              << '\n';
    return std::abs(left + 1.0) <= 1e-7 && std::abs(right - 1.0) <= 1e-7 && right_node_count == 9 &&
                   max_right_error <= 1e-12 && solution.degrees_of_freedom == 297 &&
                   solution.iterations > 0
               ? EXIT_SUCCESS
               : EXIT_FAILURE;
}
