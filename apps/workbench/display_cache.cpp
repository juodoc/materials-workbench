#include "display_cache.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <thread>

namespace wb::ui {
namespace {
using namespace model;
constexpr std::size_t max_pending = 4;
constexpr std::size_t max_entries = 256;

struct Interval {
    std::size_t begin, end;
    double lower, upper;
    double overlap(std::size_t i) const {
        return std::min(upper, static_cast<double>(i + 1)) -
               std::max(lower, static_cast<double>(i));
    }
};
Interval source_interval(std::size_t i, std::size_t display, std::size_t source) {
    const double a = static_cast<double>(i) * source / display;
    const double b = static_cast<double>(i + 1) * source / display;
    return {static_cast<std::size_t>(a), std::min(source, static_cast<std::size_t>(std::ceil(b))),
            a, b};
}

double field_value(const FieldBlock& fields, FieldKind kind, std::size_t i) {
    switch (kind) {
    case FieldKind::occupancy:
        return fields.occupancy[i];
    case FieldKind::tracer:
        return fields.tracer[i];
    case FieldKind::attenuation:
        return fields.attenuation[i];
    case FieldKind::velocity: {
        const auto& v = fields.velocity.value()[i];
        return std::hypot(v[0], v[1], v[2]);
    }
    }
    throw std::invalid_argument("Unknown preview field");
}

PreviewHandle prepare(const Snapshot& source, const PreviewKey& key, std::stop_token stop) {
    const auto shape = key.resolution;
    auto grid = source.grid;
    const auto original = grid.shape;
    grid.shape = shape;
    for (int d = 0; d < 3; ++d)
        grid.spacing[d] *= static_cast<double>(original[d]) / shape[d];
    const auto count = grid.cell_count();
    auto result = std::make_shared<DisplayPreview>(
        DisplayPreview{key, std::move(grid), std::vector<float>(count), std::vector<float>(count)});
    const double volume = static_cast<double>(source.grid.cell_count()) / count;
    std::size_t n{};
    for (std::size_t z = 0; z < shape[2]; ++z) {
        const auto zs = source_interval(z, shape[2], original[2]);
        for (std::size_t y = 0; y < shape[1]; ++y) {
            if (stop.stop_requested())
                return {};
            const auto ys = source_interval(y, shape[1], original[1]);
            for (std::size_t x = 0; x < shape[0]; ++x, ++n) {
                const auto xs = source_interval(x, shape[0], original[0]);
                double occupied = 0, weighted = 0;
                for (auto k = zs.begin; k < zs.end; ++k) {
                    for (auto j = ys.begin; j < ys.end; ++j) {
                        const auto row = (k * original[1] + j) * original[0];
                        const auto yz = zs.overlap(k) * ys.overlap(j);
                        for (auto i = xs.begin; i < xs.end; ++i) {
                            const auto index = row + i;
                            const auto weight = yz * xs.overlap(i) * source.fields.occupancy[index];
                            occupied += weight;
                            if (weight > 0 && key.field != FieldKind::occupancy)
                                weighted += weight * field_value(source.fields, key.field, index);
                        }
                    }
                }
                result->occupancy[n] = static_cast<float>(std::clamp(occupied / volume, 0., 1.));
                const double value = key.field == FieldKind::occupancy
                                         ? result->occupancy[n]
                                         : (occupied > 0 ? weighted / occupied : 0.);
                if (!std::isfinite(value) || value > std::numeric_limits<float>::max())
                    throw std::range_error("Field value exceeds float display range");
                result->values[n] = static_cast<float>(value);
            }
        }
    }
    return result;
}

PreviewFuture ready(PreviewHandle value) {
    std::promise<PreviewHandle> promise;
    promise.set_value(std::move(value));
    return promise.get_future().share();
}
} // namespace

std::size_t DisplayPreview::buffer_bytes() const {
    return (occupancy.capacity() + values.capacity()) * sizeof(float);
}

struct DisplayCache::Impl {
    struct Job {
        AcceptedSnapshot source;
        PreviewKey key;
        std::promise<PreviewHandle> done;
        PreviewFuture future = done.get_future().share();
        Job(AcceptedSnapshot snapshot, PreviewKey id)
            : source(std::move(snapshot)), key(std::move(id)) {}
    };
    const std::size_t budget;
    mutable std::mutex mutex;
    std::condition_variable_any changed;
    std::deque<std::shared_ptr<Job>> pending;
    std::shared_ptr<Job> active;
    std::list<PreviewHandle> recent;
    CacheStatistics stats;
    std::jthread worker;

