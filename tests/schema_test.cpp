#include "../lib/storage/src/schema.hpp"
#include <iostream>
#include <stdexcept>

using namespace wb::storage;
namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
int integer(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    require(sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) == SQLITE_OK, "prepare check");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> s(raw, &sqlite3_finalize);
    require(sqlite3_step(s.get()) == SQLITE_ROW, "missing row");
    return sqlite3_column_int(s.get(), 0);
}
Database old_study() {
    sqlite3* raw = nullptr;
    if (sqlite3_open(":memory:", &raw) != SQLITE_OK)
        throw std::runtime_error("database creation");
    Database db(raw);
    execute(raw, R"sql(PRAGMA application_id=1463964500; PRAGMA user_version=1;
    CREATE TABLE runs(id TEXT PRIMARY KEY NOT NULL,manifest TEXT NOT NULL);
    CREATE TABLE steps(run_id TEXT NOT NULL REFERENCES runs(id),step TEXT NOT NULL,meta TEXT NOT NULL,PRIMARY KEY(run_id,step));
    INSERT INTO runs VALUES('saved','original');)sql");
    return db;
}
bool refuses(sqlite3* db) {
    try {
        migrate_schema(db);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}
} // namespace
int main() {
    try {
        auto fresh = open_schema(":memory:");
        require(integer(fresh.get(), "PRAGMA user_version") == 2, "fresh schema");
        migrate_schema(fresh.get());
        auto old = old_study();
        migrate_schema(old.get());
        require(integer(old.get(), "SELECT count(*) FROM runs WHERE manifest='original'") == 1 &&
                    integer(old.get(), "PRAGMA user_version") == 2,
                "migration lost original record");
        auto future = old_study();
        execute(future.get(), "PRAGMA user_version=99");
        const int before = sqlite3_total_changes(future.get());
        require(refuses(future.get()) && integer(future.get(), "PRAGMA user_version") == 99 &&
                    sqlite3_total_changes(future.get()) == before,
                "future version mutated");
        auto failed = old_study();
        execute(failed.get(), "CREATE TABLE reports(id TEXT)");
        require(refuses(failed.get()), "expected migration failure");
        require(
            integer(failed.get(), "PRAGMA user_version") == 1 &&
                integer(failed.get(), "SELECT count(*) FROM runs WHERE manifest='original'") == 1 &&
                integer(failed.get(), "SELECT count(*) FROM sqlite_master WHERE name='chunks'") ==
                    0,
            "failed migration did not roll back");
        auto foreign = old_study();
        execute(foreign.get(), "PRAGMA application_id=1");
        require(refuses(foreign.get()), "foreign database accepted");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
