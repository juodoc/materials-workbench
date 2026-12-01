#include "field_chunks.hpp"
#include "record_codec.hpp"
#include "schema.hpp"
#include <wb/storage/study_store.hpp>

#include <charconv>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

namespace wb::storage {
using namespace wb::model;
namespace {
using Bytes = std::vector<std::byte>;
class Statement {
  public:
    Statement(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK)
            fail();
    }
    ~Statement() {
        sqlite3_finalize(stmt_);
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    void bind(int i, std::string_view s) {
        if (sqlite3_bind_text64(stmt_, i, s.data(), s.size(), SQLITE_TRANSIENT, SQLITE_UTF8) !=
            SQLITE_OK)
            fail();
    }
    void bind(int i, const Bytes& b) {
        if (sqlite3_bind_blob64(stmt_, i, b.data(), b.size(), SQLITE_TRANSIENT) != SQLITE_OK)
            fail();
    }
    void key(const StepKey& k) {
        bind(1, k.run_id.value());
        bind(2, std::to_string(k.accepted_step));
    }
    bool next() {
        auto code = sqlite3_step(stmt_);
        if (code == SQLITE_ROW)
            return true;
        if (code == SQLITE_DONE)
            return false;
        fail();
    }
    std::string text(int col = 0) const {
        const auto* p = sqlite3_column_text(stmt_, col);
        if (!p)
            throw std::runtime_error("Missing text in study record");
        return {reinterpret_cast<const char*>(p),
                static_cast<std::size_t>(sqlite3_column_bytes(stmt_, col))};
    }
    double number(int col) const {
        const auto type = sqlite3_column_type(stmt_, col);
        if (type != SQLITE_FLOAT && type != SQLITE_INTEGER)
            throw std::runtime_error("Missing numeric study index");
        return sqlite3_column_double(stmt_, col);
    }
    Bytes blob(int col = 0) const {
        const auto n = sqlite3_column_bytes(stmt_, col);
        const auto* p = static_cast<const std::byte*>(sqlite3_column_blob(stmt_, col));
        if (n <= 0 || !p)
            throw std::runtime_error("Missing binary scientific record");
        return {p, p + n};
    }

  private:
    [[noreturn]] void fail() {
        throw std::runtime_error(sqlite3_errmsg(db_));
    }
    sqlite3* db_;
    sqlite3_stmt* stmt_ = nullptr;
};
void require_row(Statement& s) {
    if (!s.next())
        throw std::out_of_range("Study evidence is unavailable");
}
void match(bool agrees) {
    if (!agrees)
        throw std::runtime_error("Conflicting immutable study evidence");
}
std::string lookup(sqlite3* db, const char* sql, std::string_view id) {
    Statement read(db, sql);
    read.bind(1, id);
    require_row(read);
    return read.text();
}
std::vector<std::string> ids(sqlite3* db, const char* sql) {
    Statement rows(db, sql);
    std::vector<std::string> result;
    while (rows.next())
        result.push_back(rows.text());
    return result;
}
void record_by_id(sqlite3* db, const char* insert, const char* select, const std::string& id,
                  const std::string& value) {
    Statement save(db, insert);
    save.bind(1, id);
    save.bind(2, value);
    save.next();
    match(lookup(db, select, id) == value);
}
void store_chunk(sqlite3* db, const StepKey& key, std::string_view name, const Bytes& b) {
    Statement write(db,
                    "INSERT INTO chunks VALUES(?,?,?,?) ON CONFLICT(run_id,step,name) DO NOTHING");
    write.key(key);
    write.bind(3, name);
    write.bind(4, b);
    write.next();
    if (sqlite3_changes(db) == 0) {
        Statement read(db, "SELECT data FROM chunks WHERE run_id=? AND step=? AND name=?");
        read.key(key);
        read.bind(3, name);
        require_row(read);
        match(read.blob() == b);
    }
}
void write_step(sqlite3* db, const Snapshot& s) {
    const auto meta = encode_metadata(s);
    Statement save(db, "INSERT INTO steps VALUES(?,?,?) ON CONFLICT(run_id,step) DO NOTHING");
    save.key(s.key);
    save.bind(3, meta);
    save.next();
    if (sqlite3_changes(db) == 0) {
        Statement read(db, "SELECT meta FROM steps WHERE run_id=? AND step=?");
        read.key(s.key);
        require_row(read);
        match(read.text() == meta);
    }
    const auto put = [&](FieldKind k, const char* n, const std::vector<double>& v) {
        store_chunk(db, s.key, n, encode_field(k, s.grid.shape, v));
    };
    put(FieldKind::occupancy, "occupancy", s.fields.occupancy);
    put(FieldKind::tracer, "tracer", s.fields.tracer);
    put(FieldKind::attenuation, "attenuation", s.fields.attenuation);
    if (s.fields.velocity) {
        std::vector<double> raw;
        raw.reserve(s.fields.velocity->size() * 3);
        for (const auto& v : *s.fields.velocity)
            raw.insert(raw.end(), v.begin(), v.end());
        put(FieldKind::velocity, "velocity", raw);
    }
}
AcceptedSnapshot read_step(sqlite3* db, const StepKey& k) {
    Statement index(db, "SELECT meta FROM steps WHERE run_id=? AND step=?");
    index.key(k);
    require_row(index);
    auto s = decode_metadata(index.text());
    match(s.key == k);
    const auto get = [&](FieldKind kind, const char* name) {
        Statement q(db, "SELECT data FROM chunks WHERE run_id=? AND step=? AND name=?");
        q.key(k);
        q.bind(3, name);
        require_row(q);
        return decode_field(q.blob(), kind, s.grid.shape);
    };
    s.fields.occupancy = get(FieldKind::occupancy, "occupancy");
    s.fields.tracer = get(FieldKind::tracer, "tracer");
    s.fields.attenuation = get(FieldKind::attenuation, "attenuation");
    if (s.fields.velocity) {
        const auto raw = get(FieldKind::velocity, "velocity");
        s.fields.velocity->reserve(raw.size() / 3);
        for (std::size_t i = 0; i < raw.size(); i += 3)
            s.fields.velocity->push_back({raw[i], raw[i + 1], raw[i + 2]});
    }
    return publish_snapshot(std::move(s));
}
Bytes restart_bytes(const RestartImage& r) {
    r.validate();
    std::vector<std::uint8_t> octets;
    octets.reserve(r.payload.size());
    for (auto v : r.payload)
        octets.push_back(std::to_integer<std::uint8_t>(v));
    const nlohmann::json j{
        {"run", r.key.run_id.value()}, {"step", r.key.accepted_step},
        {"time_s", r.time.si_value()}, {"id", r.solver_id},
        {"version", r.solver_version}, {"payload", nlohmann::json::binary(std::move(octets))}};
    const auto encoded = nlohmann::json::to_cbor(j);
    return wrap_restart(std::as_bytes(std::span(encoded)));
}
} // namespace
struct StudyStore::Impl {
    explicit Impl(const std::filesystem::path& p) : db(open_schema(p)) {
        execute(db.get(), "PRAGMA journal_mode=WAL");
    }
    Database db;
    mutable std::mutex lock;
};
StudyStore::StudyStore(const std::filesystem::path& path) : impl_(std::make_unique<Impl>(path)) {}
StudyStore::~StudyStore() = default;
void StudyStore::save_run(const RunSpec& r) {
    const auto data = encode_record(r);
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Transaction tx(db);
    record_by_id(db, "INSERT INTO runs VALUES(?,?) ON CONFLICT(id) DO NOTHING",
                 "SELECT manifest FROM runs WHERE id=?", r.id.value(), data);
    tx.commit();
}
RunSpec StudyStore::load_run(const RunId& id) const {
    const std::lock_guard lock(impl_->lock);
    auto r =
        decode_run(lookup(impl_->db.get(), "SELECT manifest FROM runs WHERE id=?", id.value()));
    match(r.id == id);
    return r;
}
std::vector<RunId> StudyStore::run_ids() const {
    const std::lock_guard lock(impl_->lock);
    std::vector<RunId> result;
    for (auto& id : ids(impl_->db.get(), "SELECT id FROM runs ORDER BY id"))
        result.emplace_back(std::move(id));
    return result;
}
void StudyStore::save_step(const Snapshot& s, const RestartImage* restart) {
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Transaction tx(db);
    write_step(db, s);
    if (restart) {
        match(s.key == restart->key && s.time == restart->time);
        const auto bytes = restart_bytes(*restart);
        Statement w(db, "INSERT INTO restarts VALUES(?,?,?) ON CONFLICT(run_id,step) DO NOTHING");
        w.key(s.key);
        w.bind(3, bytes);
        w.next();
        if (sqlite3_changes(db) == 0) {
            Statement r(db, "SELECT data FROM restarts WHERE run_id=? AND step=?");
            r.key(s.key);
            require_row(r);
            match(r.blob() == bytes);
        }
    }
    tx.commit();
}
AcceptedSnapshot StudyStore::load_step(const StepKey& k) const {
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Transaction tx(db, false);
    auto result = read_step(db, k);
    tx.commit();
    return result;
}
std::vector<StepKey> StudyStore::steps(const RunId& id) const {
    std::vector<StepKey> result;
    for (auto& [key, time] : time_index(id))
        result.push_back(std::move(key));
    return result;
}
std::vector<std::pair<StepKey, Time>> StudyStore::time_index(const RunId& id) const {
    const std::lock_guard lock(impl_->lock);
    Statement q(impl_->db.get(), "SELECT step,json_extract(meta,'$.body.time_s') FROM steps WHERE "
                                 "run_id=? ORDER BY length(step),step");
    q.bind(1, id.value());
    std::vector<std::pair<StepKey, Time>> result;
    while (q.next()) {
        const auto text = q.text();
        std::uint64_t n;
        const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
        if (ec != std::errc{} || end != text.data() + text.size() || std::to_string(n) != text)
            throw std::runtime_error("Invalid stored step identity");
        const auto time = Time::from_si(q.number(1));
        if (!std::isfinite(time.si_value()) || time.si_value() < 0)
            throw std::runtime_error("Invalid index time");
        result.emplace_back(StepKey{id, n}, time);
    }
    return result;
}
std::optional<RestartImage> StudyStore::load_restart(const StepKey& k) const {
    const std::lock_guard lock(impl_->lock);
    Statement q(impl_->db.get(), "SELECT data FROM restarts WHERE run_id=? AND step=?");
    q.key(k);
    if (!q.next())
        return {};
    const auto raw = unwrap_restart(q.blob());
    const auto j =
        nlohmann::json::from_cbor(reinterpret_cast<const unsigned char*>(raw.data()),
                                  reinterpret_cast<const unsigned char*>(raw.data() + raw.size()));
    match(j.at("run").get<std::string>() == k.run_id.value() &&
          j.at("step").get<std::uint64_t>() == k.accepted_step);
    RestartImage r{k,
                   Time::from_si(j.at("time_s").get<double>()),
                   j.at("id").get<std::string>(),
                   j.at("version").get<std::uint32_t>(),
                   {}};
    const auto& p = j.at("payload").get_binary();
    r.payload.reserve(p.size());
    for (auto v : p)
        r.payload.push_back(static_cast<std::byte>(v));
    r.validate();
    return r;
}
void StudyStore::save_sample(const SampleRecord& s, const Snapshot& source) {
    const auto data = encode_record(s);
    match(s.source == source.key && s.time == source.time && s.region.frame == source.grid.id &&
          s.batch_revision == source.batch_revision);
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Transaction tx(db);
    write_step(db, source);
    Statement q(db, "INSERT INTO samples VALUES(?,?,?,?) ON CONFLICT(id) DO NOTHING");
    q.bind(1, s.id.value());
    q.bind(2, s.source.run_id.value());
    q.bind(3, std::to_string(s.source.accepted_step));
    q.bind(4, data);
    q.next();
    match(lookup(db, "SELECT data FROM samples WHERE id=?", s.id.value()) == data);
    tx.commit();
}
SampleRecord StudyStore::load_sample(const SampleId& id) const {
    const std::lock_guard lock(impl_->lock);
    auto s =
        decode_sample(lookup(impl_->db.get(), "SELECT data FROM samples WHERE id=?", id.value()));
    match(s.id == id);
    return s;
}
void StudyStore::save_report(const DevelopmentReport& r,
                             std::span<const AcceptedSnapshot> sources) {
    if (r.id.empty())
        throw std::invalid_argument("Missing report identity");
    const auto data = encode_record(r);
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Transaction tx(db);
    for (const auto& s : sources) {
        if (!s)
            throw std::invalid_argument("Missing live source");
        write_step(db, *s);
    }
    record_by_id(db, "INSERT INTO reports VALUES(?,?) ON CONFLICT(id) DO NOTHING",
                 "SELECT data FROM reports WHERE id=?", r.id, data);
    std::set<StepKey> keys;
    for (const auto& o : r.observations) {
        for (const auto* view : {&o.bookmark.left, &o.bookmark.right}) {
            auto s = read_step(db, view->step);
            match(s->grid.id == view->frame);
            keys.insert(view->step);
        }
        keys.insert(o.bookmark.plot.left_steps.begin(), o.bookmark.plot.left_steps.end());
        keys.insert(o.bookmark.plot.right_steps.begin(), o.bookmark.plot.right_steps.end());
        if (o.bookmark.sample)
            lookup(db, "SELECT data FROM samples WHERE id=?", o.bookmark.sample->value());
    }
    for (const auto& key : keys) {
        Statement pin(
            db, "INSERT INTO pins VALUES(?,?,?) ON CONFLICT(report_id,run_id,step) DO NOTHING");
        pin.bind(1, r.id);
        pin.bind(2, key.run_id.value());
        pin.bind(3, std::to_string(key.accepted_step));
        pin.next();
    }
    tx.commit();
}
AcceptedSnapshot StudyStore::load_pinned_step(const std::string& report, const StepKey& key) const {
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Statement pin(db, "SELECT 1 FROM pins WHERE report_id=? AND run_id=? AND step=?");
    pin.bind(1, report);
    pin.bind(2, key.run_id.value());
    pin.bind(3, std::to_string(key.accepted_step));
    const auto where = "Report " + report + " / " + key.run_id.value() + " / step " +
                       std::to_string(key.accepted_step);
    if (!pin.next())
        throw std::runtime_error(where + ": missing evidence pin");
    try {
        return read_step(db, key);
    } catch (const std::exception& e) {
        throw std::runtime_error(where + ": " + e.what());
    }
}
DevelopmentReport StudyStore::load_report(const std::string& id) const {
    const std::lock_guard lock(impl_->lock);
    auto r = decode_report(lookup(impl_->db.get(), "SELECT data FROM reports WHERE id=?", id));
    match(r.id == id);
    return r;
}
std::vector<std::string> StudyStore::report_ids() const {
    const std::lock_guard lock(impl_->lock);
    return ids(impl_->db.get(), "SELECT id FROM reports ORDER BY id");
}
bool StudyStore::erase_unpinned(const StepKey& k) {
    const std::lock_guard lock(impl_->lock);
    auto* db = impl_->db.get();
    Statement q(db, R"sql(DELETE FROM steps WHERE run_id=?1 AND step=?2
        AND NOT EXISTS(SELECT 1 FROM pins WHERE run_id=?1 AND step=?2)
        AND NOT EXISTS(SELECT 1 FROM samples WHERE run_id=?1 AND step=?2)
        AND NOT EXISTS(SELECT 1 FROM restarts WHERE run_id=?1 AND step=?2))sql");
    q.key(k);
    q.next();
    return sqlite3_changes(db) > 0;
}
} // namespace wb::storage