    explicit Impl(std::size_t bytes)
        : budget(bytes), worker([this](std::stop_token stop) { work(stop); }) {}
    ~Impl() {
        worker.request_stop();
        changed.notify_all();
        worker.join();
        for (auto& job : pending)
            job->done.set_value({});
    }
    void work(std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (changed.wait(lock, stop, [this] { return !pending.empty(); }) &&
               !stop.stop_requested()) {
            auto job = pending.front();
            pending.pop_front();
            active = job;
            lock.unlock();
            PreviewHandle preview;
            std::exception_ptr failure;
            try {
                preview = prepare(*job->source, job->key, stop);
            } catch (...) {
                failure = std::current_exception();
            }
            lock.lock();
            if (preview) {
                const auto bytes = preview->buffer_bytes();
                try {
                    if (bytes > budget)
                        throw std::length_error("Preview exceeds display cache budget");
                    recent.push_front(preview);
                    while (stats.buffer_bytes > budget - bytes || recent.size() > max_entries) {
                        stats.buffer_bytes -= recent.back()->buffer_bytes();
                        recent.pop_back();
                        ++stats.evictions;
                    }
                    stats.buffer_bytes += bytes;
                    ++stats.builds;
                } catch (...) {
                    failure = std::current_exception();
                }
            }
            active.reset();
            if (failure)
                job->done.set_exception(failure);
            else
                job->done.set_value(std::move(preview));
        }
    }
};

DisplayCache::DisplayCache(std::size_t bytes) {
    if (bytes < 2 * sizeof(float))
        throw std::invalid_argument("Display budget is too small for one cell");
    impl_ = std::make_unique<Impl>(bytes);
}
DisplayCache::~DisplayCache() = default;

PreviewFuture DisplayCache::request_preview(AcceptedSnapshot source, FieldKind field,
                                            CellIndex resolution) {
    if (!source)
        throw std::invalid_argument("A display preview needs an accepted step");
    (void)field_unit(field);
    if (field == FieldKind::velocity && !source->fields.velocity)
        throw std::invalid_argument("Speed is unavailable on this step");
    std::size_t count = 1;
    for (int d = 0; d < 3; ++d) {
        if (!resolution[d] || resolution[d] > source->grid.shape[d])
            throw std::invalid_argument("Preview resolution must lie within the scientific grid");
        count *= resolution[d]; // Bounded by the validated source cell count.
    }
    if (count > impl_->budget / (2 * sizeof(float)))
        throw std::length_error("Preview exceeds display cache budget");
    const PreviewKey key{source->key, field, resolution};
    std::lock_guard lock(impl_->mutex);
    auto& recent = impl_->recent;
    const auto found =
        std::ranges::find_if(recent, [&](const auto& cached) { return cached->key == key; });
    if (found != recent.end()) {
        recent.splice(recent.begin(), recent, found);
        ++impl_->stats.hits;
        return ready(recent.front());
    }
    if (impl_->active && impl_->active->key == key)
        return impl_->active->future;
    for (const auto& job : impl_->pending)
        if (job->key == key)
            return job->future;
    auto job = std::make_shared<Impl::Job>(std::move(source), key);
    impl_->pending.push_back(job);
    if (impl_->pending.size() > max_pending) {
        impl_->pending.front()->done.set_value({});
        impl_->pending.pop_front();
        ++impl_->stats.superseded;
    }
    impl_->changed.notify_one();
    return job->future;
}
CacheStatistics DisplayCache::statistics() const {
    std::lock_guard lock(impl_->mutex);
    auto stats = impl_->stats;
    stats.entries = impl_->recent.size();
    return stats;
}
} // namespace wb::ui
