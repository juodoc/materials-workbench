#pragma once

#include <sqlite3.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace wb::storage {
struct DatabaseCloser {
    void operator()(sqlite3* db) const noexcept;
};
using Database = std::unique_ptr<sqlite3, DatabaseCloser>;
inline constexpr int study_schema_version = 2;

Database open_schema(const std::filesystem::path& path);
void migrate_schema(sqlite3* db);
void execute(sqlite3* db, const char* sql);

class Transaction {
  public:
    explicit Transaction(sqlite3* db, bool write = true);
    ~Transaction();
    void commit();
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

  private:
    sqlite3* db_;
};
} // namespace wb::storage
