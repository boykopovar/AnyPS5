#include "prx/libSceNKWebKitRequirements/include/Sqlite.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>
#endif

namespace {

sqlite3_vfs* NativeVfs(sqlite3_vfs* vfs) {
    return static_cast<sqlite3_vfs*>(vfs->pAppData);
}

template<auto TCallback, class... TArgs>
int ForwardVfs(sqlite3_vfs* vfs, TArgs... arguments) {
    auto* native = NativeVfs(vfs);
    return (native->*TCallback)(native, arguments...);
}

int GuestFullPathname(sqlite3_vfs* vfs, const char* name, int size, char* result) {
    auto* native = NativeVfs(vfs);
    try {
        const auto host = ResolveArchivedPath_nid_no_patch(name).u8string();
        return native->xFullPathname(native, reinterpret_cast<const char*>(host.c_str()), size, result);
    } catch (const std::bad_alloc&) {
        return SQLITE_NOMEM;
    } catch (...) {
        return SQLITE_CANTOPEN;
    }
}

struct ArchiveFile : sqlite3_file {
    AppArchiveNode node;
};

int ArchiveRead(sqlite3_file* file, void* buffer, int amount, sqlite3_int64 offset) {
    const auto& node = static_cast<ArchiveFile*>(file)->node;
    try {
        const auto read = AppArchiveRead_nid_no_patch(node.Handle, offset, buffer, amount);
        if (read == static_cast<std::uint64_t>(amount)) return SQLITE_OK;
        std::memset(static_cast<char*>(buffer) + read, 0, amount - read);
        return SQLITE_IOERR_SHORT_READ;
    } catch (const std::bad_alloc&) {
        return SQLITE_IOERR_NOMEM;
    } catch (...) {
        return SQLITE_IOERR_READ;
    }
}

const sqlite3_io_methods ArchiveMethods{
    1,
    [](sqlite3_file* file) { file->pMethods = nullptr; return SQLITE_OK; },
    ArchiveRead,
    [](sqlite3_file*, const void*, int, sqlite3_int64) { return SQLITE_READONLY; },
    [](sqlite3_file*, sqlite3_int64) { return SQLITE_READONLY; },
    [](sqlite3_file*, int) { return SQLITE_OK; },
    [](sqlite3_file* file, sqlite3_int64* size) {
        *size = static_cast<sqlite3_int64>(static_cast<ArchiveFile*>(file)->node.Size);
        return SQLITE_OK;
    },
    [](sqlite3_file*, int) { return SQLITE_OK; },
    [](sqlite3_file*, int) { return SQLITE_OK; },
    [](sqlite3_file*, int* reserved) { *reserved = 0; return SQLITE_OK; },
    [](sqlite3_file*, int, void*) { return SQLITE_NOTFOUND; },
    [](sqlite3_file*) { return 0; },
    [](sqlite3_file*) { return SQLITE_IOCAP_IMMUTABLE; },
};

bool PendingSidecar(std::filesystem::path sidecar, const char* suffix) {
    sidecar += suffix;
    AppArchiveNode node{};
    if (AppArchiveOnly_nid_no_patch(sidecar)) return AppArchiveLookup_nid_no_patch(sidecar, &node) && node.Size != 0;
    std::error_code error;
    const auto size = std::filesystem::file_size(sidecar, error);
    return !error && size != 0;
}

int GuestFileOpen(sqlite3_vfs* vfs, sqlite3_filename name, sqlite3_file* file, int flags, int* outFlags) {
    auto* native = NativeVfs(vfs);
    int openedFlags = 0;
    int* actualFlags = outFlags ? outFlags : &openedFlags;
    if (name && (flags & SQLITE_OPEN_MAIN_DB)) {
        try {
            const std::filesystem::path host(std::u8string(name, name + std::strlen(name)));
            if (AppArchiveOnly_nid_no_patch(host)) {
                AppArchiveNode node{};
                if (!AppArchiveLookup_nid_no_patch(host, &node) || node.Directory ||
                    node.Size > std::numeric_limits<sqlite3_int64>::max()) return SQLITE_CANTOPEN;
                if (PendingSidecar(host, "-wal") || PendingSidecar(host, "-journal")) return SQLITE_CANTOPEN;
                new (file) ArchiveFile{{&ArchiveMethods}, node};
                *actualFlags = (flags & ~(SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE)) | SQLITE_OPEN_READONLY;
                return SQLITE_OK;
            }
        } catch (const std::bad_alloc&) {
            return SQLITE_NOMEM;
        } catch (...) {
            return SQLITE_CANTOPEN;
        }
    }
    const int result = native->xOpen(native, name, file, flags, actualFlags);
    if (result != SQLITE_OK || !name || !(flags & SQLITE_OPEN_MAIN_DB) || !(*actualFlags & SQLITE_OPEN_READWRITE)) {
        return result;
    }
    int error;
    try {
        const std::filesystem::path host(std::u8string(name, name + std::strlen(name)));
        for (const char* suffix : {"", "-wal", "-shm", "-journal"}) {
            auto path = host;
            path += suffix;
            RecordWrittenPath_nid_no_patch(path);
        }
        return SQLITE_OK;
    } catch (const std::bad_alloc&) {
        error = SQLITE_NOMEM;
    } catch (...) {
        error = SQLITE_IOERR;
    }
    file->pMethods->xClose(file);
    file->pMethods = nullptr;
    return error;
}

int RegisterGuestVfs() {
    auto* native = sqlite3_vfs_find(nullptr);
    if (!native) return SQLITE_CANTOPEN;
    static sqlite3_vfs guest{};
    guest.iVersion = native->iVersion >= 2 && native->xCurrentTimeInt64 ? 2 : 1;
    guest.szOsFile = std::max(native->szOsFile, static_cast<int>(sizeof(ArchiveFile)));
    guest.mxPathname = native->mxPathname;
    guest.zName = native->zName;
    guest.pAppData = native;
    guest.xOpen = GuestFileOpen;
    guest.xDelete = ForwardVfs<&sqlite3_vfs::xDelete>;
    guest.xAccess = ForwardVfs<&sqlite3_vfs::xAccess>;
    guest.xFullPathname = GuestFullPathname;
    guest.xRandomness = ForwardVfs<&sqlite3_vfs::xRandomness>;
    guest.xSleep = ForwardVfs<&sqlite3_vfs::xSleep>;
    guest.xCurrentTime = ForwardVfs<&sqlite3_vfs::xCurrentTime>;
    if (native->xGetLastError) guest.xGetLastError = ForwardVfs<&sqlite3_vfs::xGetLastError>;
    if (guest.iVersion >= 2) guest.xCurrentTimeInt64 = ForwardVfs<&sqlite3_vfs::xCurrentTimeInt64>;

    auto* memory = sqlite3_vfs_find("memdb");
    std::vector<sqlite3_vfs*> replaced;
    for (auto* registered = native; registered; registered = registered->pNext) {
        if (registered != memory) replaced.push_back(registered);
    }
    const int result = sqlite3_vfs_register(&guest, 1);
    if (result != SQLITE_OK) return result;
    for (auto* registered : replaced) sqlite3_vfs_unregister(registered);
    return SQLITE_OK;
}

int InitializeGuestVfs() {
    const int result = sqlite3_initialize();
    if (result != SQLITE_OK) return result;
    static const int registered = RegisterGuestVfs();
    return registered;
}

constexpr const char* GuestHooksKey = "anyps5.guest";

struct GuestHooks {
    NKWebKit::GuestSqliteBusy busy = nullptr;
    void* busyArgument = nullptr;
    NKWebKit::GuestSqliteAuthorizer authorizer = nullptr;
    void* authorizerArgument = nullptr;
    NKWebKit::GuestSqliteWalHook walHook = nullptr;
    void* walArgument = nullptr;
};

struct GuestCollation {
    NKWebKit::GuestSqliteCompare compare;
    NKWebKit::GuestSqliteDestructor destroy;
    void* argument;
};

struct GuestFunction {
    NKWebKit::GuestSqliteFunction function;
    NKWebKit::GuestSqliteFunction step;
    NKWebKit::GuestSqliteFinal final;
    void* application;
};

void FreeHooks(void* hooks) {
    delete static_cast<GuestHooks*>(hooks);
}

GuestHooks* Hooks(sqlite3* db) {
    if (auto* hooks = static_cast<GuestHooks*>(sqlite3_get_clientdata(db, GuestHooksKey))) {
        return hooks;
    }
    auto* hooks = new (std::nothrow) GuestHooks();
    if (hooks && sqlite3_set_clientdata(db, GuestHooksKey, hooks, FreeHooks) != SQLITE_OK) {
        return nullptr;
    }
    return hooks;
}

int CallBusy(void* hooks, int count) {
    auto* guest = static_cast<GuestHooks*>(hooks);
    return guest->busy(guest->busyArgument, count);
}

int CallAuthorizer(void* hooks, int action, const char* first, const char* second, const char* schema,
    const char* trigger) {
    auto* guest = static_cast<GuestHooks*>(hooks);
    if (guest->authorizer == nullptr) return SQLITE_OK;
    return guest->authorizer(guest->authorizerArgument, action, first, second, schema, trigger);
}

int CallWalHook(void* hooks, sqlite3* db, const char* schema, int frames) {
    auto* guest = static_cast<GuestHooks*>(hooks);
    return guest->walHook(guest->walArgument, db, schema, frames);
}

int CallCompare(void* collation, int leftSize, const void* left, int rightSize, const void* right) {
    auto* guest = static_cast<GuestCollation*>(collation);
    return guest->compare(guest->argument, leftSize, left, rightSize, right);
}

void DestroyCollation(void* collation) {
    auto* guest = static_cast<GuestCollation*>(collation);
    if (guest->destroy) {
        guest->destroy(guest->argument);
    }
    delete guest;
}

void CallFunction(sqlite3_context* context, int count, sqlite3_value** values) {
    static_cast<GuestFunction*>(sqlite3_user_data(context))->function(context, count, values);
}

void CallStep(sqlite3_context* context, int count, sqlite3_value** values) {
    static_cast<GuestFunction*>(sqlite3_user_data(context))->step(context, count, values);
}

void CallFinal(sqlite3_context* context) {
    static_cast<GuestFunction*>(sqlite3_user_data(context))->final(context);
}

void DestroyFunction(void* function) {
    delete static_cast<GuestFunction*>(function);
}

#ifdef _WIN32

void CallBindingDestructor(void* data, NKWebKit::GuestSqliteDestructor destructor) {
    destructor(data);
}

struct BindingDestructor {
    void* code = nullptr;

