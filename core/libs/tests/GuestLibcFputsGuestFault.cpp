#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "tests/TemporaryFile.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "fputs guest fault check failed at %d\n", line);
        std::abort();
    }
}
#define Require(condition) Require((condition), __LINE__)

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* ReadableThenUnreadablePages(std::size_t readable) {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * (readable + 1), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr);
    std::memset(pages, 'a', bytes * readable);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes * readable, bytes, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * (readable + 1), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 'a', bytes * readable);
    Require(mprotect(pages + bytes * readable, bytes, PROT_NONE) == 0);
#endif
    return pages;
}

static bool Faults(void (*call)(FileStream*), FileStream* stream) {
    errno = 71;
    try {
        call(stream);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        return message.starts_with("fputs_nid_postfix") && message.find("faults on") != std::string::npos && errno == 71;
    }
    return false;
}

static unsigned char* gPageEnd;

static void WriteNull(FileStream* stream) { fputs_nid_postfix(nullptr, stream); }
static void WriteUnreadable(FileStream* stream) { fputs_nid_postfix(reinterpret_cast<const char*>(gPageEnd), stream); }
static void WriteUnterminated(FileStream* stream) { fputs_nid_postfix(reinterpret_cast<const char*>(gPageEnd - 2), stream); }

int main() {
    FileStream stream(TemporaryFile::Open());
    Require(stream.IsOpen());
    std::FILE* host = TemporaryFile::Open();
    Require(host != nullptr);
    Require(fputs_nid_postfix("ok", &stream) == std::fputs("ok", host));
    Require(fputs_nid_postfix("", &stream) == std::fputs("", host));
    Require(std::fclose(host) == 0);
    Require(Faults(WriteNull, &stream));

    char longText[600];
    std::memset(longText, 'b', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = '\0';
    Require(fputs_nid_postfix(longText, &stream) >= 0);
    Require(fflush_nid_postfix(&stream) == 0);
    Require(fseek_nid_postfix(&stream, 0, SEEK_SET) == 0);
    char written[608];
    Require(fgets_nid_postfix(written, sizeof(written), &stream) == written);
    Require(std::strcmp(written, (std::string("ok") + longText).c_str()) == 0);

    const std::size_t page = PageBytes();
    unsigned char* pages = ReadableThenUnreadablePages(1);
    gPageEnd = pages + page;
    Require(Faults(WriteUnreadable, &stream));

    std::memcpy(gPageEnd - 3, "xy", 3);
    Require(fputs_nid_postfix(reinterpret_cast<const char*>(gPageEnd - 3), &stream) >= 0);

    gPageEnd[-2] = 'z';
    gPageEnd[-1] = 'z';
    Require(Faults(WriteUnterminated, &stream));

#ifdef _WIN32
    char path[MAX_PATH];
    Require(GetTempFileNameA(".", "ap5", 0, path) != 0);
    std::FILE* seed = std::fopen(path, "wb");
#else
    const auto pattern = (std::filesystem::temp_directory_path() / "anyps5-fputs-ro-XXXXXX").string();
    std::string pathStorage = pattern;
    char* path = pathStorage.data();
    const int descriptor = mkstemp(path);
    Require(descriptor >= 0);
    std::FILE* seed = fdopen(descriptor, "wb");
#endif
    Require(seed != nullptr);
    Require(std::fputs("seed", seed) >= 0);
    Require(std::fclose(seed) == 0);
    std::FILE* input = std::fopen(path, "rb");
    Require(input != nullptr);
    FileStream refused(input);
    Require(fputs_nid_postfix(longText, &refused) == -1);
    Require(fputs_nid_postfix(reinterpret_cast<const char*>(gPageEnd - 2), &refused) == -1);
    Require(Faults(WriteUnreadable, &refused));
    Require(fclose_nid_postfix(&refused) == 0);
    Require(std::remove(path) == 0);

    stream.Close();
    Require(fputs_nid_postfix(reinterpret_cast<const char*>(gPageEnd), &stream) == -1);
    return 0;
}
