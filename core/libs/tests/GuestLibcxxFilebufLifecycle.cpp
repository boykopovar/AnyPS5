#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using ConversionState = std::array<std::byte, 0x80>;

struct BufferWindow {
    char* current;
    char* end;
};

struct BufferArea {
    char* begin;
    char* current;
    char* end;
};

struct Filebuf {
    const LibcxxStreambufVtable* vtable;
    GuestLocale::LibcxxLocale locale;
    BufferArea get;
    BufferArea put;
    char* external;
    BufferWindow externalWindow;
    std::byte smallBuffer[8];
    std::size_t externalSize;
    char* internal;
    std::size_t internalSize;
    FileStream* file;
    const void* codecvt;
    ConversionState conversion;
    ConversionState previousConversion;
    std::uint32_t openMode;
    std::uint32_t currentMode;
    std::uint8_t ownsExternal;
    std::uint8_t ownsInternal;
    std::uint8_t alwaysNoconv;
};

static_assert(offsetof(Filebuf, external) == 0x40);
static_assert(offsetof(Filebuf, file) == 0x78);
static_assert(offsetof(Filebuf, codecvt) == 0x80);
static_assert(offsetof(Filebuf, openMode) == 0x188);
static_assert(offsetof(Filebuf, alwaysNoconv) == 0x192);
static_assert(sizeof(Filebuf) == 0x198);

constexpr std::uint32_t Out = 0x10;
constexpr std::uint32_t Trunc = 0x20;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

bool AllZero(const std::byte* data, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        if (data[i] != std::byte{0}) return false;
    }
    return true;
}

std::string ReadAll(const char* path) {
    std::FILE* file = std::fopen(path, "rb");
    Require(file != nullptr, "open temporary file for verification");
    std::string content;
    char chunk[64];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), file);
        if (got == 0) {
            Require(std::ferror(file) == 0, "read temporary file for verification");
            break;
        }
        content.append(chunk, got);
    }
    std::fclose(file);
    return content;
}

void CheckNullRejected() {
    bool threw = false;
    try {
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "constructor rejects null pointer");
}

void CheckConstructedState(const char* path) {
    alignas(Filebuf) std::byte storage[sizeof(Filebuf)];
    std::memset(storage, 0x5a, sizeof(storage));
    auto* const buffer = reinterpret_cast<Filebuf*>(storage);

    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(buffer);

    Require(buffer->vtable != nullptr, "vtable installed");
    const auto* const vtableWords = reinterpret_cast<const std::uintptr_t*>(buffer->vtable);
    Require(vtableWords[-2] == 0, "vtable offset-to-top is 0");
    const auto* const type = reinterpret_cast<const LibcException::TypeRecord*>(vtableWords[-1]);
    Require(type != nullptr && std::strcmp(type->name, "NSt3__113basic_filebufIcNS_11char_traitsIcEEEE") == 0,
            "vtable RTTI name matches basic_filebuf<char>");
    Require(type->base == reinterpret_cast<const LibcException::TypeRecord*>(
                              &_ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE_nid_postfix),
            "vtable RTTI base matches basic_streambuf<char>");
    Require(buffer->vtable->destroy != nullptr && buffer->vtable->deleteObject != nullptr &&
                buffer->vtable->imbue != nullptr && buffer->vtable->setbuf != nullptr &&
                buffer->vtable->seekoff != nullptr && buffer->vtable->seekpos != nullptr &&
                buffer->vtable->sync != nullptr && buffer->vtable->showmanyc != nullptr &&
                buffer->vtable->xsgetn != nullptr && buffer->vtable->underflow != nullptr &&
                buffer->vtable->uflow != nullptr && buffer->vtable->pbackfail != nullptr &&
                buffer->vtable->xsputn != nullptr && buffer->vtable->overflow != nullptr,
            "all basic_filebuf vtable slots populated");

    Require(_ZNKSt3__16localeeqERKS0__nid_postfix(&buffer->locale, _ZNSt3__16locale7classicEv_nid_postfix()),
            "base streambuf locale is classic");
    Require(buffer->get.begin == nullptr && buffer->get.current == nullptr && buffer->get.end == nullptr,
            "get area initialized empty");
    Require(buffer->put.begin == nullptr && buffer->put.current == nullptr && buffer->put.end == nullptr,
            "put area initialized empty");
    Require(buffer->external != nullptr && buffer->externalSize == 4096 && buffer->ownsExternal == 1,
            "default 4096-byte owned external buffer allocated");
    Require(buffer->externalWindow.current == nullptr && buffer->externalWindow.end == nullptr,
            "external window initialized empty");
    Require(buffer->internal == nullptr && buffer->internalSize == 0 && buffer->ownsInternal == 0,
            "no internal buffer allocated for noconv classic codecvt");
    Require(buffer->file == nullptr, "file pointer initialized null");
    Require(buffer->codecvt != nullptr && buffer->alwaysNoconv == 1,
            "classic codecvt facet cached with alwaysNoconv");
    Require(buffer->openMode == 0 && buffer->currentMode == 0, "open and current modes initialized zero");
    Require(AllZero(buffer->smallBuffer, sizeof(buffer->smallBuffer)), "small buffer zeroed");
    Require(AllZero(buffer->conversion.data(), buffer->conversion.size()), "conversion state zeroed");
    Require(AllZero(buffer->previousConversion.data(), buffer->previousConversion.size()),
            "previous conversion state zeroed");

    Require(buffer->vtable->sync(buffer) == 0, "virtual sync succeeds on unopened filebuf");

    Require(_ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(buffer, path, Out | Trunc) == buffer,
            "constructed filebuf opens output file");
    const char payload[] = "filebuf-ctor";
    Require(buffer->vtable->xsputn(reinterpret_cast<LibcxxStreambuf*>(buffer), payload, sizeof(payload) - 1) ==
            static_cast<std::int64_t>(sizeof(payload) - 1),
            "virtual xsputn writes through constructed filebuf");
    Require(_ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5closeEv_nid_postfix(buffer) == buffer,
            "close flushes constructed filebuf");
    Require(ReadAll(path) == payload, "flushed bytes match written payload");
    Require(std::remove(path) == 0, "remove temporary file");

    Require(buffer->vtable->setbuf(buffer, nullptr, 0) == buffer, "release owned buffer before teardown");
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(reinterpret_cast<LibcxxStreambuf*>(buffer));
}

