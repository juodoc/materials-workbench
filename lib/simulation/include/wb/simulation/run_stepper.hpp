#pragma once

#include <wb/model/run_spec.hpp>
#include <wb/model/snapshot.hpp>

#include <memory>
#include <optional>

namespace wb::simulation {
class RunStepper {
  public:
    explicit RunStepper(model::RunSpec spec);
    ~RunStepper();
    RunStepper(RunStepper&&) noexcept;
    RunStepper& operator=(RunStepper&&) noexcept;
    RunStepper(const RunStepper&) = delete;
    RunStepper& operator=(const RunStepper&) = delete;

    [[nodiscard]] const model::RunSpec& spec() const;
    [[nodiscard]] model::AcceptedSnapshot snapshot() const;
    [[nodiscard]] model::SceneObservations observations() const;
    [[nodiscard]] bool finished() const;
    model::AcceptedSnapshot advance(model::Time elapsed);
    model::AcceptedSnapshot apply_instrument_command(model::ScaleEventKind command,
                                                     std::optional<model::Mass> expected_net = {});
    [[nodiscard]] model::RestartImage checkpoint() const;
    model::AcceptedSnapshot restore(const model::RestartImage& image);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::simulation