    ~BindingDestructor() {
        if (code) VirtualFree(code, 0, MEM_RELEASE);
    }
};

sqlite3_destructor_type HostDestructor(NKWebKit::GuestSqliteDestructor destructor) {
    if (!destructor) return SQLITE_STATIC;
    if (reinterpret_cast<std::intptr_t>(destructor) == -1) return SQLITE_TRANSIENT;
    static std::mutex mutex;
    static std::map<NKWebKit::GuestSqliteDestructor, std::unique_ptr<BindingDestructor>> destructors;
    std::lock_guard lock(mutex);
    if (const auto found = destructors.find(destructor); found != destructors.end()) {
        return reinterpret_cast<sqlite3_destructor_type>(found->second->code);
    }
    std::array<unsigned char, 26> bytes{
        0xF3, 0x0F, 0x1E, 0xFA, 0x48, 0xBA, 0, 0, 0, 0, 0, 0, 0, 0,
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0
    };
    const auto guest = reinterpret_cast<std::uintptr_t>(destructor);
    const auto host = reinterpret_cast<std::uintptr_t>(&CallBindingDestructor);
    static_assert(sizeof(guest) == 8);
    std::memcpy(bytes.data() + 6, &guest, sizeof(guest));
    std::memcpy(bytes.data() + 16, &host, sizeof(host));
    auto thunk = std::make_unique<BindingDestructor>();
    thunk->code = VirtualAlloc(nullptr, bytes.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!thunk->code) throw std::bad_alloc();
    std::memcpy(thunk->code, bytes.data(), bytes.size());
    DWORD previous;
    if (!VirtualProtect(thunk->code, bytes.size(), PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(GetCurrentProcess(), thunk->code, bytes.size())) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
    const auto result = reinterpret_cast<sqlite3_destructor_type>(thunk->code);
    destructors.emplace(destructor, std::move(thunk));
    return result;
}

#else

sqlite3_destructor_type HostDestructor(NKWebKit::GuestSqliteDestructor destructor) {
    return destructor;
}

#endif

constexpr std::size_t kHostPageSize = 4096;

void RequireGuestBytes(const void* source, std::size_t bytes, const char* caller) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (address > std::numeric_limits<std::uintptr_t>::max() - (bytes - 1)) {
        errno = savedErrno;
        GuestFault_nid_no_patch(caller);
    }
    std::array<char, kHostPageSize> chunk{};
    std::size_t offset = 0;
    while (offset < bytes) {
        const auto current = address + offset;
        const std::size_t pageRemain = kHostPageSize - static_cast<std::size_t>(current & (kHostPageSize - 1));
        const std::size_t count = std::min(pageRemain, bytes - offset);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(current), count)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        offset += count;
    }
    errno = savedErrno;
}

