#include "prx/libSceNKWebKitRequirements/include/Sqlite.hpp"

#include "tests/AppArchiveFixture.hpp"
#include <sqlite3.h>

#include <array>
#include <atomic>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "SQLite binding destructor assertion failed: %s\n", message);
    std::abort();
}

template<class TNative, class TGuest, class... TArgs>
auto Call(bool guest, TNative native, TGuest adapter, TArgs... arguments) {
    return guest ? adapter(arguments...) : native(arguments...);
}

struct Trace {
    std::vector<int> events;
    std::array<const void*, 3> buffers;

    void Record(int callback, void* pointer) {
        for (std::size_t i = 0; i < buffers.size(); ++i) {
            if (pointer == buffers[i]) {
                events.push_back(callback * 10 + static_cast<int>(i));
                return;
            }
        }
        Require(false, "destructor receives the original argument");
    }

    void Result(int result) {
        events.push_back(-1);
        events.push_back(result);
    }
};

thread_local Trace* activeTrace = nullptr;

void First(void* pointer) { activeTrace->Record(1, pointer); }
void Second(void* pointer) { activeTrace->Record(2, pointer); }
void APS5_VABI GuestFirst(void* pointer) { First(pointer); }
void APS5_VABI GuestSecond(void* pointer) { Second(pointer); }

struct Database {
    bool guest;
    sqlite3* db = nullptr;

    explicit Database(bool useGuest, const char* encoding) : guest(useGuest) {
        Require(Call(guest, sqlite3_open_v2, sqlite3_open_v2_nid_postfix, ":memory:", &db,
            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, static_cast<const char*>(nullptr)) == SQLITE_OK, "open");
        sqlite3_stmt* statement = Prepare(encoding);
        Require(Step(statement) == SQLITE_DONE, "set encoding");
        Require(Finalize(statement) == SQLITE_OK, "finalize encoding");
    }

    ~Database() {
        Require(Call(guest, sqlite3_close, sqlite3_close_nid_postfix, db) == SQLITE_OK, "close");
    }

    sqlite3_stmt* Prepare(const char* sql = "SELECT ?1") {
        sqlite3_stmt* statement = nullptr;
        Require(Call(guest, sqlite3_prepare_v2, sqlite3_prepare_v2_nid_postfix, db, sql, -1, &statement,
            static_cast<const char**>(nullptr)) == SQLITE_OK, "prepare");
        return statement;
    }

    int Bind(sqlite3_stmt* statement, int index, const void* data, int size, bool text, int callback) {
        if (guest) {
            auto destructor = callback == 1 ? GuestFirst : GuestSecond;
            if (callback <= 0) destructor = reinterpret_cast<NKWebKit::GuestSqliteDestructor>(
                static_cast<std::intptr_t>(callback));
            return text ? sqlite3_bind_text16_nid_postfix(statement, index, data, size, destructor) :
                sqlite3_bind_blob_nid_postfix(statement, index, data, size, destructor);
        }
        sqlite3_destructor_type destructor = callback == 1 ? First : Second;
        if (callback <= 0) destructor = reinterpret_cast<sqlite3_destructor_type>(static_cast<std::intptr_t>(callback));
        return text ? sqlite3_bind_text16(statement, index, data, size, destructor) :
            sqlite3_bind_blob(statement, index, data, size, destructor);
    }

    int Step(sqlite3_stmt* statement) { return Call(guest, sqlite3_step, sqlite3_step_nid_postfix, statement); }
    int Reset(sqlite3_stmt* statement) { return Call(guest, sqlite3_reset, sqlite3_reset_nid_postfix, statement); }
    int Clear(sqlite3_stmt* statement) {
        return Call(guest, sqlite3_clear_bindings, sqlite3_clear_bindings_nid_postfix, statement);
    }
    int Finalize(sqlite3_stmt* statement) {
        return Call(guest, sqlite3_finalize, sqlite3_finalize_nid_postfix, statement);
    }

