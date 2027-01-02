#include "prx/libSceFontFt/include/Api.hpp"
#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontDriver.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "tests/AppArchiveFixture.hpp"
#include "tests/FontFixture.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cerrno>
#include <limits>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Font check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

namespace {

std::uintptr_t g_detachBufferAddr = 0;
std::uintptr_t g_detachSizeAddr = 0;
std::size_t g_detachBufferHits = 0;
std::size_t g_detachSizeHits = 0;

void DetachHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_detachBufferAddr && bytes == sizeof(void*)) ++g_detachBufferHits;
    if (address == g_detachSizeAddr && bytes == sizeof(std::uint32_t)) ++g_detachSizeHits;
    errno = EIO;
}

}

static void CheckAttributeGuestMemory(FontHandle font) {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    int original = 0;
    Require(sceFontGetAttribute(font, 0, &original) == SCE_FONT_OK);
    for (const auto offset : {page, page - sizeof(int) / 2}) {
        auto* output = reinterpret_cast<int*>(memory + offset);
        Require(sceFontDefineAttribute(nullptr, 123, output) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
        errno = EDOM;
        Require(sceFontDefineAttribute(font, 123, output) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == EDOM);
        int current = 0;
        Require(sceFontGetAttribute(font, 0, &current) == SCE_FONT_OK && current == original);
    }
    std::memset(memory, 0xa5, page);
    auto* exact = reinterpret_cast<int*>(memory + page - sizeof(int));
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    errno = EDOM;
    Require(sceFontDefineAttribute(font, 123, exact) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == EDOM);
    for (std::size_t i = 0; i < page; ++i) Require(memory[i] == 0xa5);
    int current = 0;
    Require(sceFontGetAttribute(font, 0, &current) == SCE_FONT_OK && current == original);
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    for (const int value : {std::numeric_limits<int>::min(), -1, 0, std::numeric_limits<int>::max()}) {
        errno = EDOM;
        Require(sceFontDefineAttribute(font, value, exact) == SCE_FONT_OK && errno == EDOM);
        Require(*exact == current);
        Require(sceFontGetAttribute(font, 0, &current) == SCE_FONT_OK && current == value);
        for (std::size_t i = 0; i < page - sizeof(int); ++i) Require(memory[i] == 0xa5);
    }
    Require(sceFontDefineAttribute(font, original, nullptr) == SCE_FONT_OK);
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

static void SetFontDirectory(const std::filesystem::path& directory) {
#ifdef _WIN32
    Require(_wputenv_s(L"ANYPS5_SYSTEM_FONTS", directory.wstring().c_str()) == 0);
#else
    Require(::setenv("ANYPS5_SYSTEM_FONTS", directory.c_str(), 1) == 0);
#endif
}

static int allocations = 0;
static void* APS5_VABI Allocate(void*, std::uint32_t size) {
    ++allocations;
    return std::malloc(size);
}
static void APS5_VABI Release(void*, void* pointer) {
    if (pointer) --allocations;
    std::free(pointer);
}

struct HeldBlock {
    void* pointer;
    std::uint32_t size;
    bool released;
};

static std::vector<HeldBlock> heldBlocks;
static std::size_t heldBlockLimit = SIZE_MAX;

static void* APS5_VABI HoldAllocate(void*, std::uint32_t size) {
    if (heldBlocks.size() >= heldBlockLimit) return nullptr;
    void* pointer = std::malloc(size);
    heldBlocks.push_back({pointer, size, false});
    return pointer;
}

static void APS5_VABI HoldRelease(void*, void* pointer) {
    for (HeldBlock& block : heldBlocks) {
        if (block.pointer == pointer && !block.released) {
            block.released = true;
            return;
        }
    }
    Require(false);
}

static const HeldBlock* HeldBlockOf(const void* pointer) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    for (const HeldBlock& block : heldBlocks) {
        const auto begin = reinterpret_cast<std::uintptr_t>(block.pointer);
        if (address >= begin && address - begin < block.size) return &block;
    }
    return nullptr;
}

static std::uint32_t APS5_VABI CoarsePixelResolution() {
    return 16;
}

static int APS5_VABI WideFontResolution(Font::FontObj*, std::uint32_t* resolution, float* scale) {
    *resolution = 0x12345678;
    *scale = 12.5f;
    return SCE_FONT_OK;
}

using FontFixture::BuildFont;
using FontFixture::Words;

static std::vector<unsigned char> EmptyGlyphFont() {
    return BuildFont(1, {});
}

static std::vector<unsigned char> KerningFont() {
    return BuildFont(3, {
        {"cmap", Words({0, 1, 3, 1, 0, 12, 4, 40, 0, 6, 4, 1, 2, 'A', 'V', 0xFFFF, 0, 'A', 'V', 0xFFFF, 1 - 'A', 2 - 'V', 1, 0, 0, 0})},
        {"kern", Words({0, 1, 0, 20, 1, 1, 6, 0, 0, 1, 2, -200})},
    });
}

struct ParsedText {
    const char* text;
    std::size_t at;
    FontHandle font;
};

static std::int32_t APS5_VABI ParseText(FontTextSource* source, void** order, FontTextParseResult* result) {
    auto* parsed = static_cast<ParsedText*>(source->textObject);
    *order = const_cast<char*>(parsed->text + parsed->at);
    if (parsed->text[parsed->at] == 0) {
        result->Terminate.terminateCode = 0;
        return 0;
    }
    result->FontCode.font = parsed->font;
    result->FontCode.code = static_cast<unsigned char>(parsed->text[parsed->at++]);
    return 1;
}

static std::int32_t APS5_VABI ParseLine(FontTextSource* source, void** order, FontTextParseResult* result) {
    auto* parsed = static_cast<ParsedText*>(source->textObject);
    *order = const_cast<char*>(parsed->text + parsed->at);
    if (parsed->text[parsed->at] == '\n') {
        result->Terminate.terminateCode = '\n';
        return 0;
    }
    result->FontCode.font = parsed->font;
    result->FontCode.code = static_cast<unsigned char>(parsed->text[parsed->at++]);
    return 1;
}

struct ParsedCodes {
    const std::uint32_t* codes;
    std::size_t count;
    std::size_t at;
    FontHandle font;
};

static std::int32_t APS5_VABI ParseCodes(FontTextSource* source, void** order, FontTextParseResult* result) {
    auto* parsed = static_cast<ParsedCodes*>(source->textObject);
    *order = const_cast<std::uint32_t*>(parsed->codes + parsed->at);
    if (parsed->at == parsed->count) {
        result->Terminate.terminateCode = 0;
        return 0;
    }
    result->FontCode.font = parsed->font;
    result->FontCode.code = parsed->codes[parsed->at++];
    return 1;
}

static void CheckWritingDoesNotOwnCharacters(const FontMemory* memory, FontHandle font) {
    const std::string text(32, 'A');
    ParsedText parsed{text.c_str(), 0, font};
    FontTextSource source{};
    Require(sceFontTextSourceInit(&source, parsed.text, static_cast<std::uint32_t>(text.size()), ParseText, &parsed) == SCE_FONT_OK);
    FontTextCharacter* characters = nullptr;
    const auto create = [&] {
        parsed.at = 0;
        FontString string = nullptr;
        Require(sceFontCreateString(memory, &source, nullptr, &string) == SCE_FONT_OK);
        std::uint32_t count = 0;
        characters = sceFontStringRefersTextCharacters(string, &count);
        Require(characters != nullptr && count == text.size());
        return string;
    };
    const auto steps = [](FontWriting* writing) {
        std::size_t count = 0;
        while (sceFontWritingRefersRenderStep(writing) != nullptr) ++count;
        return count;
    };
#ifdef __GLIBC__
    const auto before = mallinfo2().uordblks;
#endif
    const int allocationsBefore = allocations;
    for (int i = 0; i < 512; ++i) {
        FontString string = create();
        FontWriting writing{};
        Require(sceFontWritingInit(&writing, string, characters) == SCE_FONT_OK && steps(&writing) == text.size());
        Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    }
    Require(allocations == allocationsBefore);
#ifdef __GLIBC__
    Require(static_cast<long long>(mallinfo2().uordblks) - static_cast<long long>(before) < 256 * 1024);
#endif
    FontString string = create();
    FontWriting first{};
    Require(sceFontWritingInit(&first, string, characters) == SCE_FONT_OK);
    FontWritingMetrics metrics{1.0f, 2.0f, {3.0f, 4.0f, 5.0f, 6.0f}};
    const auto metricsAreZero = [&] {
        return metrics.advanceX == 0.0f && metrics.advanceY == 0.0f && metrics.Extent.top == 0.0f && metrics.Extent.bottom == 0.0f && metrics.Extent.left == 0.0f && metrics.Extent.right == 0.0f;
    };
    Require(sceFontWritingGetRenderMetrics(nullptr, &metrics) == SCE_FONT_ERROR_INVALID_PARAMETER && metricsAreZero());
    Require(sceFontWritingGetRenderMetrics(&first, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingGetRenderMetrics(&first, &metrics) == SCE_FONT_OK);
    Require(sceFontWritingSetMaskInvisible(&first, 1) == SCE_FONT_OK);
    Require(sceFontWritingSetMaskInvisible(&first, 0) == SCE_FONT_OK);
    Require(sceFontWritingSetMaskInvisible(&first, 2) == SCE_FONT_ERROR_INVALID_PARAMETER);
    FontWriting copy;
    std::memcpy(&copy, &first, sizeof(copy));
    Require(steps(&first) == text.size() && steps(&copy) == text.size());
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    string = create();
    Require(sceFontWritingInit(&first, string, characters) == SCE_FONT_OK && sceFontWritingInit(&copy, string, characters) == SCE_FONT_OK);
    Require(steps(&first) == text.size() && steps(&copy) == text.size());
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    FontString other = create();
    const FontTextCharacter* otherCharacters = characters;
    string = create();
    FontWriting failed{};
    Require(sceFontWritingInit(&failed, string, characters) == SCE_FONT_OK);
    Require(sceFontWritingInit(&failed, string, otherCharacters) == SCE_FONT_ERROR_INVALID_PARAMETER && sceFontWritingRefersRenderStep(&failed) == nullptr);
    Require(sceFontDestroyString(&string) == SCE_FONT_OK && sceFontDestroyString(&other) == SCE_FONT_OK);
}

static void CheckWritingAfterStringDestroyed(FontHandle font) {
    const FontMemoryInterface iface{HoldAllocate, HoldRelease, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
    const std::string text(32, 'A');
    ParsedText parsed{text.c_str(), 0, font};
    FontTextSource source{};
    Require(sceFontTextSourceInit(&source, parsed.text, static_cast<std::uint32_t>(text.size()), ParseText, &parsed) == SCE_FONT_OK);
    const auto create = [&](FontTextCharacter** characters) {
        parsed.at = 0;
        FontString string = nullptr;
        Require(sceFontCreateString(&memory, &source, nullptr, &string) == SCE_FONT_OK && HeldBlockOf(string) != nullptr);
        std::uint32_t count = 0;
        *characters = sceFontStringRefersTextCharacters(string, &count);
        Require(*characters != nullptr && count == text.size());
        Require(HeldBlockOf(*characters) != nullptr && HeldBlockOf(*characters + count - 1) == HeldBlockOf(*characters));
        return string;
    };
    const auto steps = [](FontWriting* writing) {
        std::size_t count = 0;
        while (sceFontWritingRefersRenderStep(writing) != nullptr) ++count;
        return count;
    };
    const FontWritingLetterStep unset{};
    const FontWritingLetterStep* letter = nullptr;
    FontTextCharacter* characters = nullptr;
    parsed.at = 0;
    FontString string = nullptr;
    const std::size_t blocksBefore = heldBlocks.size();
    heldBlockLimit = blocksBefore + 1;
    Require(sceFontCreateString(&memory, &source, nullptr, &string) == SCE_FONT_ERROR_ALLOCATION_FAILED && string == nullptr);
    errno = 71;
    Require(sceFontCreateString(&memory, &source, nullptr, reinterpret_cast<FontString*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    const auto stale = reinterpret_cast<FontString>(std::uintptr_t{0x20});
    string = stale;
    Require(sceFontCreateString(&memory, reinterpret_cast<FontTextSource*>(0x10), nullptr, &string) == SCE_FONT_ERROR_INVALID_PARAMETER && string == nullptr);
    string = stale;
    Require(sceFontCreateString(reinterpret_cast<const FontMemory*>(0x10), &source, nullptr, &string) == SCE_FONT_ERROR_INVALID_MEMORY && string == nullptr);
    FontMemory unreadableInterface = memory;
    unreadableInterface.iface = reinterpret_cast<const FontMemoryInterface*>(0x10);
    Require(sceFontCreateString(&unreadableInterface, &source, nullptr, &string) == SCE_FONT_ERROR_INVALID_MEMORY && string == nullptr);
    Require(sceFontCreateString(&memory, &source, reinterpret_cast<const FontCreateStringDetail*>(0x10), &string) == SCE_FONT_ERROR_INVALID_PARAMETER && string == nullptr);
    Require(errno == 71 && heldBlocks.size() == blocksBefore + 1);
    heldBlockLimit = SIZE_MAX;
    Require(heldBlocks.size() == blocksBefore + 1 && heldBlocks.back().released);
    FontString failedString = static_cast<FontString>(heldBlocks.back().pointer);
    Require(sceFontDestroyString(&failedString) == SCE_FONT_ERROR_INVALID_STRING && failedString == nullptr);
    string = create(&characters);
    FontString staleHandle = string;
    const void* destroyed = string;
    FontWriting writing{};
    Require(sceFontWritingInit(&writing, string, characters) == SCE_FONT_OK && sceFontWritingRefersRenderStep(&writing) != nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &letter) == characters && letter != nullptr);
    Require(sceFontWritingRefersRenderStep(&writing) != nullptr);
    FontWriting copy;
    std::memcpy(&copy, &writing, sizeof(copy));
    Require(sceFontDestroyString(&string) == SCE_FONT_OK && string == nullptr);
    Require(HeldBlockOf(destroyed)->released && HeldBlockOf(characters)->released);
    for (FontWriting* stale : {&writing, &copy}) {
        letter = &unset;
        Require(sceFontWritingRefersRenderStepCharacter(stale, &letter) == nullptr && letter == nullptr);
        Require(sceFontWritingRefersRenderStep(stale) == nullptr);
    }
    Require(sceFontWritingInit(&copy, staleHandle, characters) == SCE_FONT_ERROR_INVALID_STRING && sceFontWritingRefersRenderStep(&copy) == nullptr);
    Require(sceFontDestroyString(&staleHandle) == SCE_FONT_ERROR_INVALID_STRING && staleHandle == nullptr);
    FontTextCharacter* fresh = nullptr;
    string = create(&fresh);
    Require(sceFontWritingInit(&writing, string, fresh + 1) == SCE_FONT_OK && sceFontWritingInit(&copy, string, fresh) == SCE_FONT_OK);
    Require(steps(&writing) == text.size() - 1 && sceFontWritingRefersRenderStepCharacter(&writing, &letter) == fresh + text.size() - 1);
    Require(steps(&copy) == text.size());
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    const std::uint32_t rtlCodes[]{0x62F, 0x62E, 0x648, 0x644};
    ParsedCodes rtl{rtlCodes, 4, 0, font};
    FontTextSource rtlSource{};
    Require(sceFontTextSourceInit(&rtlSource, rtlCodes, 4, ParseCodes, &rtl) == SCE_FONT_OK);
    heldBlockLimit = heldBlocks.size() + 2;
    Require(sceFontCreateString(&memory, &rtlSource, nullptr, &string) == SCE_FONT_ERROR_ALLOCATION_FAILED && !string);
    heldBlockLimit = SIZE_MAX;
    rtl.at = 0;
    Require(sceFontCreateString(&memory, &rtlSource, nullptr, &string) == SCE_FONT_OK);
    std::uint32_t visualCount = 0;
    auto* logical = sceFontStringRefersTextCharacters(string, &visualCount);
    auto* full = sceFontStringRefersRenderCharacters(string, nullptr, nullptr, &visualCount);
    Require(full && visualCount == 4 && HeldBlockOf(full) && HeldBlockOf(full + 3) == HeldBlockOf(full));
    heldBlockLimit = heldBlocks.size();
    Require(!sceFontStringRefersRenderCharacters(string, logical + 1, logical + 2, &visualCount) && !visualCount);
    heldBlockLimit = SIZE_MAX;
    auto* part = sceFontStringRefersRenderCharacters(string, logical + 1, logical + 2, &visualCount);
    Require(part && visualCount == 2 && HeldBlockOf(part) && HeldBlockOf(part + 1) == HeldBlockOf(part));
    Require(sceFontStringRefersRenderCharacters(string, nullptr, nullptr, &visualCount) == full);
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    for (const HeldBlock& block : heldBlocks) {
        Require(block.released);
        std::free(block.pointer);
    }
    heldBlocks.clear();
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
}

static void CheckTextCodes(const FontMemory* memory, FontHandle font) {
    ParsedText parsed{"AVA", 0, font};
    FontTextSource source{};
    Require(sceFontTextSourceInit(&source, parsed.text, 3, ParseText, &parsed) == SCE_FONT_OK);
    FontString string = nullptr;
    Require(sceFontCreateString(memory, &source, nullptr, &string) == SCE_FONT_OK && string != nullptr);
    std::uint32_t count = 0;
    FontTextCharacter* characters = sceFontStringRefersTextCharacters(string, &count);
    Require(characters != nullptr && count == 3);
    FontHandle characterFont = font;
    std::uint32_t characterCode = 'A';
    Require(sceFontCharacterGetTextFontCode(nullptr, &characterFont, &characterCode) == SCE_FONT_ERROR_INVALID_PARAMETER && characterFont == nullptr && characterCode == 0);
    Require(sceFontCharacterGetTextFontCode(nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontCharacterGetTextFontCode(characters, nullptr, &characterCode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontCharacterGetTextFontCode(characters, &characterFont, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontCharacterGetTextFontCode(characters, &characterFont, &characterCode) == SCE_FONT_OK && characterFont == font && characterCode == 'A');
    void* textOrder = characters;
    Require(sceFontCharacterGetTextOrder(characters, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontCharacterGetTextOrder(nullptr, &textOrder) == SCE_FONT_ERROR_INVALID_PARAMETER && textOrder == nullptr);
    Require(sceFontCharacterGetTextOrder(characters, &textOrder) == SCE_FONT_OK && textOrder == characters->textOrder);
    int bidiLevel = -1;
    Require(sceFontCharacterGetBidiLevel(characters, &bidiLevel) == SCE_FONT_OK && bidiLevel >= 0);
    errno = 71;
    Require(sceFontCharacterGetBidiLevel(characters, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontCharacterGetTextFontCode(characters, reinterpret_cast<FontHandle*>(0x10), &characterCode) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontCharacterGetTextFontCode(characters, &characterFont, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    characterFont = font;
    characterCode = 'A';
    Require(sceFontCharacterGetTextFontCode(reinterpret_cast<const FontTextCharacter*>(0x10), &characterFont, &characterCode) == SCE_FONT_ERROR_INVALID_PARAMETER && characterFont == nullptr && characterCode == 0 && errno == 71);
    Require(sceFontCharacterGetTextFontCode(reinterpret_cast<const FontTextCharacter*>(0x10), nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontCharacterGetTextOrder(characters, reinterpret_cast<void**>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    textOrder = characters;
    Require(sceFontCharacterGetTextOrder(reinterpret_cast<const FontTextCharacter*>(0x10), &textOrder) == SCE_FONT_ERROR_INVALID_PARAMETER && textOrder == nullptr && errno == 71);
    Require(sceFontStringGetWritingForm(string) == 0x12);
    Require(sceFontStringGetTerminateCode(string) == 0 && sceFontStringGetTerminateOrder(string) == parsed.text + 3);
    ParsedText line{"AV\nA", 0, font};
    FontTextSource lineSource{};
    Require(sceFontTextSourceInit(&lineSource, line.text, 4, ParseLine, &line) == SCE_FONT_OK);
    FontString lineString = nullptr;
    Require(sceFontCreateString(memory, &lineSource, nullptr, &lineString) == SCE_FONT_OK && lineString != nullptr);
    std::uint32_t lineCount = 0;
    Require(sceFontStringRefersTextCharacters(lineString, &lineCount) != nullptr && lineCount == 2);
    Require(sceFontStringGetTerminateCode(lineString) == '\n' && sceFontStringGetTerminateOrder(lineString) == line.text + 2);
    Require(sceFontDestroyString(&lineString) == SCE_FONT_OK);
    FontCreateStringDetail detail{};
    detail.detailId = 0x0FD4;
    detail.defaultFont = font;
    line.at = 0;
    Require(sceFontCreateString(memory, &lineSource, &detail, &lineString) == SCE_FONT_OK && lineString != nullptr);
    Require(sceFontStringRefersTextCharacters(lineString, &lineCount) != nullptr && lineCount == 2);
    Require(sceFontDestroyString(&lineString) == SCE_FONT_OK);
    detail.detailType = 2;
    Require(sceFontCreateString(memory, &lineSource, &detail, &lineString) == SCE_FONT_ERROR_INVALID_PARAMETER && lineString == nullptr);
    FontString rtlString = nullptr;
    Require(sceFontTextSourceSetWritingForm(&source, 0x11) == SCE_FONT_OK && sceFontCreateString(memory, &source, nullptr, &rtlString) == SCE_FONT_OK);
    Require(sceFontStringGetWritingForm(rtlString) == 0x11);
    Require(sceFontDestroyString(&rtlString) == SCE_FONT_OK);
    Require(sceFontTextSourceSetWritingForm(&source, 0x12) == SCE_FONT_OK && sceFontCreateString(memory, &source, nullptr, &rtlString) == SCE_FONT_OK);
    Require(sceFontStringGetWritingForm(rtlString) == 0x12);
    Require(sceFontDestroyString(&rtlString) == SCE_FONT_OK);
    Require(sceFontTextSourceSetWritingForm(&source, 0x10) == SCE_FONT_OK);
    FontTextSource* const unmapped = reinterpret_cast<FontTextSource*>(0x10);
    errno = 71;
    Require(sceFontTextSourceInit(unmapped, parsed.text, 3, ParseText, &parsed) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontTextSourceRewind(unmapped) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontTextSourceSetDefaultFont(unmapped, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontTextSourceSetWritingForm(unmapped, 0x10) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);

    const std::uint32_t latinCodes[]{'A', 0x00E9, 0x4E2D};
    const std::uint32_t greekCodes[]{0x03B1};
    const std::uint32_t digitsCodes[]{'1', '2', ' '};
    const std::uint32_t hebrewCodes[]{0x05E9, 0x05DC};
    const std::uint32_t arabicCodes[]{0x0627, 0x0644};
    const std::uint32_t syriacCodes[]{0x0710};
    const std::uint32_t thaanaCodes[]{0x0780};
    const std::uint32_t nkoCodes[]{0x07CA};
    const std::uint32_t hebrewLetterCodes[]{0xFB1D};
    const std::uint32_t arabicFormCodes[]{0xFE70};
    const std::uint32_t digitHebrewCodes[]{'1', ' ', 0x05D0};
    const std::uint32_t arabicNumericPrefix[]{0x0662, 0x066B, 0x0665, ' ', 0x0633};
    const std::uint32_t easternArabicNumericPrefix[]{0x06F2, ' ', 0x067E};
    const std::uint32_t arabicNumbersOnly[]{0x0661, 0x066C, 0x0665, 0x066A};
    const std::uint32_t arabicNumericPrefixLatin[]{0x0667, ' ', 'A', 0x05D0};
    const std::uint32_t hebrewLatinCodes[]{0x05D0, 'A'};
    const std::uint32_t latinHebrewCodes[]{'A', 0x05D0};
    const std::uint32_t punctuationLatin[]{0x060C, 'A'};
    const std::uint32_t combiningHebrew[]{0x0301, 0x05D0};
    const std::uint32_t romanHebrew[]{0x2160, 0x05D0};
    const std::uint32_t rlmLatinCodes[]{0x200F, 'A'};
    const std::uint32_t lrmHebrewCodes[]{0x200E, 0x05D0};
    const std::uint32_t embeddingCodes[]{0x202B, 'A'};
    const std::uint32_t overrideCodes[]{0x202E, 'A'};
    const std::uint32_t isolatedHebrewCodes[]{0x2067, 0x05D0, 0x2069, 'A'};
    const std::uint32_t isolatedLatinCodes[]{0x2066, 'A', 0x2069, 0x05D0};
    const std::uint32_t openIsolateCodes[]{0x2067, 0x05D0};
    const struct { const std::uint32_t* codes; std::size_t count; std::int32_t sourceForm; int expected; } forms[]{
        {latinCodes, 3, 0x10, 0x12},
        {greekCodes, 1, 0x10, 0x12},
        {digitsCodes, 3, 0x10, 0x12},
        {nullptr, 0, 0x10, 0x12},
        {hebrewCodes, 2, 0x10, 0x11},
        {arabicCodes, 2, 0x10, 0x11},
        {syriacCodes, 1, 0x10, 0x11},
        {thaanaCodes, 1, 0x10, 0x11},
        {nkoCodes, 1, 0x10, 0x11},
        {hebrewLetterCodes, 1, 0x10, 0x11},
        {arabicFormCodes, 1, 0x10, 0x11},
        {digitHebrewCodes, 3, 0x10, 0x11},
        {arabicNumericPrefix, 5, 0x10, 0x11},
        {easternArabicNumericPrefix, 3, 0x10, 0x11},
        {arabicNumbersOnly, 4, 0x10, 0x12},
        {arabicNumericPrefixLatin, 4, 0x10, 0x12},
        {hebrewLatinCodes, 2, 0x10, 0x11},
        {latinHebrewCodes, 2, 0x10, 0x12},
        {punctuationLatin, 2, 0x10, 0x12},
        {combiningHebrew, 2, 0x10, 0x11},
        {romanHebrew, 2, 0x10, 0x12},
        {rlmLatinCodes, 2, 0x10, 0x11},
        {lrmHebrewCodes, 2, 0x10, 0x12},
        {embeddingCodes, 2, 0x10, 0x12},
        {overrideCodes, 2, 0x10, 0x12},
        {isolatedHebrewCodes, 4, 0x10, 0x12},
        {isolatedLatinCodes, 4, 0x10, 0x11},
        {openIsolateCodes, 2, 0x10, 0x12},
        {hebrewCodes, 2, 0x11, 0x11},
        {hebrewCodes, 2, 0x12, 0x12},
        {latinCodes, 3, 0x11, 0x11},
        {latinCodes, 3, 0x12, 0x12},
    };
    for (const auto& form : forms) {
        ParsedCodes parsedCodes{form.codes, form.count, 0, font};
        FontTextSource codeSource{};
        FontString codeString = nullptr;
        Require(sceFontTextSourceInit(&codeSource, parsed.text, 3, ParseCodes, &parsedCodes) == SCE_FONT_OK);
        Require(sceFontTextSourceSetWritingForm(&codeSource, form.sourceForm) == SCE_FONT_OK);
        Require(sceFontCreateString(memory, &codeSource, nullptr, &codeString) == SCE_FONT_OK && codeString != nullptr);
        Require(sceFontStringGetWritingForm(codeString) == form.expected);
        Require(sceFontDestroyString(&codeString) == SCE_FONT_OK);
    }

    const std::uint32_t scan[]{0x641, 0x62D, 0x635, ' ', '1', '2'};
    const auto checkVisual = [&](const std::uint32_t* input, const std::uint32_t* expected,
                                 const unsigned* logical, std::uint32_t length, int form, bool firstRtl = true) {
        ParsedCodes codesIn{input, length, 0, font};
        FontTextSource src{};
        FontString str = nullptr;
        Require(sceFontTextSourceInit(&src, parsed.text, 3, ParseCodes, &codesIn) == SCE_FONT_OK);
        Require(sceFontTextSourceSetWritingForm(&src, form) == SCE_FONT_OK);
        Require(sceFontCreateString(memory, &src, nullptr, &str) == SCE_FONT_OK);
        std::uint32_t n = 0;
        auto* text = sceFontStringRefersTextCharacters(str, &n);
        Require(text && n == length);
        auto* render = sceFontStringRefersRenderCharacters(str, text, text + n - 1, &n);
        FontWriting writing{};
        Require(n == length && sceFontWritingInit(&writing, str, render) == SCE_FONT_OK);
        for (unsigned i = 0; i < length; ++i) {
            const auto* step = sceFontWritingRefersRenderStep(&writing);
            Require(step && step->glyphCode == expected[i] && step->advanceY == 0);
            const FontWritingLetterStep* letter = nullptr;
            Require(sceFontWritingRefersRenderStepCharacter(&writing, &letter) == text + logical[i]);
            Require(letter && letter->Components.textsIndex == logical[i] && letter->Components.glyphsIndex == i);
            Require(text[i].characterCode == input[i] && text[i].textOrder == input + i);
        }
        int level = 0;
        Require(sceFontCharacterGetBidiLevel(text, &level) == SCE_FONT_OK && ((level & 1) != 0) == firstRtl);
        if (input == latinCodes) Require(render == text);
        Require(!sceFontWritingRefersRenderStep(&writing));
        Require(sceFontWritingInit(&writing, str, text) == SCE_FONT_OK);
        Require(sceFontWritingRefersRenderStep(&writing));
        Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == text);
        for (unsigned i = 1; i < length; ++i) {
            Require(sceFontWritingRefersRenderStep(&writing));
            Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == text + i);
        }
        Require(!sceFontWritingRefersRenderStep(&writing));
        if (input == scan) {
            auto* digits = sceFontStringRefersRenderCharacters(str, text + 4, text + 5, &n);
            Require(n == 2 && sceFontWritingInit(&writing, str, digits) == SCE_FONT_OK);
            for (int j : {4, 5}) {
                Require(sceFontWritingRefersRenderStep(&writing));
                Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == text + j);
            }
            Require(!sceFontWritingRefersRenderStep(&writing));
            auto* part = sceFontStringRefersRenderCharacters(str, text + 1, text + 4, &n);
            Require(n == 4 && sceFontWritingInit(&writing, str, part) == SCE_FONT_OK);
            for (int j : {4, 3, 2, 1}) {
                Require(sceFontWritingRefersRenderStep(&writing));
                Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == text + j);
            }
        }
        Require(sceFontDestroyString(&str) == SCE_FONT_OK);
    };
    const unsigned forwardThree[]{0, 1, 2};
    checkVisual(latinCodes, latinCodes, forwardThree, 3, 0x10, false);
    const std::uint32_t hebrewVisual[]{0x05DC, 0x05E9};
    const unsigned reverseTwo[]{1, 0};
    checkVisual(hebrewCodes, hebrewVisual, reverseTwo, 2, 0x10);
    const std::uint32_t hebrewLines[]{0x05E9, 0x05DC, '\n', 0x05D0, 0x05D1};
    const std::uint32_t hebrewLinesVisual[]{0x05DC, 0x05E9, '\n', 0x05D1, 0x05D0};
    const unsigned lineOrder[]{1, 0, 2, 4, 3};
    checkVisual(hebrewLines, hebrewLinesVisual, lineOrder, 5, 0x10);
    const std::uint32_t arabicLines[]{0x0628, 0x062A, '\n', 0x062C, 0x0645};
    const std::uint32_t arabicLinesVisual[]{0xFE96, 0xFE91, '\n', 0xFEE2, 0xFE9F};
    checkVisual(arabicLines, arabicLinesVisual, lineOrder, 5, 0x11);

    const std::uint32_t mixedCrlf[]{0x05E9, 0x05DC, '\r', '\n', 0x0641, 0x062D, 0x0635};
    const std::uint32_t mixedCrlfVisual[]{0x05DC, 0x05E9, '\r', '\n', 0xFEBA, 0xFEA4, 0xFED3};
    const unsigned mixedCrlfOrder[]{1, 0, 2, 3, 6, 5, 4};
    checkVisual(mixedCrlf, mixedCrlfVisual, mixedCrlfOrder, 7, 0x11);
    const std::uint32_t marked[]{0x05E9, 0x05B0, 0x05DC};
    const std::uint32_t markedVisual[]{0x05DC, 0x05E9, 0x05B0};
    const unsigned markedOrder[]{2, 0, 1};
    checkVisual(marked, markedVisual, markedOrder, 3, 0x10);
    const std::uint32_t marks[]{0x05E9, 0x05B0, 0x05C1, 0x05DC, 0x05B7};
    const std::uint32_t marksVisual[]{0x05DC, 0x05B7, 0x05E9, 0x05B0, 0x05C1};
    const unsigned marksOrder[]{3, 4, 0, 1, 2};
    checkVisual(marks, marksVisual, marksOrder, 5, 0x10);
    const unsigned reverseFourMarks[]{3, 2, 1, 0};
    const std::uint32_t presentationMark[]{0xFE8F, 0x0301, ' ', 0x062F};
    const std::uint32_t presentationMarkVisual[]{0x062F, ' ', 0x0301, 0xFE8F};
    checkVisual(presentationMark, presentationMarkVisual, reverseFourMarks, 4, 0x10);
    const std::uint32_t transformedMark[]{0x05E9, 0x064E, ' ', 0x062F};
    const std::uint32_t transformedMarkVisual[]{0x062F, ' ', 0xFE76, 0x05E9};
    checkVisual(transformedMark, transformedMarkVisual, reverseFourMarks, 4, 0x10);

    const std::uint32_t mixedMarks[]{0x05E9, 0x05B0, 0x05C1, 0x05DC, 0x05B7, ' ', 0x062F};
    const std::uint32_t mixedMarksVisual[]{0x062F, ' ', 0x05DC, 0x05B7, 0x05E9, 0x05B0, 0x05C1};
    const unsigned mixedMarksOrder[]{6, 5, 3, 4, 0, 1, 2};
    checkVisual(mixedMarks, mixedMarksVisual, mixedMarksOrder, 7, 0x10);

    const std::uint32_t shapedMark[]{0x05E9, 0x05B0, 0x05DC, ' ', 0x062F, 0x064E, 0x0630};
    const std::uint32_t shapedMarkVisual[]{0x0630, 0xFE76, 0x062F, ' ', 0x05DC, 0x05E9, 0x05B0};
    const unsigned shapedMarkOrder[]{6, 5, 4, 3, 2, 0, 1};
    checkVisual(shapedMark, shapedMarkVisual, shapedMarkOrder, 7, 0x10);
    const std::uint32_t rocketMark[]{0x1F680, 0x62F, ' ', 0x5E9, 0x5B0, 0x5DC};
    const std::uint32_t rocketMarkVisual[]{0x5DC, 0x5E9, 0x5B0, ' ', 0x62F, 0x1F680};
    const unsigned rocketMarkOrder[]{5, 3, 4, 2, 1, 0};
    checkVisual(rocketMark, rocketMarkVisual, rocketMarkOrder, 6, 0x11);
    const std::uint32_t latinMark[]{'A', 0x0301, 0x05E9, 0x05DC};
    const std::uint32_t latinMarkVisual[]{'A', 0x0301, 0x05DC, 0x05E9};
    const unsigned latinMarkOrder[]{0, 1, 3, 2};
    checkVisual(latinMark, latinMarkVisual, latinMarkOrder, 4, 0x10, false);
    const std::uint32_t lrmRun[]{'A', 0x200E, 0x05E9, 0x05B0, 0x05DC};
    const std::uint32_t lrmRunVisual[]{'A', 0x200E, 0x05DC, 0x05E9, 0x05B0};
    const unsigned lrmOrder[]{0, 1, 4, 2, 3};
    checkVisual(lrmRun, lrmRunVisual, lrmOrder, 5, 0x10, false);
    const std::uint32_t hebrewDigits[]{0x05E9, 0x05DC, ' ', '1', '2'};
    const std::uint32_t hebrewDigitsVisual[]{'1', '2', ' ', 0x05DC, 0x05E9};
    const unsigned hebrewDigitsOrder[]{3, 4, 2, 1, 0};
    checkVisual(hebrewDigits, hebrewDigitsVisual, hebrewDigitsOrder, 5, 0x10);
    const std::uint32_t mixed[]{'A', 0x05E9, 0x05DC};
    const std::uint32_t mixedVisual[]{'A', 0x05DC, 0x05E9};
    const unsigned mixedOrder[]{0, 2, 1};
    checkVisual(mixed, mixedVisual, mixedOrder, 3, 0x10, false);
    const std::uint32_t hebrewBrackets[]{0x05E9, '(', 0x05DC, ')'};
    const std::uint32_t hebrewBracketsVisual[]{'(', 0x05DC, ')', 0x05E9};
    const unsigned reverseFour[]{3, 2, 1, 0};
    checkVisual(hebrewBrackets, hebrewBracketsVisual, reverseFour, 4, 0x10);
    const std::uint32_t adlam[]{0x1E900, 0x1E901, 0x1F680};
    const std::uint32_t adlamVisual[]{0x1F680, 0x1E901, 0x1E900};
    const unsigned reverseThree[]{2, 1, 0};
    checkVisual(adlam, adlamVisual, reverseThree, 3, 0x10);
    const std::uint32_t boost[]{0x62A, 0x639, 0x632, 0x64A, 0x632};
    const std::uint32_t boostVisual[]{0xFEB0, 0xFEF3, 0xFEB0, 0xFECC, 0xFE97};
    const unsigned reverseFive[]{4, 3, 2, 1, 0};
    checkVisual(boost, boostVisual, reverseFive, 5, 0x12);
    const std::uint32_t scanVisual[]{'1', '2', ' ', 0xFEBA, 0xFEA4, 0xFED3};
    const unsigned scanOrder[]{4, 5, 3, 2, 1, 0};
    checkVisual(scan, scanVisual, scanOrder, 6, 0x11);
    const std::uint32_t icon[]{0x641, 0x62D, 0x635, 0x1F680};
    const std::uint32_t iconVisual[]{0x1F680, 0xFEBA, 0xFEA4, 0xFED3};
    const unsigned iconOrder[]{3, 2, 1, 0};
    checkVisual(icon, iconVisual, iconOrder, 4, 0x11);
    const std::uint32_t leadingIcon[]{0x1F680, 0x641, 0x62D, 0x635};
    const std::uint32_t leadingIconVisual[]{0xFEBA, 0xFEA4, 0xFED3, 0x1F680};
    checkVisual(leadingIcon, leadingIconVisual, iconOrder, 4, 0x10);
    const std::uint32_t bold[]{0x062F, ' ', 0x1D400, 0x1D401};
    const std::uint32_t boldVisual[]{0x1D400, 0x1D401, ' ', 0x062F};
    const unsigned boldOrder[]{2, 3, 1, 0};
    checkVisual(bold, boldVisual, boldOrder, 4, 0x10);
    const std::uint32_t boldBetween[]{0x062F, 0x1D400, 0x1D401, 0x0628, 0x062A};
    const std::uint32_t boldBetweenVisual[]{0xFE96, 0xFE91, 0x1D400, 0x1D401, 0x062F};
    const unsigned boldBetweenOrder[]{4, 3, 1, 2, 0};
    checkVisual(boldBetween, boldBetweenVisual, boldBetweenOrder, 5, 0x10);
    const std::uint32_t emoji[]{0x062F, ' ', 0x1F600, 0x1F603};
    const std::uint32_t emojiVisual[]{0x1F603, 0x1F600, ' ', 0x062F};
    checkVisual(emoji, emojiVisual, iconOrder, 4, 0x10);
    const std::uint32_t enter[]{0x62F, 0x62E, 0x648, 0x644};
    const std::uint32_t enterVisual[]{0x644, 0xFEEE, 0xFEA7, 0x62F};
    checkVisual(enter, enterVisual, iconOrder, 4, 0x11);
    const std::uint32_t finalLigature[]{0x62F, ' ', 0x644, 0x627};
    const std::uint32_t finalVisual[]{0, 0xFEFB, ' ', 0x62F};
    checkVisual(finalLigature, finalVisual, iconOrder, 4, 0x11);
    const std::uint32_t brackets[]{0x62F, '(', 0x62F, ')'};
    const std::uint32_t bracketVisual[]{'(', 0x62F, ')', 0x62F};
    checkVisual(brackets, bracketVisual, iconOrder, 4, 0x11);

    const std::vector<std::uint32_t> longRtl(3000, 0x62F);
    for (bool warm : {false, true}) {
        ParsedCodes input{longRtl.data(), longRtl.size(), 0, font};
        FontTextSource src{};
        FontString str = nullptr;
        Require(sceFontTextSourceInit(&src, parsed.text, 3, ParseCodes, &input) == SCE_FONT_OK);
        Require(sceFontCreateString(memory, &src, nullptr, &str) == SCE_FONT_OK);
        std::uint32_t n = 0;
        auto* text = sceFontStringRefersTextCharacters(str, &n);
        Require(text && n == longRtl.size());
        const auto select = [&](unsigned offset) {
            const auto* view = sceFontStringRefersRenderCharacters(str, text + offset, text + longRtl.size() - 1, &n);
            Require(view && n == longRtl.size() - offset);
            return view;
        };
        const auto* full = select(0);
        const auto* prior = warm ? select(1) : nullptr;
        const auto* target = select(2);
        Require(target[0].textOrder == longRtl.data() + 2999 && target[2997].textOrder == longRtl.data() + 2);
        const auto* again = select(1);
        if (warm) Require(again == prior);
        Require(select(2) == target && select(0) == full);
        if (warm) {
            FontWriting cursor{};
            Require(sceFontWritingInit(&cursor, str, prior) == SCE_FONT_OK);
            for (unsigned i = 2999; i > 0; --i) {
                Require(sceFontWritingRefersRenderStep(&cursor));
                Require(sceFontWritingRefersRenderStepCharacter(&cursor, nullptr) == text + i);
            }
            Require(!sceFontWritingRefersRenderStep(&cursor));
        }
        Require(sceFontDestroyString(&str) == SCE_FONT_OK);
    }

    FontTextCodes codes;
    std::memset(&codes, 0xa5, sizeof(codes));
    Require(sceFontCharactersRefersTextCodes(characters, nullptr, &codes) == &codes);
    Require(codes.text.order == parsed.text && codes.text.code == 'A' && codes.text.reserved == 0);
    Require(codes.systemUse[5] == characters && codes.systemUse[6] == characters && codes.systemUse[7] == nullptr);
    Require(sceFontTextCodesStepNext(&codes) == &codes && codes.text.code == 'V' && codes.text.order == parsed.text + 1);
    Require(sceFontTextCodesStepNext(&codes) == &codes && codes.text.code == 'A' && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepNext(&codes) == nullptr && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepBack(&codes) == &codes && codes.text.code == 'V' && codes.text.order == parsed.text + 1);
    Require(sceFontTextCodesStepBack(&codes) == &codes && codes.text.code == 'A' && codes.text.order == parsed.text);
    Require(sceFontTextCodesStepBack(&codes) == nullptr && codes.text.order == parsed.text);

    Require(sceFontCharactersRefersTextCodes(characters + 1, characters + 2, &codes) == &codes && codes.text.code == 'V');
    Require(sceFontTextCodesStepNext(&codes) == &codes && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepNext(&codes) == nullptr && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepBack(&codes) == &codes && codes.text.order == parsed.text + 1);
    Require(sceFontTextCodesStepBack(&codes) == nullptr && codes.text.order == parsed.text + 1);

    Require(sceFontCharactersRefersTextCodes(characters + 2, characters + 2, &codes) == &codes && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepNext(&codes) == nullptr && sceFontTextCodesStepBack(&codes) == nullptr);

    characters[1].synthetic = 1;
    Require(sceFontCharactersRefersTextCodes(characters, nullptr, &codes) == &codes);
    Require(sceFontTextCodesStepNext(&codes) == &codes && codes.text.order == parsed.text + 2);
    Require(sceFontTextCodesStepBack(&codes) == &codes && codes.text.order == parsed.text);
    Require(sceFontCharactersRefersTextCodes(characters + 1, nullptr, &codes) == nullptr && codes.text.order == parsed.text);
    characters[1].synthetic = 0;
    characters[1].clusterIndex = 1;
    Require(sceFontCharactersRefersTextCodes(characters + 1, nullptr, &codes) == nullptr && codes.text.order == parsed.text);
    Require(sceFontTextCodesStepNext(&codes) == &codes && codes.text.order == parsed.text + 1);
    characters[1].clusterIndex = 0;

    Require(sceFontCharactersRefersTextCodes(characters, nullptr, nullptr) == nullptr);
    errno = 71;
    Require(sceFontCharactersRefersTextCodes(characters, nullptr, reinterpret_cast<FontTextCodes*>(0x10)) == nullptr);
    Require(errno == 71);
    Require(sceFontCharactersRefersTextCodes(reinterpret_cast<const FontTextCharacter*>(0x10), nullptr, &codes) == nullptr);
    Require(errno == 71 && codes.text.order == parsed.text + 1);
    Require(sceFontTextCodesStepNext(nullptr) == nullptr && sceFontTextCodesStepBack(nullptr) == nullptr);
    bool threw = false;
    try {
        sceFontCharactersRefersTextCodes(nullptr, nullptr, &codes);

    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && codes.text.order == parsed.text + 1);
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
}

static bool KerningIs(const FontKerning& kerning, float offsetX) {
    return kerning.offsetX == offsetX && kerning.offsetY == 0.0f && kerning.positionX == 0.0f && kerning.positionY == 0.0f;
}

static void CheckRenderEffects(FontHandle font, FontRenderer renderer) {
    const auto approximately = [](float value, float expected) { return std::fabs(value - expected) < 1e-6f; };
    float slant = 1.0f;
    float weightX = 0.0f;
    float weightY = 0.0f;
    std::uint32_t mode = 7;
    Require(sceFontSetupRenderEffectSlant(font, 0.25f) == SCE_FONT_ERROR_NOT_BOUND_RENDERER);
    Require(sceFontSetupRenderEffectWeight(font, 1.02f, 0.98f, 0) == SCE_FONT_ERROR_NOT_BOUND_RENDERER);
    Require(sceFontGetRenderEffectSlant(font, &slant) == SCE_FONT_ERROR_NOT_BOUND_RENDERER && slant == 0.0f);
    float scaleW = 1.0f;
    float scaleH = 1.0f;
    Require(sceFontGetRenderScalePixel(font, &scaleW, &scaleH) == SCE_FONT_ERROR_NOT_BOUND_RENDERER && scaleW == 0.0f && scaleH == 0.0f);
    float fontSlant = 0.0f;
    Require(sceFontSetEffectSlant(font, 0.25f) == SCE_FONT_OK);
    Require(sceFontGetEffectSlant(font, &fontSlant) == SCE_FONT_OK && approximately(fontSlant, 0.25f));
    Require(sceFontGetEffectSlant(font, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetEffectSlant(nullptr, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    errno = 71;
    Require(sceFontGetEffectSlant(font, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetEffectSlant(font, 0.0f) == SCE_FONT_OK);
    Require(sceFontSetEffectWeight(font, 1.02f, 0.98f, 0) == SCE_FONT_OK);
    Require(sceFontGetEffectWeight(font, &weightX, &weightY, &mode) == SCE_FONT_OK && approximately(weightX, 1.02f) && approximately(weightY, 0.98f) && mode == 0);
    Require(sceFontGetEffectWeight(font, nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetEffectWeight(nullptr, reinterpret_cast<float*>(0x10), nullptr, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    errno = 71;
    Require(sceFontGetEffectWeight(font, reinterpret_cast<float*>(0x10), &weightY, &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetEffectWeight(font, &weightX, reinterpret_cast<float*>(0x10), &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetEffectWeight(font, &weightX, &weightY, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetEffectWeight(font, 1.0f, 1.0f, 0) == SCE_FONT_OK);
    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    float pixelW = 0.0f;
    float pixelH = 0.0f;
    Require(sceFontGetRenderScalePixel(font, &pixelW, &pixelH) == SCE_FONT_OK);
    Require(sceFontSetupRenderScalePixel(font, 24.0f, 32.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScalePixel(font, &scaleW, &scaleH) == SCE_FONT_OK && scaleW == 24.0f && scaleH == 32.0f);
    Require(sceFontGetRenderScalePixel(nullptr, reinterpret_cast<float*>(0x10), nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetRenderScalePixel(font, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetRenderScalePixel(font, reinterpret_cast<float*>(0x10), &scaleH) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetRenderScalePixel(font, &scaleW, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetupRenderScalePoint(font, 12.0f, 18.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScalePoint(font, &scaleW, &scaleH) == SCE_FONT_OK && scaleW == 12.0f && scaleH == 18.0f);
    Require(sceFontGetRenderScalePoint(nullptr, reinterpret_cast<float*>(0x10), nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetRenderScalePoint(font, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetRenderScalePoint(font, reinterpret_cast<float*>(0x10), &scaleH) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetRenderScalePoint(font, &scaleW, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetupRenderScalePixel(font, pixelW, pixelH) == SCE_FONT_OK);
    Require(sceFontSetupRenderEffectSlant(font, 0.25f) == SCE_FONT_OK);
    Require(sceFontGetRenderEffectSlant(font, &slant) == SCE_FONT_OK && slant == 0.25f);
    Require(sceFontSetupRenderEffectSlant(font, 2.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderEffectSlant(font, &slant) == SCE_FONT_OK && slant == 1.0f);
    Require(sceFontGetRenderEffectSlant(nullptr, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetRenderEffectSlant(font, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetRenderEffectSlant(font, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetupRenderEffectWeight(font, 1.02f, 0.98f, 1) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetupRenderEffectWeight(font, 1.02f, 0.98f, 0) == SCE_FONT_OK);
    Require(sceFontGetRenderEffectWeight(font, &weightX, &weightY, &mode) == SCE_FONT_OK && approximately(weightX, 1.02f) && approximately(weightY, 0.98f) && mode == 0);
    Require(sceFontGetRenderEffectWeight(nullptr, reinterpret_cast<float*>(0x10), nullptr, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetRenderEffectWeight(font, nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetRenderEffectWeight(font, reinterpret_cast<float*>(0x10), &weightY, &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetRenderEffectWeight(font, &weightX, reinterpret_cast<float*>(0x10), &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetRenderEffectWeight(font, &weightX, &weightY, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetupRenderEffectWeight(font, 1.5f, 0.5f, 0) == SCE_FONT_OK);
    Require(sceFontGetRenderEffectWeight(font, &weightX, &weightY, nullptr) == SCE_FONT_OK && approximately(weightX, 1.04f) && approximately(weightY, 0.96f));
    Require(sceFontSetupRenderEffectSlant(nullptr, 0.0f) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontSetupRenderEffectWeight(nullptr, 1.0f, 1.0f, 0) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontSetupRenderEffectSlant(font, 0.0f) == SCE_FONT_OK && sceFontSetupRenderEffectWeight(font, 1.0f, 1.0f, 0) == SCE_FONT_OK);
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
}

static void CheckGlyphScale(FontHandle font, const FontMemory* memory, float expectedW, float expectedH) {
    float width = 0.0f;
    float height = 0.0f;
    Require(sceFontGetScalePixel(font, &width, &height) == SCE_FONT_OK);
    Require(width == expectedW && height == expectedH);
    FontGlyph glyph = nullptr;
    Require(sceFontGenerateCharGlyph(font, 'A', nullptr, &glyph) == SCE_FONT_OK && glyph != nullptr);
    Require(sceFontGlyphGetScalePixel(glyph, &width, &height) == SCE_FONT_OK);
    errno = 71;
    Require(sceFontGlyphGetScalePixel(glyph, reinterpret_cast<float*>(0x10), &height) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGlyphGetScalePixel(glyph, &width, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    if (width != expectedW || height != expectedH) {
        std::fprintf(stderr, "Generated glyph scale %.3f x %.3f differs from font scale %.3f x %.3f\n", width, height, expectedW, expectedH);
    }
    Require(width == expectedW && height == expectedH);
    Require(glyph->em_size == static_cast<std::uint16_t>(std::lround(expectedH)));
    const FontGlyphMetrics* metrics = sceFontGlyphRefersMetrics(glyph);
    const FontGlyphMetricsHorizontal* horizontal = sceFontGlyphRefersMetricsHorizontal(glyph);
    const FontGlyphMetricsHorizontalX* horizontalX = sceFontGlyphRefersMetricsHorizontalX(glyph);
    const FontGlyphMetricsHorizontalAdvance* advance = sceFontGlyphRefersMetricsHorizontalAdvance(glyph);
    Require(metrics != nullptr && horizontal != nullptr && horizontalX != nullptr && advance != nullptr && metrics->Horizontal.advance > 0.0f);
    Require(horizontal->width == metrics->width && horizontal->height == metrics->height && horizontal->horizontal.bearing_x == metrics->Horizontal.bearingX &&
            horizontal->horizontal.bearing_y == metrics->Horizontal.bearingY && horizontal->horizontal.advance == metrics->Horizontal.advance);
    Require(horizontalX->width == metrics->width && horizontalX->horizontal.bearing_x == metrics->Horizontal.bearingX && horizontalX->horizontal.advance == metrics->Horizontal.advance);
    Require(advance->horizontal.advance == metrics->Horizontal.advance);
    const int glyphForm = sceFontGlyphGetGlyphForm(glyph);
    Require(glyphForm >= 0 && sceFontGlyphGetMetricsForm(glyph) >= 0);
    Require((sceFontGlyphRefersOutline(glyph) != nullptr) == (glyphForm == 1));
    Require(sceFontGlyphGetGlyphForm(nullptr) == SCE_FONT_ERROR_INVALID_GLYPH && sceFontGlyphGetMetricsForm(nullptr) == SCE_FONT_ERROR_INVALID_GLYPH);
    Require(sceFontGlyphRefersMetrics(nullptr) == nullptr && sceFontGlyphRefersMetricsHorizontal(nullptr) == nullptr && sceFontGlyphRefersOutline(nullptr) == nullptr);
    Require(sceFontDeleteGlyph(memory, &glyph) == SCE_FONT_OK && glyph == nullptr);
}

static void CheckPointAndDpiScale(FontHandle font, FontLibrary library, const FontMemory* memory, FontRenderer renderer) {
    FontKerning kerning{};
    FontLibrary owner = nullptr;
    Require(sceFontGetLibrary(font, &owner) == SCE_FONT_OK && owner == library);
    Require(sceFontGetLibrary(font, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    for (std::uint32_t openMode = 0; openMode <= 2; ++openMode) Require(sceFontSetFontsOpenMode(library, openMode) == SCE_FONT_OK);
    Require(sceFontSetScalePoint(font, 20.0f, 30.0f) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 40.0f, 60.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -8.0f));
    Require(sceFontGetKerning(font, 'A', 'V', nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetKerning(font, 'A', 'V', reinterpret_cast<FontKerning*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontSetResolutionDpi(font, 216, 288) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 60.0f, 120.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -12.0f));
    Require(sceFontSetScalePoint(font, 50.0f, 40.0f) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 150.0f, 160.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -30.0f));
    Require(sceFontSetResolutionDpi(font, 0, 0) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 50.0f, 40.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -10.0f));
    Require(sceFontSetScalePixel(font, 100.0f, 75.0f) == SCE_FONT_OK);
    Require(sceFontSetResolutionDpi(font, 144, 216) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 100.0f, 75.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -20.0f));
    Require(sceFontSetScalePoint(font, 20.0f, 30.0f) == SCE_FONT_OK);
    CheckGlyphScale(font, memory, 40.0f, 90.0f);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -8.0f));
    FontHandle instance = nullptr;
    Require(sceFontOpenFontInstance(font, nullptr, &instance) == SCE_FONT_OK && instance != nullptr);
    CheckGlyphScale(instance, memory, 40.0f, 90.0f);
    Require(sceFontGetKerning(instance, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -8.0f));
    Require(sceFontSetScalePoint(instance, 30.0f, 40.0f) == SCE_FONT_OK);
    CheckGlyphScale(instance, memory, 60.0f, 120.0f);
    CheckGlyphScale(font, memory, 40.0f, 90.0f);
    Require(sceFontCloseFont(instance) == SCE_FONT_OK);
    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    Require(sceFontSetupRenderScalePixel(font, 100.0f, 100.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -20.0f));
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -8.0f));
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
    const std::vector<unsigned char> data = KerningFont();
    FontHandle fresh = nullptr;
    Require(sceFontOpenFontMemory(library, data.data(), static_cast<std::uint32_t>(data.size()), nullptr, &fresh) == SCE_FONT_OK);
    float width = 0.0f;
    float height = 0.0f;
    Require(sceFontGetScalePixel(fresh, &width, &height) == SCE_FONT_OK);
    Require(sceFontGetScalePixel(fresh, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    float testW = 0.0f;
    float testH = 0.0f;
    errno = 71;
    Require(sceFontGetScalePixel(fresh, reinterpret_cast<float*>(0x10), &testH) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetScalePixel(fresh, &testW, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    testW = 1.0f;
    testH = 1.0f;
    Require(sceFontGetScalePixel(nullptr, &testW, &testH) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && testW == 0.0f && testH == 0.0f);
    Require(sceFontGetScalePoint(fresh, &width, &height) == SCE_FONT_OK);
    Require(sceFontGetScalePoint(fresh, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    float testPointW = 0.0f;
    float testPointH = 0.0f;
    errno = 71;
    Require(sceFontGetScalePoint(fresh, reinterpret_cast<float*>(0x10), &testPointH) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetScalePoint(fresh, &testPointW, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    testPointW = 1.0f;
    testPointH = 1.0f;
    Require(sceFontGetScalePoint(nullptr, reinterpret_cast<float*>(0x10), nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetScalePoint(nullptr, &testPointW, &testPointH) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && testPointW == 0.0f && testPointH == 0.0f);
    CheckGlyphScale(fresh, memory, width, height);
    Require(sceFontCloseFont(fresh) == SCE_FONT_OK);
    Require(sceFontSetResolutionDpi(font, 144, 144) == SCE_FONT_OK);
    Require(sceFontSetScalePixel(font, 100.0f, 100.0f) == SCE_FONT_OK);
}

static void CheckOutlineBuffer() {
    const FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, &allocations, nullptr, nullptr) == SCE_FONT_OK);
    FontRenderer renderer = nullptr;
    Require(sceFontCreateRenderer(&memory, sceFontSelectRendererFt(0), &renderer) == SCE_FONT_OK && renderer != nullptr);
    Font::RendererNative foreign{};
    std::uint32_t size = 7;
    Require(sceFontRendererGetOutlineBufferSize(renderer, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontRendererGetOutlineBufferSize(nullptr, &size) == SCE_FONT_ERROR_INVALID_RENDERER && size == 0);
    size = 7;
    Require(sceFontRendererGetOutlineBufferSize(&foreign, &size) == SCE_FONT_ERROR_INVALID_RENDERER && size == 0);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x4000);
    Require(sceFontRendererResetOutlineBuffer(nullptr) == SCE_FONT_ERROR_INVALID_RENDERER);
    Require(sceFontRendererResetOutlineBuffer(&foreign) == SCE_FONT_ERROR_INVALID_RENDERER);
    Require(sceFontRendererResetOutlineBuffer(renderer) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x4000);
    Require(sceFontRendererSetOutlineBufferPolicy(nullptr, 0, 0x8000, 0) == SCE_FONT_ERROR_INVALID_RENDERER);
    Require(sceFontRendererSetOutlineBufferPolicy(&foreign, 0, 0x8000, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontRendererSetOutlineBufferPolicy(renderer, 0, 0x8000, 0x4000) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x4000);
    Require(sceFontRendererSetOutlineBufferPolicy(renderer, 0, 0x8000, 0) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x8000);
    Require(sceFontRendererSetOutlineBufferPolicy(renderer, 0, 0x1000, 0) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x8000);
    Require(sceFontRendererSetOutlineBufferPolicy(renderer, 0, 0, 0x2000) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x2000);
    Require(sceFontRendererSetOutlineBufferPolicy(renderer, 0, 0x1000, 0x1000) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x1000);
    Require(sceFontRendererResetOutlineBuffer(renderer) == SCE_FONT_OK);
    Require(sceFontRendererGetOutlineBufferSize(renderer, &size) == SCE_FONT_OK && size == 0x1000);
    Require(sceFontDestroyRenderer(&renderer) == SCE_FONT_OK && renderer == nullptr);
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
}

int main(int argc, char** argv) {
    const bool archive = argc == 2 && std::strcmp(argv[1], "--archive") == 0;
    if (archive) {
        const auto font = KerningFont();
        AppArchiveFixture::WriteArchive("app0.zar", {
            {"fonts/packed.ttf", {font.begin(), font.end()}},
            {"fonts/loose.ttf", {'x'}},
            {"fonts/empty.ttf", {}},
        });
        std::filesystem::create_directories("app0/fonts");
        std::ofstream file("app0/fonts/loose.ttf", std::ios::binary);
        file.write(reinterpret_cast<const char*>(font.data()), static_cast<std::streamsize>(font.size()));
        Require(static_cast<bool>(file));
    }
    constexpr std::uint32_t SystemFontSet = 0x18070043u;
    const std::filesystem::path fontRoot = std::filesystem::temp_directory_path() / ("anyps5_guest_font-" + std::to_string(std::random_device{}()));
    std::filesystem::remove_all(fontRoot);
    std::filesystem::create_directories(fontRoot);
    SetFontDirectory(fontRoot);
    const FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
    Require(sceFontSelectLibraryFt(0) != nullptr && sceFontSelectLibraryFt(1) == nullptr);
    Require(sceFontSelectRendererFt(0) != nullptr && sceFontSelectRendererFt(1) == nullptr);

    FontLibrary library = nullptr;
    Require(sceFontCreateLibrary(&memory, nullptr, &library) == SCE_FONT_ERROR_INVALID_PARAMETER && library == nullptr);
    Require(sceFontCreateLibrary(&memory, sceFontSelectLibraryFt(0), &library) == SCE_FONT_OK && library != nullptr);
    Require(sceFontFtSupportBdf(library) == 0 && sceFontFtSupportCid(library) == 0 && sceFontFtSupportOpenType(library) == 0 && sceFontFtSupportSystemFonts(library) == 0 && sceFontFtSupportOpenTypeOtf(library) == 0 && sceFontFtSupportOpenTypeTtf(library) == 0 && sceFontFtSupportPcf(library) == 0 && sceFontFtSupportPfr(library) == 0 && sceFontFtSupportTrueType(library) == 0 && sceFontFtSupportTrueTypeGx(library) == 0 && sceFontFtSupportType1(library) == 0 && sceFontFtSupportType42(library) == 0 && sceFontFtSupportWinFonts(library) == 0);
    const auto* nativeLibrary = static_cast<const Font::FontLibNative*>(library);
    const auto savedLock = nativeLibrary->lock_word;
    for (auto support : {sceFontFtSupportBdf, sceFontFtSupportCid, sceFontFtSupportOpenType, sceFontFtSupportSystemFonts, sceFontFtSupportOpenTypeOtf, sceFontFtSupportOpenTypeTtf, sceFontFtSupportPcf, sceFontFtSupportPfr, sceFontFtSupportTrueType, sceFontFtSupportTrueTypeGx, sceFontFtSupportType1, sceFontFtSupportType42, sceFontFtSupportWinFonts}) {
        Font::FontLibNative invalidLibrary{};
        Require(support(nullptr) == SCE_FONT_ERROR_INVALID_LIBRARY);
        Require(support(&invalidLibrary) == SCE_FONT_ERROR_INVALID_LIBRARY);
        Require(support(library) == SCE_FONT_OK);
        Require(nativeLibrary->lock_word == savedLock);
    }

    Font::FontLibNative foreignLibrary{};
    foreignLibrary.magic = Font::LIBRARY_MAGIC;
    foreignLibrary.lock_word = 5;
    bool foreignDriverRejected = false;
    try {
        static_cast<void>(sceFontFtSupportTrueType(&foreignLibrary));
    } catch (const std::runtime_error&) {
        foreignDriverRejected = true;
    }
    Require(foreignDriverRejected && foreignLibrary.lock_word == 5);

    Font::FontLibNative invalidFormatLibrary{};
    Require(sceFontFtSupportFontFormats(nullptr, 0x52) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontFtSupportFontFormats(nullptr, 0) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontFtSupportFontFormats(&invalidFormatLibrary, 0x52) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontFtSupportFontFormats(library, 0) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x52) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x01) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x08) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x10) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x14) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x20) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x30) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x42) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x50) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x80) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0xFF) == SCE_FONT_OK);
    Require(sceFontFtSupportFontFormats(library, 0x100) == SCE_FONT_ERROR_NO_SUPPORT_FORMAT);
    Require(sceFontFtSupportFontFormats(library, 0xffffffffu) == SCE_FONT_ERROR_NO_SUPPORT_FORMAT);
    Require(nativeLibrary->lock_word == savedLock);

    bool foreignFormatsRejected = false;
    try {
        static_cast<void>(sceFontFtSupportFontFormats(&foreignLibrary, 0x52));
    } catch (const std::runtime_error&) {
        foreignFormatsRejected = true;
    }
    Require(foreignFormatsRejected && foreignLibrary.lock_word == 5);

    std::uint32_t subPixelCount = 1;
    Require(sceFontGetPixelResolution(library, &subPixelCount) == SCE_FONT_OK && subPixelCount == 64);
    Require(sceFontGetPixelResolution(library, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetPixelResolution(nullptr, nullptr) == SCE_FONT_ERROR_INVALID_LIBRARY);
    subPixelCount = 1;
    Require(sceFontGetPixelResolution(nullptr, &subPixelCount) == SCE_FONT_ERROR_INVALID_LIBRARY && subPixelCount == 0);
    FontHandleOpaque notALibrary{};
    subPixelCount = 1;
    Require(sceFontGetPixelResolution(&notALibrary, &subPixelCount) == SCE_FONT_ERROR_INVALID_LIBRARY && subPixelCount == 0);
    Font::SysDriver coarseDriver = *static_cast<const Font::SysDriver*>(sceFontSelectLibraryFt(0));
    coarseDriver.pixel_resolution = CoarsePixelResolution;
    FontLibrary coarseLibrary = nullptr;
    Require(sceFontCreateLibrary(&memory, &coarseDriver, &coarseLibrary) == SCE_FONT_OK && coarseLibrary != nullptr);
    Require(sceFontGetPixelResolution(coarseLibrary, &subPixelCount) == SCE_FONT_OK && subPixelCount == 16);
    Require(sceFontGetPixelResolution(library, &subPixelCount) == SCE_FONT_OK && subPixelCount == 64);
    Require(static_cast<Font::FontLibNative*>(coarseLibrary)->lock_word == 0);
    coarseDriver.pixel_resolution = nullptr;
    Require(sceFontGetPixelResolution(coarseLibrary, &subPixelCount) == SCE_FONT_ERROR_INVALID_LIBRARY && subPixelCount == 0);
    Require(sceFontGetPixelResolution(coarseLibrary, nullptr) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(static_cast<Font::FontLibNative*>(coarseLibrary)->lock_word == 0);
    Require(sceFontDestroyLibrary(&coarseLibrary) == SCE_FONT_OK && coarseLibrary == nullptr);

    void* cacheBuffer = &notALibrary;
    std::uint32_t cacheSize = 0;
    cacheSize = 123;
    Require(sceFontDettachDeviceCacheBuffer(nullptr, &cacheBuffer, &cacheSize) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(cacheBuffer == nullptr && cacheSize == 0);
    errno = 71;
    Require(sceFontDettachDeviceCacheBuffer(nullptr, reinterpret_cast<void**>(0x10), &cacheSize) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(errno == 71);
    Require(sceFontDettachDeviceCacheBuffer(nullptr, &cacheBuffer, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(errno == 71);
    Require(sceFontDettachDeviceCacheBuffer(&notALibrary, &cacheBuffer, &cacheSize) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontClearDeviceCache(library) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);
    errno = 71;
    Require(sceFontDettachDeviceCacheBuffer(library, reinterpret_cast<void**>(0x10), &cacheSize) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);

    std::vector<unsigned char> callerCache(0x2000);
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), 0x1000) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontAttachDeviceCacheBuffer(library, reinterpret_cast<void*>(0x10), 0x2000) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontClearDeviceCache(library) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_OK);
    const std::uint32_t attachedCacheHeader[6] = {0x2000, 1, 0, 1, 0x1000, 0xFF8};
    Require(std::memcmp(callerCache.data(), attachedCacheHeader, sizeof(attachedCacheHeader)) == 0);
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_ERROR_ALREADY_ATTACHED);
    Require(sceFontClearDeviceCache(library) == SCE_FONT_OK);
    errno = 71;
    cacheSize = 999;
    Require(sceFontDettachDeviceCacheBuffer(library, reinterpret_cast<void**>(0x10), &cacheSize) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71 && cacheSize == 999);
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_ERROR_ALREADY_ATTACHED);
    cacheBuffer = reinterpret_cast<void*>(0x1234);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71 && cacheBuffer == reinterpret_cast<void*>(0x1234));
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_ERROR_ALREADY_ATTACHED);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_OK && cacheBuffer == callerCache.data() && cacheSize == callerCache.size());
    for (std::size_t offset = 4; offset < 24; ++offset) Require(callerCache[offset] == 0);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);

    {
#ifdef _WIN32
        const std::size_t pageSize = 4096;
        void* mapping = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(mapping != nullptr);
#else
        const long configuredPageSize = sysconf(_SC_PAGESIZE);
        const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
        void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
#endif
        auto* base = static_cast<char*>(mapping);
        auto* mappedBuffer = reinterpret_cast<void**>(base);
        auto* mappedSize = reinterpret_cast<std::uint32_t*>(base + 64);
        *mappedBuffer = reinterpret_cast<void*>(0x1234);
        *mappedSize = 777;
        g_detachBufferAddr = reinterpret_cast<std::uintptr_t>(mappedBuffer);
        g_detachSizeAddr = reinterpret_cast<std::uintptr_t>(mappedSize);
        g_detachBufferHits = 0;
        g_detachSizeHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&DetachHostWriteHook);
        errno = 71;
        Require(sceFontDettachDeviceCacheBuffer(library, mappedBuffer, reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(0x10))) == SCE_FONT_ERROR_INVALID_PARAMETER);
        Require(errno == 71);
        Require(g_detachBufferHits == 1);
        g_detachBufferHits = 0;
        g_detachSizeHits = 0;
        errno = 71;
        Require(sceFontDettachDeviceCacheBuffer(library, mappedBuffer, mappedSize) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);
        Require(errno == 71);
        Require(g_detachBufferHits == 2 && g_detachSizeHits == 2);
        Require(*mappedBuffer == nullptr && *mappedSize == 0);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapping, pageSize);
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize)) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_OK);
                *mappedBuffer = nullptr;
                *mappedSize = 0;
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                Require(sceFontDettachDeviceCacheBuffer(library, mappedBuffer, mappedSize) == SCE_FONT_OK);
                Require(*mappedBuffer == callerCache.data() && *mappedSize == callerCache.size());
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapping, pageSize);
        }
        munmap(mapping, pageSize);
#else
        VirtualFree(mapping, 0, MEM_RELEASE);
#endif
    }

    Require(sceFontAttachDeviceCacheBuffer(library, nullptr, 0x2000) == SCE_FONT_OK);
    cacheBuffer = nullptr;
    cacheSize = 0;
    const int allocationsBeforeDetach = allocations;
    errno = 71;
    cacheSize = 888;
    Require(sceFontDettachDeviceCacheBuffer(library, reinterpret_cast<void**>(0x10), &cacheSize) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71 && cacheSize == 888);
    Require(allocations == allocationsBeforeDetach);
    Require(sceFontAttachDeviceCacheBuffer(library, nullptr, 0x2000) == SCE_FONT_ERROR_ALREADY_ATTACHED);
    cacheBuffer = reinterpret_cast<void*>(0x5678);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71 && cacheBuffer == reinterpret_cast<void*>(0x5678));
    Require(allocations == allocationsBeforeDetach);
    Require(sceFontAttachDeviceCacheBuffer(library, nullptr, 0x2000) == SCE_FONT_ERROR_ALREADY_ATTACHED);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_OK && cacheBuffer == nullptr && cacheSize == 0);
    Require(allocations == allocationsBeforeDetach - 1);
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);

    Require(sceFontAttachDeviceCacheBuffer(library, nullptr, 0x2000) == SCE_FONT_OK);
    Require(sceFontDettachDeviceCacheBuffer(library, nullptr, nullptr) == SCE_FONT_OK);
    Require(sceFontDettachDeviceCacheBuffer(library, nullptr, nullptr) == SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER);

    Require(sceFontAttachDeviceCacheBuffer(library, nullptr, 0x2000) == SCE_FONT_OK);
    Require(sceFontDettachDeviceCacheBuffer(library, nullptr, nullptr) == SCE_FONT_OK);
    const int allocationsBeforeCallerDetach = allocations;
    Require(sceFontAttachDeviceCacheBuffer(library, callerCache.data(), static_cast<std::uint32_t>(callerCache.size())) == SCE_FONT_OK);
    cacheBuffer = nullptr;
    cacheSize = 0;
    Require(sceFontDettachDeviceCacheBuffer(library, &cacheBuffer, &cacheSize) == SCE_FONT_OK && cacheBuffer == callerCache.data() && cacheSize == callerCache.size());
    Require(allocations == allocationsBeforeCallerDetach);

    FontHandle font = reinterpret_cast<FontHandle>(&memory);
    Require(sceFontOpenFontSet(library, SystemFontSet, 1, nullptr, &font) == SCE_FONT_ERROR_NO_SUPPORT_FUNCTION && font == nullptr);
    Require(sceFontSupportSystemFonts(library) == SCE_FONT_OK);
    Require(sceFontOpenFontSet(library, SystemFontSet, 1, nullptr, &font) == SCE_FONT_ERROR_FONT_OPEN_FAILED && font == nullptr);
    Require(sceFontOpenFontSet(library, 0x12345678u, 1, nullptr, &font) == SCE_FONT_ERROR_NO_SUPPORT_FONTSET);
    Require(sceFontOpenFontSet(library, SystemFontSet, 7, nullptr, &font) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontOpenFontSet(nullptr, SystemFontSet, 1, nullptr, &font) == SCE_FONT_ERROR_INVALID_LIBRARY);
    const unsigned char notAFont[64] = {1, 2, 3, 4};
    Require(sceFontOpenFontMemory(library, notAFont, sizeof(notAFont), nullptr, &font) == SCE_FONT_ERROR_NO_SUPPORT_FUNCTION && font == nullptr);
    Require(sceFontSupportExternalFonts(library, 0x04000000u, 0x52) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSupportExternalFonts(library, 0xffffffffu, 0x52) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSupportExternalFonts(library, 4, 0x52) == SCE_FONT_OK);
    Require(sceFontSupportExternalFonts(library, 4, 0x52) == SCE_FONT_ERROR_ALREADY_SPECIFIED);
    font = reinterpret_cast<FontHandle>(&memory);
    Require(sceFontOpenFontFile(library, "anyps5-missing-font-parent/../font.ttf", 1, nullptr, &font) == SCE_FONT_ERROR_FS_OPEN_FAILED && font == nullptr);
    Require(sceFontOpenFontMemory(library, nullptr, 0, nullptr, &font) == SCE_FONT_ERROR_INVALID_PARAMETER && font == nullptr);
    Require(sceFontOpenFontMemory(library, notAFont, sizeof(notAFont), nullptr, &font) == SCE_FONT_ERROR_NO_SUPPORT_FORMAT && font == nullptr);

    const std::vector<unsigned char> fontData = EmptyGlyphFont();
    const auto fileFont = fontRoot / std::filesystem::path(u8"external-a\u00e7\u00e3o-\u65e5\u672c") / "font.ttf";
    std::filesystem::create_directories(fileFont.parent_path());
    {
        std::ofstream file(fileFont, std::ios::binary);
        file.write(reinterpret_cast<const char*>(fontData.data()), static_cast<std::streamsize>(fontData.size()));
        Require(static_cast<bool>(file));
    }
    const std::u8string fontRootText = fontRoot.u8string();
    AddPathAlias_nid_no_patch("/font-test", reinterpret_cast<const char*>(fontRootText.c_str()));
    const std::u8string fileFontText = u8"/font-test/external-a\u00e7\u00e3o-\u65e5\u672c/font.ttf";
    FontHandle fileHandle = nullptr;
    Require(sceFontOpenFontFile(library, reinterpret_cast<const char*>(fileFontText.c_str()), 1, nullptr, &fileHandle) == SCE_FONT_OK && fileHandle != nullptr);
    Require(sceFontCloseFont(fileHandle) == SCE_FONT_OK);
    if (archive) {
        FontHandleOpaque supplied{};
        for (const auto mode : {1u, 2u, 3u}) {
            fileHandle = mode == 2 ? &supplied : nullptr;
            Require(sceFontOpenFontFile(library, "/app0/fonts/packed.ttf", mode, nullptr, &fileHandle) == SCE_FONT_OK && fileHandle);
            if (mode == 2) Require(fileHandle == &supplied);
            std::uint32_t count = 0;
            std::uint32_t code = 0;
            Require(sceFontGetFontGlyphsCount(fileHandle, &count) == SCE_FONT_OK && count == 3);
            Require(sceFontGetCharGlyphCode(fileHandle, 'A', &code) == SCE_FONT_OK && code == 0x80000001u);
            Require(sceFontCloseFont(fileHandle) == SCE_FONT_OK);
        }
        fileHandle = nullptr;
        Require(sceFontOpenFontFile(library, "/app0/fonts/loose.ttf", 1, nullptr, &fileHandle) == SCE_FONT_OK && fileHandle);
        Require(sceFontCloseFont(fileHandle) == SCE_FONT_OK);
        fileHandle = &supplied;
        Require(sceFontOpenFontFile(library, "/app0/fonts/empty.ttf", 1, nullptr, &fileHandle) == SCE_FONT_ERROR_FS_OPEN_FAILED && !fileHandle);
    }
    RemovePathAlias_nid_no_patch("/font-test");
    Require(sceFontOpenFontMemory(library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &font) == SCE_FONT_OK && font != nullptr);
    Require(sceFontGetLibrary(font, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    FontLibrary fontLibrary = nullptr;
    Require(sceFontGetLibrary(font, &fontLibrary) == SCE_FONT_OK && fontLibrary == library);
    FontLibrary staleOwner = reinterpret_cast<FontLibrary>(&staleOwner);
    Require(sceFontGetLibrary(nullptr, &staleOwner) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && staleOwner == nullptr);
    alignas(16) unsigned char zeroedHandle[0x400]{};
    staleOwner = reinterpret_cast<FontLibrary>(&staleOwner);
    Require(sceFontGetLibrary(reinterpret_cast<FontHandle>(zeroedHandle), &staleOwner) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && staleOwner == nullptr);
    Font::FontLibNative invalidLibrary{};
    Require(sceFontSetFontsOpenMode(nullptr, 0) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontSetFontsOpenMode(&invalidLibrary, 0) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(sceFontSetFontsOpenMode(library, 3) == SCE_FONT_ERROR_INVALID_PARAMETER);
    for (const auto mode : {0, 1, 2}) Require(sceFontSetFontsOpenMode(library, mode) == SCE_FONT_OK);
    int setting = -1;
    Require(sceFontGetScriptLanguage(font, 3, &setting) == SCE_FONT_ERROR_INVALID_PARAMETER && setting == 0);
    Require(sceFontSetScriptLanguage(font, 3, 7) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetScriptLanguage(font, 0x100, 0x106) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetScriptLanguage(font, 0x600, 0x603) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetScriptLanguage(font, 0x3000, 0x3015) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetScriptLanguage(font, 0x100, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetScriptLanguage(nullptr, 3, 7) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetScriptLanguage(nullptr, 3, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    for (const auto script : {0x100, 0x600, 0x3000}) {
        bool setThrew = false;
        bool getThrew = false;
        try {
            sceFontSetScriptLanguage(font, script, script);

        } catch (const std::logic_error&) {
            setThrew = true;
        }
        try {
            sceFontGetScriptLanguage(font, script, &setting);

        } catch (const std::logic_error&) {
            getThrew = true;
        }
        Require(setThrew && getThrew && setting == 0);
    }
    Require(sceFontSetTypographicDesign(font, 1, 2) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetTypographicDesign(font, 17, 1) == SCE_FONT_ERROR_INVALID_PARAMETER);
    for (const auto selector : {-1, 0, 2, 5, 16, 18, 65536, 65540}) {
        Require(sceFontSetTypographicDesign(font, selector, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);
        setting = 123;
        Require(sceFontGetTypographicDesign(font, selector, &setting) == SCE_FONT_ERROR_INVALID_PARAMETER && setting == 0);
    }
    Require(sceFontGetTypographicDesign(nullptr, 1, &setting) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && setting == 0);
    Require(sceFontGetTypographicDesign(nullptr, 1, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    errno = 71;
    Require(sceFontGetScriptLanguage(font, 0x100, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetScriptLanguage(nullptr, 0x100, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetTypographicDesign(font, 1, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetTypographicDesign(font, 2, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetTypographicDesign(nullptr, 1, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(errno == 71);
    Require(sceFontSetTypographicDesign(nullptr, 1, 2) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontSetTypographicDesign(font, 65537, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);
    for (const auto selector : {1, 17, 65537, 65538, 65539}) {
        Require(sceFontGetTypographicDesign(font, selector, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
        bool getThrew = false;
        try {
            sceFontGetTypographicDesign(font, selector, &setting);

        } catch (const std::logic_error&) {
            getThrew = true;
        }
        Require(getThrew && setting == 0);
        if (selector == 65537) continue;
        for (const auto feature : {0, selector == 1 ? 1 : 32}) {
            bool setThrew = false;
            try {
                sceFontSetTypographicDesign(font, selector, feature);

            } catch (const std::logic_error&) {
                setThrew = true;
            }
            Require(setThrew);
        }
    }
    std::array<std::byte, 116> typographyRecord{};
    auto* nativeFont = reinterpret_cast<Font::FontHandleNative*>(font);
    nativeFont->open_info.fontset_record = typographyRecord.data();
    for (const auto selector : {65537, 65538, 65539}) {
        Require(sceFontSetTypographicDesign(font, selector, 0) == SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY);
        setting = 123;
        Require(sceFontGetTypographicDesign(font, selector, &setting) == SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY && setting == 0);
        Require(sceFontGetTypographicDesign(font, selector, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    }
    const std::uint32_t typographyCount = 1;
    const std::int32_t typographyFontId = 10;
    std::memcpy(typographyRecord.data() + 32, &typographyCount, sizeof(typographyCount));
    std::memcpy(typographyRecord.data() + 36, &typographyFontId, sizeof(typographyFontId));
    Require(sceFontSetTypographicDesign(font, 65537, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontGetTypographicDesign(font, 65538, &setting) == SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY);
    bool typographyQueryThrew = false;
    try {
        sceFontGetTypographicDesign(font, 65537, &setting);

    } catch (const std::logic_error&) {
        typographyQueryThrew = true;
    }
    Require(typographyQueryThrew && setting == 0);
    nativeFont->open_info.fontset_record = nullptr;
    int attribute = -1;
    Require(sceFontGetAttribute(font, 0x11, &attribute) == SCE_FONT_OK && attribute == 0);
    Require(sceFontDefineAttribute(font, 0x11, &attribute) == SCE_FONT_OK && attribute == 0);
    attribute = -1;
    Require(sceFontGetAttribute(font, 0x99, &attribute) == SCE_FONT_OK && attribute == 0x11);
    Require(sceFontDefineAttribute(font, 0, &attribute) == SCE_FONT_OK && attribute == 0x11);
    Require(sceFontDefineAttribute(font, 5, nullptr) == SCE_FONT_OK);
    CheckAttributeGuestMemory(font);
    attribute = -1;
    Require(sceFontGetAttribute(font, 0, &attribute) == SCE_FONT_OK && attribute == 5);
    Require(sceFontGetAttribute(font, 0x11, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetAttribute(font, 0x11, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    attribute = -1;
    Require(sceFontDefineAttribute(nullptr, 0x11, &attribute) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && attribute == -1);
    Require(sceFontGetAttribute(nullptr, 0x11, &attribute) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && attribute == -1);
    FontHandle otherFont = nullptr;
    Require(sceFontOpenFontMemory(library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &otherFont) == SCE_FONT_OK && otherFont != nullptr);
    attribute = -1;
    Require(sceFontGetAttribute(otherFont, 0, &attribute) == SCE_FONT_OK && attribute == 0);
    Require(sceFontDefineAttribute(otherFont, 7, &attribute) == SCE_FONT_OK && attribute == 0);
    attribute = -1;
    Require(sceFontGetAttribute(otherFont, 0, &attribute) == SCE_FONT_OK && attribute == 7);
    Require(sceFontGetAttribute(font, 0, &attribute) == SCE_FONT_OK && attribute == 5);
    Require(sceFontCloseFont(otherFont) == SCE_FONT_OK);
    auto* resolutionLibrary = static_cast<Font::FontLibNative*>(library);
    const Font::SysDriver* originalDriver = resolutionLibrary->sys_driver;
    Font::SysDriver wideResolutionDriver = *originalDriver;
    wideResolutionDriver.scale = WideFontResolution;
    resolutionLibrary->sys_driver = &wideResolutionDriver;
    std::uint32_t wideResolution = 0;
    float wideScale = 0;
    Require(sceFontGetFontResolution(font, &wideResolution, &wideScale) == SCE_FONT_OK);
    Require(wideResolution == 0x12345678 && wideScale == 12.5f);
    resolutionLibrary->sys_driver = originalDriver;
    std::uint32_t hDpi = 1;
    std::uint32_t vDpi = 1;
    Require(sceFontGetResolutionDpi(font, &hDpi, &vDpi) == SCE_FONT_OK && hDpi == 72 && vDpi == 72);
    Require(sceFontSetResolutionDpi(font, 96, 144) == SCE_FONT_OK);
    Require(sceFontGetResolutionDpi(font, &hDpi, &vDpi) == SCE_FONT_OK && hDpi == 96 && vDpi == 144);
    hDpi = 1;
    vDpi = 1;
    Require(sceFontGetResolutionDpi(font, &hDpi, nullptr) == SCE_FONT_OK && hDpi == 96);
    Require(sceFontGetResolutionDpi(font, nullptr, &vDpi) == SCE_FONT_OK && vDpi == 144);
    Require(sceFontGetResolutionDpi(font, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSetResolutionDpi(font, 0, 300) == SCE_FONT_OK);
    Require(sceFontGetResolutionDpi(font, &hDpi, &vDpi) == SCE_FONT_OK && hDpi == 72 && vDpi == 300);
    errno = 71;
    Require(sceFontGetResolutionDpi(font, reinterpret_cast<std::uint32_t*>(0x10), &vDpi) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetResolutionDpi(font, &hDpi, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontGetResolutionDpi(nullptr, &hDpi, &vDpi) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && hDpi == 0 && vDpi == 0);
    FontHandleOpaque unopened{};
    hDpi = 1;
    vDpi = 1;
    Require(sceFontGetResolutionDpi(&unopened, &hDpi, &vDpi) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && hDpi == 0 && vDpi == 0);
    std::uint32_t glyphsCount = 0;
    Require(sceFontGetFontGlyphsCount(font, &glyphsCount) == SCE_FONT_OK && glyphsCount == 1);
    Require(sceFontGetFontGlyphsCount(font, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    glyphsCount = 1;
    Require(sceFontGetFontGlyphsCount(nullptr, &glyphsCount) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && glyphsCount == 0);
    glyphsCount = 1;
    Require(sceFontGetFontGlyphsCount(&unopened, &glyphsCount) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && glyphsCount == 0);
    std::uint32_t glyphCode = 1;
    Require(sceFontGetCharGlyphCode(font, 'A', &glyphCode) == SCE_FONT_ERROR_NO_SUPPORT_GLYPH && glyphCode == 0);
    Require(sceFontGetCharGlyphCode(font, 'A', nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetCharGlyphCode(font, 'A', reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    glyphCode = 1;
    Require(sceFontGetCharGlyphCode(nullptr, 'A', &glyphCode) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && glyphCode == 0);
    glyphCode = 1;
    Require(sceFontGetCharGlyphCode(&unopened, 'A', &glyphCode) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && glyphCode == 0);
    std::uint32_t resolution = 0;
    float scalePixel = 0.0f;
    Require(sceFontGetFontResolution(font, &resolution, &scalePixel) == SCE_FONT_OK && resolution == 1000 && scalePixel == 15.625f);
    resolution = 0;
    Require(sceFontGetFontResolution(font, &resolution, nullptr) == SCE_FONT_OK && resolution == 1000);
    scalePixel = 0.0f;
    Require(sceFontGetFontResolution(font, nullptr, &scalePixel) == SCE_FONT_OK && scalePixel == 15.625f);
    Require(sceFontGetFontResolution(font, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGetFontResolution(font, reinterpret_cast<std::uint32_t*>(0x10), &scalePixel) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontGetFontResolution(font, &resolution, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontGetFontResolution(nullptr, &resolution, &scalePixel) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && resolution == 0 && scalePixel == 0.0f);
    errno = 71;
    Require(sceFontGetFontResolution(nullptr, reinterpret_cast<std::uint32_t*>(0x10), &scalePixel) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(errno == 71);
    resolution = 1;
    scalePixel = 1.0f;
    Require(sceFontGetFontResolution(&unopened, &resolution, &scalePixel) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && resolution == 0 && scalePixel == 0.0f);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);

    FontRenderer renderer = nullptr;
    Require(sceFontCreateRenderer(&memory, sceFontSelectRendererFt(0), &renderer) == SCE_FONT_OK && renderer != nullptr);

    const std::vector<unsigned char> kerningData = KerningFont();
    font = nullptr;
    Require(sceFontOpenFontMemory(library, kerningData.data(), static_cast<std::uint32_t>(kerningData.size()), nullptr, &font) == SCE_FONT_OK && font != nullptr);
    Require(sceFontGetFontGlyphsCount(font, &glyphsCount) == SCE_FONT_OK && glyphsCount == 3);
    Require(sceFontGetCharGlyphCode(font, 'A', &glyphCode) == SCE_FONT_OK && glyphCode == 0x80000001u);
    Require(sceFontGetCharGlyphCode(font, 'V', &glyphCode) == SCE_FONT_OK && glyphCode == 0x80000002u);
    Require(sceFontGetCharGlyphCode(nullptr, 0, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetFontGlyphsCount(nullptr, nullptr) == SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    Require(sceFontGetCharGlyphCode(font, 0, nullptr) == SCE_FONT_ERROR_NO_SUPPORT_CODE);
    Require(sceFontGetCharGlyphCode(font, 0x80000000u, &glyphCode) == SCE_FONT_OK && glyphCode == 0x80000000u);
    Require(sceFontGetCharGlyphCode(font, 0x80000002u, &glyphCode) == SCE_FONT_OK && glyphCode == 0x80000002u);
    Require(sceFontGetCharGlyphCode(font, 0xc0000001u, &glyphCode) == SCE_FONT_OK && glyphCode == 0x80000001u);
    Require(sceFontGetCharGlyphCode(font, 0x80000003u, &glyphCode) == SCE_FONT_ERROR_NO_SUPPORT_GLYPH && glyphCode == 0);
    Require(sceFontGetCharGlyphCode(font, 0x80010001u, &glyphCode) == SCE_FONT_ERROR_NO_SUPPORT_CODE && glyphCode == 0);
    glyphCode = 1;
    Require(sceFontGetCharGlyphCode(font, 'B', &glyphCode) == SCE_FONT_ERROR_NO_SUPPORT_GLYPH && glyphCode == 0);
    glyphCode = 1;
    Require(sceFontGetCharGlyphCode(font, 0, &glyphCode) == SCE_FONT_ERROR_NO_SUPPORT_CODE && glyphCode == 0);
    Require(sceFontSetResolutionDpi(font, 144, 144) == SCE_FONT_OK);
    Require(sceFontSetScalePixel(font, 100.0f, 100.0f) == SCE_FONT_OK);
    FontGlyph glyph = nullptr;
    Require(sceFontGenerateCharGlyph(font, 'A', nullptr, &glyph) == SCE_FONT_OK && glyph != nullptr);
    const auto originalFlags = glyph->flags;
    std::int32_t previousAttribute = -1;
    Require(sceFontGlyphDefineAttribute(glyph, 0x11, &previousAttribute) == SCE_FONT_OK);
    Require(previousAttribute == ((originalFlags & 2) ? 0x11 : 0x10));
    Require(glyph->flags == (originalFlags | 2));
    Require(sceFontGlyphDefineAttribute(glyph, 0x10, &previousAttribute) == SCE_FONT_OK && previousAttribute == 0x11);
    Require(glyph->flags == (originalFlags & ~2u));
    Require(sceFontGlyphDefineAttribute(glyph, 0x10, &previousAttribute) == SCE_FONT_OK && previousAttribute == 0x10);
    Require(sceFontGlyphDefineAttribute(glyph, 0x11, nullptr) == SCE_FONT_OK);
    for (std::int32_t attribute = -1; attribute <= 256; ++attribute) {
        if (attribute == 0x10 || attribute == 0x11) continue;
        previousAttribute = -1;
        Require(sceFontGlyphDefineAttribute(glyph, attribute, &previousAttribute) == SCE_FONT_ERROR_INVALID_PARAMETER);
        Require(previousAttribute == 0 && glyph->flags == (originalFlags | 2));
    }
    previousAttribute = -1;
    Require(sceFontGlyphDefineAttribute(nullptr, 0x11, &previousAttribute) == SCE_FONT_ERROR_INVALID_GLYPH && previousAttribute == 0);
    Require(sceFontGlyphDefineAttribute(nullptr, 0x11, nullptr) == SCE_FONT_ERROR_INVALID_GLYPH);
    FontGlyphOpaque notAGlyph{};
    previousAttribute = -1;
    Require(sceFontGlyphDefineAttribute(&notAGlyph, 0x11, &previousAttribute) == SCE_FONT_ERROR_INVALID_GLYPH && previousAttribute == 0);
    int glyphAttribute = -1;
    Require(sceFontGlyphGetAttribute(glyph, 0x11, &glyphAttribute) == SCE_FONT_OK && glyphAttribute == 0x11);
    Require(sceFontGlyphGetAttribute(glyph, 0x11, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontGlyphGetAttribute(glyph, 0x11, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontGlyphGetAttribute(nullptr, 0x11, &glyphAttribute) == SCE_FONT_ERROR_INVALID_GLYPH);
    Require(sceFontDeleteGlyph(&memory, &glyph) == SCE_FONT_OK && glyph == nullptr);
    FontKerning kerning{1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -20.0f));
    kerning = {1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_ERROR_NOT_BOUND_RENDERER && KerningIs(kerning, 0.0f));
    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -20.0f));
    Require(sceFontSetupRenderScalePixel(font, 50.0f, 50.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -10.0f));
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -20.0f));
    Require(sceFontSetupRenderScalePoint(font, 20.0f, 20.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && KerningIs(kerning, -8.0f));
    kerning = {1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetRenderScaledKerning(font, 'V', 'A', &kerning) == SCE_FONT_OK && KerningIs(kerning, 0.0f));
    kerning = {1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetRenderScaledKerning(font, 'A', 'B', &kerning) == SCE_FONT_OK && KerningIs(kerning, 0.0f));
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = EBUSY;
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', reinterpret_cast<FontKerning*>(std::uintptr_t{0x10})) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == EBUSY);
    kerning = {1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetRenderScaledKerning(nullptr, 'A', 'V', &kerning) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && KerningIs(kerning, 0.0f));
    kerning = {1.0f, 1.0f, 1.0f, 1.0f};
    Require(sceFontGetRenderScaledKerning(&unopened, 'A', 'V', &kerning) == SCE_FONT_ERROR_INVALID_FONT_HANDLE && KerningIs(kerning, 0.0f));
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_ERROR_NOT_BOUND_RENDERER);

    CheckPointAndDpiScale(font, library, &memory, renderer);
    CheckRenderEffects(font, renderer);

    ParsedText parsed{"AV", 0, font};
    FontTextSource source{};
    Require(sceFontTextSourceInit(&source, parsed.text, 2, ParseText, &parsed) == SCE_FONT_OK);
    FontString string = nullptr;
    Require(sceFontCreateString(&memory, &source, nullptr, &string) == SCE_FONT_OK && string != nullptr);
    std::uint32_t characterCount = 0;
    FontTextCharacter* characters = sceFontStringRefersTextCharacters(string, &characterCount);
    Require(characters != nullptr && characterCount == 2);
    FontWriting writing{};
    Require(sceFontWritingInit(&writing, string, characters) == SCE_FONT_OK);
    constexpr std::uint64_t guard = 0x5a5a5a5a5a5a5a5aull;
    struct {
        const FontWritingLetterStep* letter;
        std::uint64_t guard;
    } out{reinterpret_cast<const FontWritingLetterStep*>(&memory), guard};
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr && out.guard == guard);
    const FontWritingStep* step = sceFontWritingRefersRenderStep(&writing);
    Require(step != nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == characters && out.letter != nullptr && out.guard == guard);
    Require(out.letter->x == step->x && out.letter->advanceX == step->advanceX && out.letter->Components.textsIndex == 0 && out.letter->Components.characterTextCount == 1);
    const FontWritingLetterStep* retainedLetter = out.letter;
    const FontWritingLetterStep retainedValue = *retainedLetter;
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr && out.guard == guard);
    Require(std::memcmp(retainedLetter, &retainedValue, sizeof(retainedValue)) == 0);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == nullptr);
    step = sceFontWritingRefersRenderStep(&writing);
    Require(step != nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == characters + 1 && out.guard == guard);
    Require(out.letter->x == step->x && out.letter->Components.textsIndex == 1 && out.letter->Components.glyphsIndex == 1);
    Require(out.letter == retainedLetter);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == nullptr);
    out.letter = retainedLetter;
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr && out.guard == guard);
    Require(sceFontWritingRefersRenderStep(&writing) == nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr);
    Require(sceFontWritingInit(&writing, string, characters) == SCE_FONT_OK);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr);
    Require(sceFontWritingRefersRenderStep(&writing) != nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, reinterpret_cast<const FontWritingLetterStep**>(0x10)) == nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, nullptr) == characters);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr);
    Require(sceFontWritingInit(&writing, string, characters) == SCE_FONT_OK);
    Require(sceFontWritingRefersRenderStep(&writing) != nullptr);
    Require(sceFontWritingRefersRenderStep(&writing) != nullptr);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == characters + 1 && out.letter == retainedLetter && out.guard == guard);
    Require(sceFontWritingRefersRenderStepCharacter(&writing, &out.letter) == nullptr && out.letter == nullptr);
    Require(sceFontDestroyString(&string) == SCE_FONT_OK);
    CheckWritingDoesNotOwnCharacters(&memory, font);
    CheckWritingAfterStringDestroyed(font);
    CheckTextCodes(&memory, font);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);

    Require(sceFontDestroyRenderer(&renderer) == SCE_FONT_OK && renderer == nullptr);
    Require(sceFontDestroyRenderer(&renderer) == SCE_FONT_ERROR_INVALID_RENDERER);
    CheckOutlineBuffer();

    Require(sceFontDestroyLibrary(&library) == SCE_FONT_OK && library == nullptr);
    Require(sceFontDestroyLibrary(&library) == SCE_FONT_ERROR_INVALID_LIBRARY);
    Require(allocations == 0);
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_ERROR_INVALID_MEMORY);
    FontTextCharacter character{};
    character.characterCode = 'A';
    int syllableState = -1;
    Require(sceFontCharacterGetSyllableStringState(&character, &syllableState) == SCE_FONT_OK && syllableState == 0);
    syllableState = -1;
    Require(sceFontCharacterGetSyllableStringState(nullptr, &syllableState) == SCE_FONT_ERROR_INVALID_PARAMETER && syllableState == 0);
    Require(sceFontCharacterGetSyllableStringState(&character, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontCharacterGetSyllableStringState(&character, reinterpret_cast<int*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    syllableState = -1;
    Require(sceFontCharacterGetSyllableStringState(reinterpret_cast<const FontTextCharacter*>(0x10), &syllableState) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(syllableState == 0 && errno == 71);

    const auto* glyphs0 = sceFontSelectGlyphsFt(0);
    Require(glyphs0 != nullptr);
    const auto* glyphTable = reinterpret_cast<const std::uint16_t*>(glyphs0);
    Require(glyphTable[0] == 0x0F1F);
    Require(glyphTable[1] == 0xF200);
    Require(glyphTable[2] == 0x0F03);
    Require(glyphTable[3] == 0xF8F0);
    Require(sceFontSelectGlyphsFt(1) == nullptr);
    Require(sceFontSelectGlyphsFt(-1) == nullptr);

    std::filesystem::remove_all(fontRoot);
}