void RequireGuestCString(const char* source, const char* caller) {
    const int savedErrno = errno;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    std::array<char, kHostPageSize> chunk{};
    std::size_t offset = 0;
    for (;;) {
        if (address > std::numeric_limits<std::uintptr_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        const auto current = address + offset;
        const std::size_t pageRemain = kHostPageSize - static_cast<std::size_t>(current & (kHostPageSize - 1));
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(current), pageRemain)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        if (std::memchr(chunk.data(), '\0', pageRemain) != nullptr) {
            errno = savedErrno;
            return;
        }
        if (pageRemain > std::numeric_limits<std::size_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        offset += pageRemain;
    }
}

void RequireGuestUtf16String(const void* source, const char* caller) {
    const int savedErrno = errno;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    std::array<char, kHostPageSize> chunk{};
    std::size_t offset = 0;
    unsigned char pending = 0;
    bool havePending = false;
    for (;;) {
        if (address > std::numeric_limits<std::uintptr_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        const auto current = address + offset;
        const std::size_t pageRemain = kHostPageSize - static_cast<std::size_t>(current & (kHostPageSize - 1));
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(current), pageRemain)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        std::size_t index = 0;
        if (havePending) {
            if (pending == 0 && static_cast<unsigned char>(chunk[0]) == 0) {
                errno = savedErrno;
                return;
            }
            havePending = false;
            index = 1;
        }
        while (index + 1 < pageRemain) {
            if (chunk[index] == 0 && chunk[index + 1] == 0) {
                errno = savedErrno;
                return;
            }
            index += 2;
        }
        if (index < pageRemain) {
            pending = static_cast<unsigned char>(chunk[index]);
            havePending = true;
        }
        if (pageRemain > std::numeric_limits<std::size_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        offset += pageRemain;
    }
}

}

extern "C" {

int APS5_VABI sqlite3_bind_blob_nid_postfix(sqlite3_stmt* statement, int index, const void* data, int size,
    NKWebKit::GuestSqliteDestructor destructor) {
    if (data && size > 0) RequireGuestBytes(data, static_cast<std::size_t>(size), __func__);
    return sqlite3_bind_blob(statement, index, data, size, HostDestructor(destructor));
}

int APS5_VABI sqlite3_bind_double_nid_postfix(sqlite3_stmt* statement, int index, double value) {
    return sqlite3_bind_double(statement, index, value);
}

int APS5_VABI sqlite3_bind_int_nid_postfix(sqlite3_stmt* statement, int index, int value) {
    return sqlite3_bind_int(statement, index, value);
}

int APS5_VABI sqlite3_bind_int64_nid_postfix(sqlite3_stmt* statement, int index, std::int64_t value) {
    return sqlite3_bind_int64(statement, index, value);
}

int APS5_VABI sqlite3_bind_null_nid_postfix(sqlite3_stmt* statement, int index) {
    return sqlite3_bind_null(statement, index);
}

int APS5_VABI sqlite3_bind_parameter_count_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_bind_parameter_count(statement);
}

int APS5_VABI sqlite3_bind_text_nid_postfix(sqlite3_stmt* statement, int index, const char* text, int size,
    NKWebKit::GuestSqliteDestructor destructor) {
    if (text) {
        if (size < 0) RequireGuestCString(text, __func__);
        else RequireGuestBytes(text, static_cast<std::size_t>(size), __func__);
    }
    return sqlite3_bind_text(statement, index, text, size, HostDestructor(destructor));
}

int APS5_VABI sqlite3_bind_text16_nid_postfix(sqlite3_stmt* statement, int index, const void* text, int size,
    NKWebKit::GuestSqliteDestructor destructor) {
    if (text) {
        if (size < 0) RequireGuestUtf16String(text, __func__);
        else RequireGuestBytes(text, static_cast<std::size_t>(size & ~1), __func__);
    }
    return sqlite3_bind_text16(statement, index, text, size, HostDestructor(destructor));
}

int APS5_VABI sqlite3_busy_handler_nid_postfix(sqlite3* db, NKWebKit::GuestSqliteBusy handler, void* argument) {
    if (!db || !handler) {
        return sqlite3_busy_handler(db, nullptr, nullptr);
    }
    sqlite3_mutex_enter(sqlite3_db_mutex(db));
    GuestHooks* hooks = Hooks(db);
    int result = SQLITE_NOMEM;
    if (hooks) {
        hooks->busy = handler;
        hooks->busyArgument = argument;
        result = sqlite3_busy_handler(db, CallBusy, hooks);
    }
    sqlite3_mutex_leave(sqlite3_db_mutex(db));
    return result;
}

int APS5_VABI sqlite3_busy_timeout_nid_postfix(sqlite3* db, int milliseconds) {
    return sqlite3_busy_timeout(db, milliseconds);
}

int APS5_VABI sqlite3_changes_nid_postfix(sqlite3* db) {
    return sqlite3_changes(db);
}

int APS5_VABI sqlite3_clear_bindings_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_clear_bindings(statement);
}

