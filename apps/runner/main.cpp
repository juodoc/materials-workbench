#include "commands.hpp"
#include <iostream>
#include <nlohmann/json.hpp>

int main(int argc, char** argv) {
    using namespace wb::runner;
    const std::string_view cmd = argc > 1 ? argv[1] : "";
    const auto usage =
        "run <new-study> <comparison_study.json> | water <new-study> | replay <study> [<report-id> "
        "<observation-id>] | verify <reference_cases.json> affine-elastic-bar";
    try {
        if (cmd == "--help" && argc == 2) {
            std::cout << usage << '\n';
            return 0;
        }
        if (cmd == "run" && argc == 4)
            return run_study(argv[2], argv[3], std::cout);
        if (cmd == "water" && argc == 3)
            return run_water(argv[2], std::cout);
        if (cmd == "replay" && (argc == 3 || argc == 5))
            return replay_study(argv[2], argc == 5 ? argv[3] : "", argc == 5 ? argv[4] : "",
                                std::cout);
        if (cmd == "verify" && argc == 4)
            return verify_case(argv[2], argv[3], std::cout);
        throw std::invalid_argument(usage);
    } catch (const std::exception& e) {
        const bool invalid = dynamic_cast<const std::logic_error*>(&e) ||
                             dynamic_cast<const nlohmann::json::exception*>(&e);
        std::cerr << nlohmann::json{{"schema_version", 1},
                                    {"status", invalid ? "invalid_input" : "execution_error"},
                                    {"detail", e.what()}}
                         .dump()
                  << '\n';
        return invalid ? 2 : 1;
    }
}
