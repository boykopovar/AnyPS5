#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Fiopen check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

constexpr int In = 0x01, Out = 0x02, Ate = 0x04, App = 0x08, Trunc = 0x10, Nocreate = 0x20, Noreplace = 0x40,
    Binary = 0x80;
constexpr int GuestEinval = 22;
constexpr int GuestEnoent = 2;

static int g_violations = 0;
static std::string g_violation;

static void APS5_VABI RecordViolation(const char* message, void* pointer, int error) {
    Require(pointer == nullptr && error == GuestEinval);
    ++g_violations;
    g_violation = message;
}

static bool Reported(const char* message) {
    const bool matched = g_violations == 1 && g_violation == message;
    g_violations = 0;
    return matched;
}

static FileStream* Open(const char* name, int mode) {
    return _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(name, mode, 0x1b6);
}

static std::string Contents(const char* name) {
    auto* stream = fopen_nid_postfix(name, "rb");
    Require(stream != nullptr);
    std::string text;
    for (int c; (c = std::fgetc(stream->GetHandle())) != EOF;) text += static_cast<char>(c);
    fclose_nid_postfix(stream);

    return text;
}

static void Write(FileStream* stream, const char* text) {
    Require(stream != nullptr);
    Require(std::fputs(text, stream->GetHandle()) >= 0);
    fclose_nid_postfix(stream);

}

static bool Exists(const char* name) {
    auto* stream = fopen_nid_postfix(name, "r");
    if (stream) fclose_nid_postfix(stream);
    return stream != nullptr;
}