int APS5_VABI sqlite3_close_nid_postfix(sqlite3* db) {
    return sqlite3_close(db);
}

const void* APS5_VABI sqlite3_column_blob_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_blob(statement, column);
}

int APS5_VABI sqlite3_column_bytes_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_bytes(statement, column);
}

int APS5_VABI sqlite3_column_bytes16_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_bytes16(statement, column);
}

const char* APS5_VABI sqlite3_column_decltype_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_decltype(statement, column);
}

double APS5_VABI sqlite3_column_double_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_double(statement, column);
}

int APS5_VABI sqlite3_column_int_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_int(statement, column);
}

std::int64_t APS5_VABI sqlite3_column_int64_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_int64(statement, column);
}

const char* APS5_VABI sqlite3_column_name_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_name(statement, column);
}

const void* APS5_VABI sqlite3_column_name16_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_name16(statement, column);
}

const unsigned char* APS5_VABI sqlite3_column_text_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_text(statement, column);
}

const void* APS5_VABI sqlite3_column_text16_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_text16(statement, column);
}

int APS5_VABI sqlite3_column_type_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_type(statement, column);
}

sqlite3_value* APS5_VABI sqlite3_column_value_nid_postfix(sqlite3_stmt* statement, int column) {
    return sqlite3_column_value(statement, column);
}

