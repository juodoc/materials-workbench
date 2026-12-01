#pragma once

#include "display_cache.hpp"
#include <QWidget>
#include <functional>
#include <memory>
#include <wb/model/study.hpp>
#include <wb/session/study_session.hpp>

namespace wb::ui {
class SceneView;
struct PlotReading {
    model::StepKey key;
    double time;
    std::optional<double> value;
};
using PlotSeries = std::array<std::vector<PlotReading>, 2>;
class ComparisonPanel final : public QWidget {
  public:
    ComparisonPanel(session::StudySession& study, SceneView& left, SceneView& right,
                    QWidget* parent = nullptr);
    ~ComparisonPanel() override;
    void open_pair(const model::RunSpec& left, const model::RunSpec& right,
                   bool start_paused = false);
    void set_playhead(model::Time aligned);
    void apply_bookmark(const model::ViewBookmark& bookmark);
    [[nodiscard]] model::ViewBookmark bookmark() const;
    [[nodiscard]] const PlotSeries& plotted_readings() const;
    [[nodiscard]] CacheStatistics cache_statistics() const;
    [[nodiscard]] std::shared_ptr<session::RunSession> worker(const model::RunId& run) const;
    std::shared_ptr<session::RunSession> resume_for_instrument(const model::StepKey& step);
    void on_selection(std::function<void()> handler);
    void on_status(std::function<void(QString)> handler);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