int main() {
    const std::filesystem::path dir = "guest_fiopen_dir";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directory(dir);
    const char* file = "guest_fiopen_dir/a";
    const char* missing = "guest_fiopen_dir/missing";

    for (int mode : {0, Ate, Trunc, Binary, Nocreate, Noreplace, In | Trunc, In | Trunc | Binary, Out | App | Trunc,
            In | Out | App | Trunc, Trunc | Binary, App | Trunc}) {
        Require(Open(missing, mode) == nullptr);
        Require(!Exists(missing));
    }

    Write(Open(file, Out), "abc");
    Require(Contents(file) == "abc");

    void* const previousHandler = set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(&RecordViolation));
    FileStream* checkedStream = &_Stdout_nid_postfix;
    Require(fopen_s_nid_postfix(&checkedStream, nullptr, "rb") == GuestEinval);
    Require(checkedStream == nullptr && Reported("fopen_s: bad argument"));
    checkedStream = &_Stderr_nid_postfix;
    Require(fopen_s_nid_postfix(&checkedStream, file, nullptr) == GuestEinval);
    Require(checkedStream == nullptr && Reported("fopen_s: bad argument"));
    Require(fopen_s_nid_postfix(nullptr, file, "rb") == GuestEinval && Reported("fopen_s: bad FILE ** argument"));
    Require(fopen_s_nid_postfix(nullptr, nullptr, nullptr) == GuestEinval && Reported("fopen_s: bad FILE ** argument"));
    set_constraint_handler_s_nid_postfix(previousHandler);
    checkedStream = &_Stdout_nid_postfix;
    Require(fopen_s_nid_postfix(&checkedStream, file, "rb") == 0);
    Require(checkedStream != nullptr);
    Require(fclose_nid_postfix(checkedStream) == 0);
    checkedStream = &_Stdout_nid_postfix;
    Require(fopen_s_nid_postfix(&checkedStream, missing, "rb") == GuestEnoent);
    Require(checkedStream == nullptr);

    auto* stream = Open(file, In);
    Require(stream != nullptr && std::fgetc(stream->GetHandle()) == 'a');
    fclose_nid_postfix(stream);

    stream = Open(file, In);
    Require(stream != nullptr);
    std::fputc('x', stream->GetHandle());
    fclose_nid_postfix(stream);

    Require(Contents(file) == "abc");

    Write(Open(file, App), "d");
    Require(Contents(file) == "abcd");
    Write(Open(file, Out | App | Binary), "e");
    Require(Contents(file) == "abcde");

    stream = Open(file, In | Ate);
    Require(stream != nullptr && ftello_nid_postfix(stream) == 5);
    fclose_nid_postfix(stream);

    stream = Open(file, In | Binary);
    Require(stream != nullptr && ftello_nid_postfix(stream) == 0);
    fclose_nid_postfix(stream);

    Require(Open(file, Out | Noreplace) == nullptr);
    Require(Open(file, In | Out | Binary | Noreplace) == nullptr);
    Require(Open(file, App | Noreplace) == nullptr);
    Require(Contents(file) == "abcde");
    stream = Open(file, In | Noreplace);
    Require(stream != nullptr);
    fclose_nid_postfix(stream);

    stream = Open(file, In | Binary | Noreplace);
    Require(stream != nullptr);
    fclose_nid_postfix(stream);

    Require(Open(missing, Out | Nocreate) == nullptr);
    Require(!Exists(missing));
    Write(Open(file, Out | Nocreate), "X");
    Require(Contents(file) == "Xbcde");
    stream = Open(file, Out | Nocreate | Binary | Ate);
    Require(stream != nullptr && ftello_nid_postfix(stream) == 5);
    Write(stream, "f");
    Require(Contents(file) == "Xbcdef");

    stream = Open(file, In | Out);
    Require(stream != nullptr && std::fgetc(stream->GetHandle()) == 'X');
    fclose_nid_postfix(stream);

    Require(Contents(file) == "Xbcdef");

    Write(Open(file, In | Out | App), "g");
    Require(Contents(file) == "Xbcdefg");

    Write(Open(file, In | Out | Trunc | Binary), "h");
    Require(Contents(file) == "h");
    Write(Open(file, Out | Trunc), "ij");
    Require(Contents(file) == "ij");
    Write(Open(file, Out | Binary), "k");
    Require(Contents(file) == "k");

    Write(Open(missing, Out | Noreplace), "new");
    Require(Contents(missing) == "new");
    Write(Open(missing, Out | Trunc | Nocreate), "w+");
    Require(Contents(missing) == "w+");
    std::filesystem::remove(dir / "missing");
    Write(Open(missing, Out | Trunc | Nocreate), "created");
    Require(Contents(missing) == "created");

    stream = Open(file, In | 0x100 | 0x8000);
    Require(stream != nullptr && std::fgetc(stream->GetHandle()) == 'k');
    fclose_nid_postfix(stream);

    constexpr int V2Binary = 0x20, V2Nocreate = 0x40, V2Noreplace = 0x80;
    const auto openV2 = [](const char* name, int mode) {
        return _ZNSt8__sce_v27_FiopenEPKcii_nid_postfix(name, mode, 0x1b6);
    };
    const char* v2 = "guest_fiopen_dir/v2";
    for (const int mode : {Out | V2Nocreate, Out | V2Binary | 0x100, -1}) {
        Require(openV2(v2, mode) == nullptr);
        Require(!Exists(v2));
    }
    Write(openV2(v2, Out | V2Binary), "abc");
    for (const int mode : {In | V2Noreplace, In | Trunc, Out | App | Trunc,
             In | Out | V2Noreplace, Out | V2Binary | V2Noreplace}) {
        Require(openV2(v2, mode) == nullptr);
        Require(Contents(v2) == "abc");
    }
    Write(openV2(v2, Out | V2Nocreate), "A");
    stream = openV2(v2, In | V2Binary | Ate);
    Require(stream != nullptr && ftello_nid_postfix(stream) == 3);
    Require(fclose_nid_postfix(stream) == 0);
    Write(openV2(v2, App | V2Binary), "d");
    Require(Contents(v2) == "Abcd");
    const char* exclusive = "guest_fiopen_dir/v2-exclusive";
    Write(openV2(exclusive, Out | V2Binary | V2Noreplace), "new");
    Require(Contents(exclusive) == "new");
    const char* update = "guest_fiopen_dir/v2-update";
    Require(openV2(update, Out | V2Nocreate) == nullptr);
    Require(!Exists(update));
    Write(openV2(update, Out | Trunc | V2Nocreate), "created");
    Require(Contents(update) == "created");

#if defined(__linux__) || defined(__APPLE__)
#ifdef __APPLE__
    auto* full = funopen(nullptr, nullptr, [](void*, const char*, int) { errno = ENOSPC; return -1; }, nullptr, nullptr);
#else
    auto* full = std::fopen("/dev/full", "wb");
#endif
    Require(full != nullptr);
    auto* fullStream = new FileStream(full, true);
    Require(std::fwrite("buffered", 1, 8, full) == 8);
    Require(fclose_nid_postfix(fullStream) == EOF);
#endif

    std::filesystem::remove_all(dir);
    return 0;
}