    void Read(sqlite3_stmt* statement) {
        Require(Step(statement) == SQLITE_ROW, "read bound value");
        const auto* data = static_cast<const unsigned char*>(Call(guest, sqlite3_column_blob,
            sqlite3_column_blob_nid_postfix, statement, 0));
        const int size = Call(guest, sqlite3_column_bytes, sqlite3_column_bytes_nid_postfix, statement, 0);
        activeTrace->Result(size);
        for (int i = 0; i < size; ++i) activeTrace->Result(data[i]);
        Call(guest, sqlite3_column_text16, sqlite3_column_text16_nid_postfix, statement, 0);
        activeTrace->Result(Reset(statement));
    }
};

std::vector<int> Run(bool guest, std::string_view mode) {
    alignas(8) std::array<unsigned char, 64> first{};
    alignas(8) std::array<unsigned char, 64> second{};
    std::memcpy(first.data(), u"hé€", 8);
    std::memcpy(second.data(), u"other", 12);
    Trace trace{{}, {first.data(), second.data(), nullptr}};
    activeTrace = &trace;
    {
        const char* encoding = mode == "conversion" ? "PRAGMA encoding='UTF-8'" : "PRAGMA encoding='UTF-16le'";
        Database database(guest, encoding);
        if (mode == "errors") {
            for (bool text : {false, true}) {
                for (int index : {0, 2, INT_MIN + 1, INT_MAX}) {
                    for (const void* pointer : {static_cast<const void*>(first.data()), static_cast<const void*>(nullptr)}) {
                        sqlite3_stmt* statement = database.Prepare();
                        trace.Result(database.Bind(statement, index, pointer, 8, text, 1));
                        trace.Result(database.Finalize(statement));
                    }
                }
                trace.Result(database.Bind(nullptr, 1, first.data(), 8, text, 2));
                trace.Result(database.Bind(nullptr, 1, nullptr, 8, text, 1));
                sqlite3_stmt* statement = database.Prepare();
                trace.Result(database.Bind(statement, 1, first.data(), 8, text, 1));
                trace.Result(database.Step(statement));
                trace.Result(database.Bind(statement, 1, second.data(), 8, text, 2));
                trace.Result(database.Reset(statement));
                trace.Result(database.Finalize(statement));
                statement = database.Prepare();
                const int limit = sqlite3_limit(database.db, SQLITE_LIMIT_LENGTH, 4);
                trace.Result(database.Bind(statement, 1, first.data(), 8, text, 1));
                sqlite3_limit(database.db, SQLITE_LIMIT_LENGTH, limit);
                trace.Result(database.Finalize(statement));
            }
            sqlite3_stmt* statement = database.Prepare();
            trace.Result(database.Bind(statement, 2, first.data(), -1, true, 1));
            trace.Result(database.Finalize(statement));
        } else {
            for (bool text : {false, true}) {
                for (int size : {0, 6, 8}) {
                    sqlite3_stmt* statement = database.Prepare();
                    trace.Result(database.Bind(statement, 1, first.data(), size, text, 1));
                    database.Read(statement);
                    trace.Result(database.Clear(statement));
                    trace.Result(database.Finalize(statement));
                }
                sqlite3_stmt* statement = database.Prepare();
                trace.Result(database.Bind(statement, 1, first.data(), 6, text, 1));
                trace.Result(database.Bind(statement, 1, second.data(), 8, text, 2));
                trace.Result(Call(guest, sqlite3_bind_int, sqlite3_bind_int_nid_postfix, statement, 1, 42));
                trace.Result(database.Bind(statement, 1, first.data(), 6, text, 2));
                trace.Result(Call(guest, sqlite3_bind_null, sqlite3_bind_null_nid_postfix, statement, 1));
                trace.Result(database.Bind(statement, 1, first.data(), 6, text, 1));
                trace.Result(database.Bind(statement, 1, nullptr, 8, text, 2));
                trace.Result(database.Finalize(statement));
                for (int callback : {0, -1}) {
                    statement = database.Prepare();
                    trace.Result(database.Bind(statement, 1, first.data(), 6, text, callback));
                    if (callback == -1) first[0] ^= 0x20;
                    database.Read(statement);
                    trace.Result(database.Finalize(statement));
                    if (callback == -1) first[0] ^= 0x20;
                }
            }
            for (int size : {-1, -2, INT_MIN}) {
                sqlite3_stmt* statement = database.Prepare();
                trace.Result(database.Bind(statement, 1, first.data(), size, true, 1));
                database.Read(statement);
                trace.Result(database.Finalize(statement));
            }
            sqlite3_stmt* firstStatement = database.Prepare();
            sqlite3_stmt* secondStatement = database.Prepare();
            trace.Result(database.Bind(firstStatement, 1, first.data(), 8, false, 1));
            trace.Result(database.Bind(secondStatement, 1, first.data(), 8, false, 2));
            trace.Result(database.Finalize(secondStatement));
            trace.Result(database.Finalize(firstStatement));
        }
    }
    activeTrace = nullptr;
    return trace.events;
}