int APS5_VABI sqlite3_create_collation_v2_nid_postfix(sqlite3* db, const char* name, int encoding, void* argument,
    NKWebKit::GuestSqliteCompare compare, NKWebKit::GuestSqliteDestructor destroy) {
    auto* collation = new (std::nothrow) GuestCollation{compare, destroy, argument};
    if (!collation) {
        return SQLITE_NOMEM;
    }
    const int result = sqlite3_create_collation_v2(db, name, encoding, collation, compare ? CallCompare : nullptr,
        DestroyCollation);
    if (result != SQLITE_OK) {
        delete collation;
    }
    return result;
}

int APS5_VABI sqlite3_create_function_nid_postfix(sqlite3* db, const char* name, int arguments, int encoding,
    void* application, NKWebKit::GuestSqliteFunction function, NKWebKit::GuestSqliteFunction step,
    NKWebKit::GuestSqliteFinal final) {
    auto* guest = new (std::nothrow) GuestFunction{function, step, final, application};
    if (!guest) {
        return SQLITE_NOMEM;
    }
    return sqlite3_create_function_v2(db, name, arguments, encoding, guest, function ? CallFunction : nullptr,
        step ? CallStep : nullptr, final ? CallFinal : nullptr, DestroyFunction);
}

int APS5_VABI sqlite3_data_count_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_data_count(statement);
}