void CheckDestructorNullRejected() {
    bool threw = false;
    try {
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "destructor rejects null pointer");
}

void CheckDestructorFlushesOpenFile(const char* path) {
    alignas(Filebuf) std::byte storage[sizeof(Filebuf)];
    auto* const buffer = reinterpret_cast<Filebuf*>(storage);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(buffer);
    const auto* const filebufVtable = buffer->vtable;

    Require(_ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(buffer, path, Out | Trunc) == buffer,
            "open output file for destructor flush check");
    const char payload[] = "flushed-by-dtor";
    Require(buffer->vtable->xsputn(reinterpret_cast<LibcxxStreambuf*>(buffer), payload, sizeof(payload) - 1) ==
            static_cast<std::int64_t>(sizeof(payload) - 1),
            "write buffered output without explicit close");

    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(buffer);

    Require(buffer->file == nullptr, "destructor closes open file");
    Require(buffer->ownsExternal == 0 && buffer->ownsInternal == 0, "destructor clears buffer ownership flags");
    Require(buffer->external == nullptr && buffer->internal == nullptr, "destructor clears buffer pointers");
    Require(buffer->vtable != nullptr && buffer->vtable != filebufVtable,
            "destructor transitions vtable to basic_streambuf");
    Require(ReadAll(path) == payload, "destructor flushes pending bytes to disk");
    Require(std::remove(path) == 0, "remove temporary file after destructor flush");
}

void CheckDestructorOwnedAndBorrowedBuffers() {
    alignas(Filebuf) std::byte unopenedStorage[sizeof(Filebuf)];
    auto* const unopened = reinterpret_cast<Filebuf*>(unopenedStorage);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(unopened);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(unopened);
    Require(unopened->file == nullptr && unopened->ownsExternal == 0 && unopened->ownsInternal == 0,
            "unopened filebuf destroys cleanly");

    alignas(Filebuf) std::byte borrowedStorage[sizeof(Filebuf)];
    auto* const borrowed = reinterpret_cast<Filebuf*>(borrowedStorage);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(borrowed);
    char stackBuffer[64];
    std::memset(stackBuffer, 'B', sizeof(stackBuffer));
    Require(borrowed->vtable->setbuf(borrowed, stackBuffer, sizeof(stackBuffer)) == borrowed,
            "install borrowed stack buffer");
    Require(borrowed->external == stackBuffer && borrowed->ownsExternal == 0,
            "borrowed buffer is not owned");
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(borrowed);
    Require(stackBuffer[0] == 'B' && stackBuffer[sizeof(stackBuffer) - 1] == 'B',
            "destructor does not corrupt or free borrowed buffer");

    alignas(Filebuf) std::byte ownedBothStorage[sizeof(Filebuf)];
    auto* const ownedBoth = reinterpret_cast<Filebuf*>(ownedBothStorage);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(ownedBoth);
    ownedBoth->internal = static_cast<char*>(_Znam_nid_postfix(64));
    ownedBoth->internalSize = 64;
    ownedBoth->ownsInternal = 1;
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(ownedBoth);
    Require(ownedBoth->ownsExternal == 0 && ownedBoth->ownsInternal == 0,
            "destructor releases both owned external and owned internal buffers");

    struct FilebufDeletingVtable {
        void* destroy;
        void (APS5_VABI* deleteObject)(void*);
    };
    auto* const heapBuffer = static_cast<Filebuf*>(_Znwm_nid_postfix(sizeof(Filebuf)));
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(heapBuffer);
    reinterpret_cast<const FilebufDeletingVtable*>(heapBuffer->vtable)->deleteObject(heapBuffer);
}

} // namespace

int main(int argc, char** argv) {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    if (argc == 3 && std::string_view(argv[2]) == "--dtor") {
        CheckDestructorNullRejected();
        CheckDestructorFlushesOpenFile(argv[1]);
        CheckDestructorOwnedAndBorrowedBuffers();
        std::puts("PASS: libc++ filebuf destructor");
        return 0;
    }
    Require(argc == 2, "supply a temporary file path");
    CheckNullRejected();
    CheckConstructedState(argv[1]);
    std::puts("PASS: libc++ filebuf constructor");
    return 0;
}