void Check(std::string_view mode) {
    const auto native = Run(false, mode);
    const auto guest = Run(true, mode);
    if (native == guest) return;
    std::size_t index = 0;
    while (index < native.size() && index < guest.size() && native[index] == guest[index]) ++index;
    std::fprintf(stderr, "mode %.*s differs at event %zu: native=%d guest=%d, counts=%zu/%zu\n",
        static_cast<int>(mode.size()), mode.data(), index, index < native.size() ? native[index] : INT_MIN,
        index < guest.size() ? guest[index] : INT_MIN, native.size(), guest.size());
    Require(false, "guest result and destructor trace matches bundled SQLite");
}

std::vector<char> ReadDatabase(const char* path) {
    std::ifstream input(path, std::ios::binary);
    std::vector<char> bytes(std::istreambuf_iterator<char>{input}, {});
    Require(bytes.size() > 16384, "read source");
    return bytes;
}

void Archive() {
    const auto previous = std::filesystem::current_path();
    const auto root = AppArchiveFixture::EnterFreshRoot("anyps5-sqlite-archive");
    sqlite3* db = nullptr;
    Require(sqlite3_open("source.db", &db) == SQLITE_OK, "create native database");
    Require(sqlite3_exec(db, "CREATE TABLE t(v); INSERT INTO t VALUES(zeroblob(16384))", nullptr, nullptr, nullptr) == SQLITE_OK,
        "write multiple pages");
    Require(sqlite3_close(db) == SQLITE_OK, "close source");
    const auto bytes = ReadDatabase("source.db");
    Require(sqlite3_open("source.db", &db) == SQLITE_OK, "reopen source");
    Require(sqlite3_exec(db, "PRAGMA journal_mode=WAL", nullptr, nullptr, nullptr) == SQLITE_OK, "select write-ahead logging");
    Require(sqlite3_close(db) == SQLITE_OK, "close logged source");
    const auto logged = ReadDatabase("source.db");
    Require(logged[18] == 2 && logged[19] == 2, "source uses write-ahead logging");
    AppArchiveFixture::WriteArchive(root / "app0.zar", {{"data.db", bytes}, {"logged.db", logged}, {"shadow.db", bytes},
        {"pending.db", logged}, {"pending.db-wal", {'w'}}, {"rolled.db", bytes}, {"rolled.db-journal", {'j'}}, {"beside.db", logged}, {"empty.db", logged}, {"empty.db-wal", {}}});
    { std::ofstream log("app0/beside.db-wal", std::ios::binary); log << "w"; }
    std::filesystem::rename("source.db", "app0/shadow.db");
    for (const auto& [path, flags] : {std::pair{"/app0/data.db", SQLITE_OPEN_READONLY},
             std::pair{"/app0/data.db", SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE}, std::pair{"/app0/logged.db", SQLITE_OPEN_READONLY}}) {
        Require(sqlite3_open_v2_nid_postfix(path, &db, flags, nullptr) == SQLITE_OK, "open archived database");
        Require(sqlite3_db_readonly(db, "main") == 1, "archive is read-only");
        sqlite3_stmt* statement = nullptr;
        Require(sqlite3_prepare_v2(db, "SELECT hex(substr(v,16383,2)) FROM t", -1, &statement, nullptr) == SQLITE_OK, "prepare query");
        Require(sqlite3_step(statement) == SQLITE_ROW && std::strcmp(reinterpret_cast<const char*>(sqlite3_column_text(statement, 0)), "0000") == 0,
            "read overflow page");
        Require(sqlite3_finalize(statement) == SQLITE_OK, "finalize query");
        Require(sqlite3_exec(db, "DELETE FROM t", nullptr, nullptr, nullptr) == SQLITE_READONLY, "reject archived write");
        Require(sqlite3_close(db) == SQLITE_OK, "close archive");
        Require(!std::filesystem::exists("app0/data.db"), "no loose copy");
        Require(!std::filesystem::exists("app0/logged.db") && !std::filesystem::exists("app0/logged.db-wal"), "no loose log");
    }
    for (const char* path : {"/app0/pending.db", "/app0/rolled.db", "/app0/beside.db"}) {
        Require(sqlite3_open_v2_nid_postfix(path, &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_CANTOPEN, "refuse a database with pending changes beside it");
        Require(sqlite3_close(db) == SQLITE_OK, "close refused database");
    }
    Require(sqlite3_open_v2_nid_postfix("/app0/empty.db", &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK, "open a database with an empty log");
    Require(sqlite3_close(db) == SQLITE_OK, "close the database with an empty log");
    Require(sqlite3_open_v2_nid_postfix("/app0/shadow.db", &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK, "open loose override");
    Require(sqlite3_exec(db, "DELETE FROM t", nullptr, nullptr, nullptr) == SQLITE_OK, "loose override remains writable");
    Require(sqlite3_close(db) == SQLITE_OK, "close override");
    std::filesystem::current_path(previous);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
}

void Registration() {
    Require(sqlite3_initialize() == SQLITE_OK, "initialize");
    constexpr int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    auto* native = sqlite3_vfs_find(nullptr);
    auto* memory = sqlite3_vfs_find("memdb");
    Require(native != nullptr, "native default VFS");
    std::atomic<bool> stop{false};
    std::atomic<int> ready{0};
    std::atomic<int> failures{0};
    std::array<std::thread, 4> threads;
    for (auto& thread : threads) {
        thread = std::thread([&] {
            ready.fetch_add(1);
            while (!stop.load()) {
                if (!sqlite3_vfs_find(nullptr)) failures.fetch_add(1);
            }
        });
    }
    while (ready.load() != static_cast<int>(threads.size())) std::this_thread::yield();
    sqlite3* db = nullptr;
    const int opened = sqlite3_open_v2_nid_postfix(":memory:", &db, flags, nullptr);
    stop.store(true);
    for (auto& thread : threads) thread.join();
    Require(opened == SQLITE_OK, "guest open");
    Require(sqlite3_close_nid_postfix(db) == SQLITE_OK, "guest close");
    Require(failures.load() == 0, "a default VFS stays registered while the guest VFS is installed");
    auto* guest = sqlite3_vfs_find(nullptr);
    Require(guest != native && guest->pAppData == native, "guest VFS wraps the native default");
    Require(sqlite3_vfs_find(native->zName) == guest, "native VFS unregistered");
    Require(sqlite3_vfs_find("memdb") == memory, "memdb stays registered");
}

}

int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "lifetime";
    Require(mode == "lifetime" || mode == "errors" || mode == "conversion" || mode == "threads" ||
        mode == "registration" || mode == "archive", "mode");
    if (mode == "archive") {
        Archive();
    } else if (mode == "threads") {
        std::array<std::thread, 8> threads;
        for (auto& thread : threads) thread = std::thread([] { Check("lifetime"); Check("errors"); });
        for (auto& thread : threads) thread.join();
    } else if (mode == "registration") {
        Registration();
    } else {
        Check(mode);
    }
    return 0;
}