int APS5_VABI sqlite3_db_release_memory_nid_postfix(sqlite3* db) {
    return sqlite3_db_release_memory(db);
}

int APS5_VABI sqlite3_errcode_nid_postfix(sqlite3* db) {
    return sqlite3_errcode(db);
}

const char* APS5_VABI sqlite3_errmsg_nid_postfix(sqlite3* db) {
    return sqlite3_errmsg(db);
}

const char* APS5_VABI sqlite3_errstr_nid_postfix(int code) {
    return sqlite3_errstr(code);
}

int APS5_VABI sqlite3_extended_result_codes_nid_postfix(sqlite3* db, int enabled) {
    return sqlite3_extended_result_codes(db, enabled);
}

int APS5_VABI sqlite3_finalize_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_finalize(statement);
}

int APS5_VABI sqlite3_get_autocommit_nid_postfix(sqlite3* db) {
    return sqlite3_get_autocommit(db);
}

int APS5_VABI sqlite3_initialize_nid_postfix() {
    return sqlite3_initialize();
}

void APS5_VABI sqlite3_interrupt_nid_postfix(sqlite3* db) {
    sqlite3_interrupt(db);
}

std::int64_t APS5_VABI sqlite3_last_insert_rowid_nid_postfix(sqlite3* db) {
    return sqlite3_last_insert_rowid(db);
}

sqlite3_stmt* APS5_VABI sqlite3_next_stmt_nid_postfix(sqlite3* db, sqlite3_stmt* statement) {
    return sqlite3_next_stmt(db, statement);
}

int APS5_VABI sqlite3_open_v2_nid_postfix(const char* filename, sqlite3** db, int flags, const char* vfs) {
    static_cast<void>(vfs);
    if (!db) return SQLITE_MISUSE;
    sqlite3* localDb = nullptr;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(db, sizeof(localDb));
        writable = write.Open() && GuestWritable_nid_no_patch(db, sizeof(localDb));
    }
    errno = savedErrno;
    if (!writable) return SQLITE_MISUSE;
    const int ready = InitializeGuestVfs();
    if (ready != SQLITE_OK) {
        const int copyErrno = errno;
        GuestCopyOut_nid_no_patch(db, &localDb, sizeof(localDb));
        errno = copyErrno;
        return ready;
    }
    const int result = sqlite3_open_v2(filename, &localDb, flags, nullptr);
    const int copyErrno = errno;
    const bool copiedOut = GuestCopyOut_nid_no_patch(db, &localDb, sizeof(localDb));
    errno = copyErrno;
    if (!copiedOut) {
        if (localDb) sqlite3_close(localDb);
        return SQLITE_MISUSE;
    }
    return result;
}

