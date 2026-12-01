#include "schema.hpp"

#include <stdexcept>
#include <string>

namespace wb::storage {
namespace {
constexpr int application_id = 0x57425354;

int scalar(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db));
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, &sqlite3_finalize);
    if (sqlite3_step(stmt.get()) != SQLITE_ROW)
        throw std::runtime_error(sqlite3_errmsg(db));
    return sqlite3_column_int(stmt.get(), 0);
}
constexpr const char* base_schema = R"sql(
CREATE TABLE runs(id TEXT PRIMARY KEY NOT NULL, manifest TEXT NOT NULL);
CREATE TABLE steps(run_id TEXT NOT NULL REFERENCES runs(id), step TEXT NOT NULL, meta TEXT NOT NULL,
                   PRIMARY KEY(run_id,step));
)sql";
// Step numbers are canonical unsigned decimal strings. SQLite INTEGER is signed.
constexpr const char* evidence_schema = R"sql(
CREATE TABLE chunks(run_id TEXT NOT NULL, step TEXT NOT NULL, name TEXT NOT NULL, data BLOB NOT NULL,
                    PRIMARY KEY(run_id,step,name), FOREIGN KEY(run_id,step) REFERENCES steps(run_id,step) ON DELETE CASCADE);
CREATE TABLE restarts(run_id TEXT NOT NULL, step TEXT NOT NULL, data BLOB NOT NULL,
                      PRIMARY KEY(run_id,step), FOREIGN KEY(run_id,step) REFERENCES steps(run_id,step) ON DELETE CASCADE);
CREATE TABLE readings(run_id TEXT NOT NULL, step TEXT NOT NULL, data TEXT NOT NULL,
                      PRIMARY KEY(run_id,step), FOREIGN KEY(run_id,step) REFERENCES steps(run_id,step) ON DELETE CASCADE);
CREATE TABLE samples(id TEXT PRIMARY KEY NOT NULL, run_id TEXT NOT NULL, step TEXT NOT NULL, data TEXT NOT NULL,
                     FOREIGN KEY(run_id,step) REFERENCES steps(run_id,step));
CREATE TABLE reports(id TEXT PRIMARY KEY NOT NULL, data TEXT NOT NULL);
CREATE TABLE pins(report_id TEXT NOT NULL REFERENCES reports(id) ON DELETE CASCADE, run_id TEXT NOT NULL, step TEXT NOT NULL,
                  PRIMARY KEY(report_id,run_id,step), FOREIGN KEY(run_id,step) REFERENCES steps(run_id,step));
)sql";
int inspect(sqlite3* db) {
    const int version = scalar(db, "PRAGMA user_version");
    if (version < 0 || version > study_schema_version)
        throw std::runtime_error("Unsupported study schema version " + std::to_string(version));
    const int app = scalar(db, "PRAGMA application_id");
    if ((version > 0 && app != application_id) ||
        (version == 0 &&
         (app != 0 ||
          scalar(db, "SELECT count(*) FROM sqlite_master WHERE name NOT LIKE 'sqlite_%'") != 0)))
        throw std::runtime_error("This database is not a workbench study");
    return version;
}
} // namespace
void DatabaseCloser::operator()(sqlite3* db) const noexcept {
    sqlite3_close_v2(db);
}
void execute(sqlite3* db, const char* sql) {
    if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db));
}
Transaction::Transaction(sqlite3* db, bool write) : db_(db) {
    execute(db_, write ? "BEGIN IMMEDIATE" : "BEGIN");
}
Transaction::~Transaction() {
    if (db_)
        sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
}
void Transaction::commit() {
    execute(db_, "COMMIT");
    db_ = nullptr;
}
void migrate_schema(sqlite3* db) {
    execute(db, "PRAGMA foreign_keys=ON");
    {
        Transaction read(db, false);
        const int existing = inspect(db);
        read.commit();
        if (existing == study_schema_version)
            return;
    }
    Transaction transaction(db);
    const int version = inspect(db);
    if (version == 0) {
        execute(db, base_schema);
        execute(db, "PRAGMA application_id=1463964500");
    }
    if (version < 2) {
        execute(db, evidence_schema);
        execute(db, "PRAGMA user_version=2");
    }
    transaction.commit();
}
Database open_schema(const std::filesystem::path& path) {
    sqlite3* raw = nullptr;
    const auto utf8 = path.u8string();
    const auto code = sqlite3_open_v2(
        reinterpret_cast<const char*>(utf8.c_str()), &raw,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    Database db(raw);
    if (code != SQLITE_OK)
        throw std::runtime_error(raw ? sqlite3_errmsg(raw) : "SQLite could not open the study");
    sqlite3_busy_timeout(raw, 5000);
    migrate_schema(raw);
    return db;
}
} // namespace wb::storage
