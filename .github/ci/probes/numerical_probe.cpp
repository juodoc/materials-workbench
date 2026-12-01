#include <mfem.hpp>
#include <sqlite3.h>

#include <charconv>
#include <iostream>
#include <memory>
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const std::string_view argument(argv[1]);
    if (argument == "--empty-external-fixture") {
        std::cout << "SKIP: the optional dataset is absent from this CI reporting fixture.\n";
        return 77;
    }
    int expected{};
    const auto end = argument.data() + argument.size();
    const auto result = std::from_chars(argument.data(), end, expected);
    if (result.ec != std::errc{} || result.ptr != end) {
        return 2;
    }

    mfem::Vector left(2), right(2);
    left(0) = 1;
    left(1) = 2;
    right(0) = 3;
    right(1) = 4;
    const auto dot = left * right;
    sqlite3* database = nullptr;
    const int open_status = sqlite3_open(":memory:", &database);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> owner(database, sqlite3_close);
    if (open_status != SQLITE_OK) {
        return 3;
    }
    const int transaction = sqlite3_exec(database, "BEGIN; CREATE TABLE probe (id INTEGER); COMMIT;",
                                         nullptr, nullptr, nullptr);
    std::cout << "MFEM=" << mfem::GetVersionStr() << " SQLite=" << sqlite3_libversion()
              << " dot=" << dot << " expected=" << expected << " transaction_status=" << transaction
              << '\n';
    return dot == expected && transaction == SQLITE_OK ? 0 : 1;
}