int APS5_VABI sqlite3_prepare_v2_nid_postfix(sqlite3* db, const char* sql, int size, sqlite3_stmt** statement,
    const char** tail) {
    return sqlite3_prepare_v2(db, sql, size, statement, tail);
}

int APS5_VABI sqlite3_reset_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_reset(statement);
}

void APS5_VABI sqlite3_result_error_nid_postfix(sqlite3_context* context, const char* message, int size) {
    sqlite3_result_error(context, message, size);
}

int APS5_VABI sqlite3_set_authorizer_nid_postfix(sqlite3* db, NKWebKit::GuestSqliteAuthorizer authorizer,
    void* argument) {
    if (!db) {
        return sqlite3_set_authorizer(db, nullptr, nullptr);
    }
    sqlite3_mutex_enter(sqlite3_db_mutex(db));
    GuestHooks* hooks = Hooks(db);
    int result = SQLITE_NOMEM;
    if (hooks) {
        hooks->authorizer = authorizer;
        hooks->authorizerArgument = argument;
        result = sqlite3_set_authorizer(db, CallAuthorizer, hooks);
    }
    sqlite3_mutex_leave(sqlite3_db_mutex(db));
    return result;
}

const char* APS5_VABI sqlite3_sql_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_sql(statement);
}

int APS5_VABI sqlite3_step_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_step(statement);
}

int APS5_VABI sqlite3_stmt_busy_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_stmt_busy(statement);
}

int APS5_VABI sqlite3_stmt_readonly_nid_postfix(sqlite3_stmt* statement) {
    return sqlite3_stmt_readonly(statement);
}

int APS5_VABI sqlite3_total_changes_nid_postfix(sqlite3* db) {
    return sqlite3_total_changes(db);
}

void* APS5_VABI sqlite3_user_data_nid_postfix(sqlite3_context* context) {
    return static_cast<GuestFunction*>(sqlite3_user_data(context))->application;
}

int APS5_VABI sqlite3_value_bytes_nid_postfix(sqlite3_value* value) {
    return sqlite3_value_bytes(value);
}

double APS5_VABI sqlite3_value_double_nid_postfix(sqlite3_value* value) {
    return sqlite3_value_double(value);
}

const unsigned char* APS5_VABI sqlite3_value_text_nid_postfix(sqlite3_value* value) {
    return sqlite3_value_text(value);
}

const void* APS5_VABI sqlite3_value_text16_nid_postfix(sqlite3_value* value) {
    return sqlite3_value_text16(value);
}

int APS5_VABI sqlite3_value_type_nid_postfix(sqlite3_value* value) {
    return sqlite3_value_type(value);
}

int APS5_VABI sqlite3_wal_checkpoint_v2_nid_postfix(sqlite3* db, const char* schema, int mode, int* logFrames,
    int* checkpointedFrames) {
    return sqlite3_wal_checkpoint_v2(db, schema, mode, logFrames, checkpointedFrames);
}

void* APS5_VABI sqlite3_wal_hook_nid_postfix(sqlite3* db, NKWebKit::GuestSqliteWalHook hook, void* argument) {
    sqlite3_mutex_enter(sqlite3_db_mutex(db));
    GuestHooks* hooks = Hooks(db);
    void* previous = nullptr;
    if (hooks) {
        void* host = sqlite3_wal_hook(db, hook ? CallWalHook : nullptr, hook ? hooks : nullptr);
        previous = host == hooks ? hooks->walArgument : host;
        hooks->walHook = hook;
        hooks->walArgument = argument;
    }
    sqlite3_mutex_leave(sqlite3_db_mutex(db));
    return previous;
}

}
