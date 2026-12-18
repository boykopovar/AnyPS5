#include "prx/libfreetype/libfreetype.hpp"
#include "prx/libSceFreeType/libSceFreeType.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "FontFixture.hpp"
#include "tests/CommandLineArgument.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H

#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <random>
#include <source_location>
#include <vector>

#ifdef _WIN32
#include "prx/libkernel/libkernel.hpp"
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

using FreeType::GuestBitmap;
using FreeType::GuestVector;
using LegacyFreeType::Color;

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Legacy FreeType bitmap blend check failed at line %u\n", location.line());
        std::abort();
    }
}

static auto Load(const std::filesystem::path& path) {
#ifdef _WIN32
    auto module = LoadLibraryW(path.c_str());
    if (!module) std::fprintf(stderr, "LoadLibraryW failed: %lu\n", GetLastError());
#else
    auto module = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) std::fprintf(stderr, "%s\n", dlerror());
#endif
    Require(module != nullptr);
    return module;
}

template <typename TFunction, typename TModule>
static TFunction Import(TModule module, const char* name) {
#ifdef _WIN32
    const auto address = GetProcAddress(module, name);
#else
    const auto address = dlsym(module, name);
#endif
    if (!address) std::fprintf(stderr, "Missing symbol: %s\n", name);
    Require(address != nullptr);
    return std::bit_cast<TFunction>(address);
}

struct Api {
    decltype(&FT_Init_FreeType_nid_postfix) initialize;
    decltype(&FT_Done_FreeType_nid_postfix) doneLibrary;
    decltype(&FT_New_Memory_Face_nid_postfix) newFace;
    decltype(&FT_Done_Face_nid_postfix) doneFace;
    decltype(&FT_Bitmap_Done_nid_postfix) doneBitmap;
    decltype(&freetypeLegacyBitmapBlend_nid_no_patch) blend;
};

class GuardedTail {
public:
    explicit GuardedTail(std::size_t bytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(static_cast<unsigned char*>(memory) + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        memory = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(memory != MAP_FAILED);
        Require(mprotect(static_cast<unsigned char*>(memory) + page, page, PROT_NONE) == 0);
#endif
        Require(bytes <= page);
        data = static_cast<unsigned char*>(memory) + page - bytes;
    }
    ~GuardedTail() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, page * 2);
#endif
    }
    GuardedTail(const GuardedTail&) = delete;
    GuardedTail& operator=(const GuardedTail&) = delete;
    template <class T> T* As() const { return static_cast<T*>(data); }

private:
    void* memory = nullptr;
    std::size_t page = 0;
    void* data = nullptr;
};

struct Source {
    std::vector<unsigned char> pixels;
    GuestBitmap guest{};

    FT_Bitmap Native() const {
        return {guest.rows, guest.width, guest.pitch, guest.buffer, guest.num_grays, guest.pixel_mode, guest.palette_mode, guest.palette};
    }
};

static Source MakeSource(unsigned char mode, std::uint32_t rows, std::uint32_t width, bool negativePitch, std::uint32_t seed) {
    std::uint32_t stride = width;
    std::uint16_t grays = 256;
    switch (mode) {
        case FT_PIXEL_MODE_MONO: stride = (width + 7) / 8; grays = 2; break;
        case FT_PIXEL_MODE_GRAY2: stride = (width + 3) / 4; grays = 4; break;
        case FT_PIXEL_MODE_GRAY4: stride = (width + 1) / 2; grays = 16; break;
        case FT_PIXEL_MODE_BGRA: stride = width * 4; break;
        default: break;
    }
    stride += seed % 3;
    Source source;
    source.pixels.resize(static_cast<std::size_t>(stride) * rows);
    std::mt19937 random(seed);
    for (auto& pixel : source.pixels) pixel = static_cast<unsigned char>(random());
    if (seed % 5 == 0) {
        for (std::size_t index = 0; index < source.pixels.size(); index += 3) source.pixels[index] = index % 2 ? 0 : 255;
    }
    const int pitch = static_cast<int>(stride);
    source.guest = {rows, width, negativePitch ? -pitch : pitch, source.pixels.empty() ? nullptr : source.pixels.data(), grays, mode, 0, nullptr};
    return source;
}

static std::vector<unsigned char> Pixels(const unsigned char* buffer, std::uint32_t rows, std::int32_t pitch) {
    if (!buffer) return {};
    const std::size_t stride = static_cast<std::size_t>(pitch < 0 ? -static_cast<std::int64_t>(pitch) : pitch);
    return {buffer, buffer + stride * rows};
}

static void CheckSame(const GuestBitmap& guest, const FT_Bitmap& native, const GuestVector& guestOffset, const FT_Vector& nativeOffset,
                      std::source_location caller = std::source_location::current()) {
    if (guest.rows != native.rows || guest.width != native.width || guest.pitch != native.pitch || guestOffset.x != nativeOffset.x || guestOffset.y != nativeOffset.y) {
        std::fprintf(stderr, "bitmap mismatch from line %u: guest %ux%u pitch %d mode %u offset (%lld, %lld); FreeType %ux%u pitch %d mode %u offset (%lld, %lld)\n",
                     caller.line(), guest.rows, guest.width, guest.pitch, guest.pixel_mode, static_cast<long long>(guestOffset.x), static_cast<long long>(guestOffset.y),
                     native.rows, native.width, native.pitch, native.pixel_mode, static_cast<long long>(nativeOffset.x), static_cast<long long>(nativeOffset.y));
    }
    Require(guest.rows == native.rows && guest.width == native.width && guest.pitch == native.pitch);
    Require(guest.num_grays == native.num_grays && guest.pixel_mode == native.pixel_mode && guest.palette_mode == native.palette_mode);
    Require((guest.buffer == nullptr) == (native.buffer == nullptr));
    Require(Pixels(guest.buffer, guest.rows, guest.pitch) == Pixels(native.buffer, native.rows, native.pitch));
    Require(guestOffset.x == nativeOffset.x && guestOffset.y == nativeOffset.y);
}

struct Step {
    unsigned char mode;
    std::uint32_t rows;
    std::uint32_t width;
    GuestVector offset;
    Color color;
};

static void CheckSequences(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    const std::array<Color, 4> colors{{{255, 255, 255, 255}, {10, 200, 90, 255}, {255, 0, 128, 77}, {0, 0, 0, 0}}};
    const std::vector<std::vector<Step>> sequences{
        {{FT_PIXEL_MODE_GRAY, 9, 7, {0, 0}, colors[0]}},
        {{FT_PIXEL_MODE_GRAY, 5, 4, {64, 128}, colors[1]}, {FT_PIXEL_MODE_GRAY, 6, 3, {-128, 320}, colors[2]}, {FT_PIXEL_MODE_GRAY, 2, 9, {200, -70}, colors[0]}},
        {{FT_PIXEL_MODE_MONO, 7, 13, {32, 63}, colors[1]}, {FT_PIXEL_MODE_GRAY2, 4, 6, {-65, 0}, colors[2]}, {FT_PIXEL_MODE_GRAY4, 3, 5, {128, 128}, colors[3]}},
        {{FT_PIXEL_MODE_LCD, 4, 12, {0, 64}, colors[0]}, {FT_PIXEL_MODE_LCD_V, 9, 4, {256, -256}, colors[1]}, {FT_PIXEL_MODE_BGRA, 3, 3, {64, 64}, colors[2]}},
        {{FT_PIXEL_MODE_GRAY, 1, 1, {-640, 640}, colors[2]}, {FT_PIXEL_MODE_GRAY, 1, 1, {640, -640}, colors[1]}, {FT_PIXEL_MODE_GRAY, 4, 4, {0, 0}, colors[0]}},
        {{FT_PIXEL_MODE_GRAY, 8, 8, {0, 512}, colors[0]}, {FT_PIXEL_MODE_GRAY, 3, 3, {128, 384}, colors[1]}},
    };
    std::uint32_t seed = 1;
    for (const auto& sequence : sequences) {
        GuestBitmap guest{};
        FT_Bitmap native;
        FT_Bitmap_Init(&native);
        GuestVector guestOffset{0x1234, -0x5678};
        FT_Vector nativeOffset{0x1234, -0x5678};
        for (const auto& step : sequence) {
            const Source source = MakeSource(step.mode, step.rows, step.width, false, seed++);
            const auto before = source.pixels;
            const FT_Bitmap nativeSource = source.Native();
            const int error = api.blend(library, &source.guest, step.offset, &guest, &guestOffset, step.color);
            const FT_Color color{step.color.blue, step.color.green, step.color.red, step.color.alpha};
            Require(error == FT_Bitmap_Blend(nativeLibrary, &nativeSource, {static_cast<FT_Pos>(step.offset.x), static_cast<FT_Pos>(step.offset.y)}, &native,
                                             &nativeOffset, color));
            Require(error == 0 && guest.pixel_mode == FT_PIXEL_MODE_BGRA && guest.buffer != nullptr);
            CheckSame(guest, native, guestOffset, nativeOffset);
            Require(source.pixels == before);
        }
        Require(api.doneBitmap(library, &guest) == 0 && FT_Bitmap_Done(nativeLibrary, &native) == 0);
        Require(guest.buffer == nullptr && guest.rows == 0 && guest.width == 0);
    }
}

static void CheckErrors(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    const Color color{1, 2, 3, 255};
    const FT_Color nativeColor{1, 2, 3, 255};
    Source source = MakeSource(FT_PIXEL_MODE_GRAY, 4, 4, false, 77);
    GuestBitmap empty{};
    GuestVector offset{5, 6};
    Require(api.blend(nullptr, &source.guest, {}, &empty, &offset, color) == FT_Err_Invalid_Argument);
    errno = 71;
    Require(api.blend(reinterpret_cast<FreeType::GuestLibrary*>(std::uintptr_t{0x10}), &source.guest, {}, &empty, &offset, color) == FT_Err_Invalid_Argument && errno == 71);
    Require(api.blend(library, nullptr, {}, &empty, &offset, color) == FT_Err_Invalid_Argument);
    Require(api.blend(library, &source.guest, {}, nullptr, &offset, color) == FT_Err_Invalid_Argument);
    Require(api.blend(library, &source.guest, {}, &empty, nullptr, color) == FT_Err_Invalid_Argument);
    Require(empty.buffer == nullptr && empty.pixel_mode == 0 && offset.x == 5 && offset.y == 6);
    const auto unmapped = std::uintptr_t{0x10};
    Require(api.blend(library, reinterpret_cast<const GuestBitmap*>(unmapped), {}, &empty, &offset, color) == FT_Err_Invalid_Argument);
    Require(api.blend(library, &source.guest, {}, reinterpret_cast<GuestBitmap*>(unmapped), &offset, color) == FT_Err_Invalid_Argument);
    Require(api.blend(library, &source.guest, {}, &empty, reinterpret_cast<GuestVector*>(unmapped), color) == FT_Err_Invalid_Argument);
    GuestBitmap unmappedPixels = source.guest;
    unmappedPixels.buffer = reinterpret_cast<unsigned char*>(unmapped);
    Require(api.blend(library, &unmappedPixels, {}, &empty, &offset, color) == FT_Err_Invalid_Argument);
    GuardedTail tailPixels(source.pixels.size());
    std::memcpy(tailPixels.As<unsigned char>(), source.pixels.data(), source.pixels.size());
    GuestBitmap oversized = source.guest;
    oversized.buffer = tailPixels.As<unsigned char>();
    oversized.rows = 0x40000000u;
    Require(api.blend(library, &oversized, {}, &empty, &offset, color) == FT_Err_Invalid_Argument);
    static const GuestBitmap readOnlyTarget{};
    static const GuestVector readOnlyOffset{5, 6};
    Require(api.blend(library, &source.guest, {}, const_cast<GuestBitmap*>(&readOnlyTarget), &offset, color) == FT_Err_Invalid_Argument);
    Require(api.blend(library, &source.guest, {}, &empty, const_cast<GuestVector*>(&readOnlyOffset), color) == FT_Err_Invalid_Argument);
    Require(empty.buffer == nullptr && empty.pixel_mode == 0 && offset.x == 5 && offset.y == 6);
    {
        GuestBitmap tailSource = source.guest;
        tailSource.buffer = tailPixels.As<unsigned char>();
        GuestBitmap guest{};
        GuestVector guestOffset{};
        FT_Bitmap native;
        FT_Bitmap_Init(&native);
        FT_Vector nativeOffset{};
        const FT_Bitmap nativeSource = source.Native();
        Require(api.blend(library, &tailSource, {64, 64}, &guest, &guestOffset, color) == 0);
        Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {64, 64}, &native, &nativeOffset, nativeColor) == 0);
        CheckSame(guest, native, guestOffset, nativeOffset);
        Require(api.doneBitmap(library, &guest) == 0 && FT_Bitmap_Done(nativeLibrary, &native) == 0);
    }

    GuestBitmap target{};
    FT_Bitmap native;
    FT_Bitmap_Init(&native);
    GuestVector guestOffset{};
    FT_Vector nativeOffset{};
    const FT_Bitmap nativeSource = source.Native();
    Require(api.blend(library, &source.guest, {64, 64}, &target, &guestOffset, color) == 0);
    Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {64, 64}, &native, &nativeOffset, nativeColor) == 0);
    CheckSame(target, native, guestOffset, nativeOffset);

    struct Case {
        Source source;
        GuestVector offset;
        GuestVector targetOffset;
        unsigned char targetMode;
        bool flipTargetPitch;
    };
    std::vector<Case> cases;
    cases.push_back({MakeSource(FT_PIXEL_MODE_NONE, 4, 4, false, 3), {0, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 0, 4, false, 4), {0, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 3, 0, false, 6), {0, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, true, 8), {0, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, false, 9), {0, 0}, guestOffset, FT_PIXEL_MODE_GRAY, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, false, 11), {0x20000 * 64, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, false, 12), {0, -0x20000 * 64}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, false, 13), {0, 0}, {-0x20000 * 64, 0}, FT_PIXEL_MODE_BGRA, false});
    cases.push_back({MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, true, 14), {64, 0}, guestOffset, FT_PIXEL_MODE_BGRA, true});
    Source huge = MakeSource(FT_PIXEL_MODE_GRAY, 1, 1, false, 15);
    huge.guest.width = 0x8000;
    cases.push_back({std::move(huge), {0, 0}, guestOffset, FT_PIXEL_MODE_BGRA, false});
    for (auto& item : cases) {
        GuestBitmap guestTarget = target;
        FT_Bitmap nativeTarget = native;
        guestTarget.pixel_mode = item.targetMode;
        nativeTarget.pixel_mode = item.targetMode;
        std::vector<unsigned char> guestPixels = Pixels(target.buffer, target.rows, target.pitch);
        std::vector<unsigned char> nativePixels = guestPixels;
        guestTarget.buffer = guestPixels.data();
        nativeTarget.buffer = nativePixels.data();
        if (item.flipTargetPitch) {
            guestTarget.pitch = -guestTarget.pitch;
            nativeTarget.pitch = -nativeTarget.pitch;
        }
        GuestVector itemOffset = item.targetOffset;
        FT_Vector itemNativeOffset{static_cast<FT_Pos>(item.targetOffset.x), static_cast<FT_Pos>(item.targetOffset.y)};
        const FT_Bitmap itemSource = item.source.Native();
        const int error = api.blend(library, &item.source.guest, item.offset, &guestTarget, &itemOffset, color);
        Require(error == FT_Bitmap_Blend(nativeLibrary, &itemSource, {static_cast<FT_Pos>(item.offset.x), static_cast<FT_Pos>(item.offset.y)}, &nativeTarget,
                                         &itemNativeOffset, nativeColor));
        Require(guestTarget.buffer == guestPixels.data() && nativeTarget.buffer == nativePixels.data());
        Require(guestTarget.rows == nativeTarget.rows && guestTarget.width == nativeTarget.width && guestTarget.pitch == nativeTarget.pitch);
        Require(guestTarget.pixel_mode == nativeTarget.pixel_mode && guestPixels == nativePixels);
        Require(itemOffset.x == itemNativeOffset.x && itemOffset.y == itemNativeOffset.y);
        if (&item != &cases[8]) Require(guestPixels == Pixels(target.buffer, target.rows, target.pitch));
    }
    Require(api.doneBitmap(library, &target) == 0 && FT_Bitmap_Done(nativeLibrary, &native) == 0);
}

static std::int64_t WholePixels(std::int64_t value) {
    return value & ~std::int64_t{63};
}

static void CheckWideOffsets(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    const Color color{70, 140, 210, 255};
    const FT_Color nativeColor{color.blue, color.green, color.red, color.alpha};
    constexpr std::int64_t wide = std::int64_t{1} << 40;
    constexpr std::int64_t lowest = std::numeric_limits<std::int64_t>::min();
    constexpr std::int64_t highest = std::numeric_limits<std::int64_t>::max();
    const std::array<GuestVector, 5> positions{{{wide + 197, -wide + 7}, {-wide - 1, wide}, {highest, lowest}, {lowest + 5, highest - 70}, {130, 2 * wide}}};
    std::uint32_t seed = 101;
    for (const auto& position : positions) {
        const Source source = MakeSource(FT_PIXEL_MODE_GRAY, 3, 5, false, seed++);
        const FT_Bitmap nativeSource = source.Native();
        GuestBitmap guest{};
        GuestVector guestOffset{-wide, highest};
        FT_Bitmap native;
        FT_Bitmap_Init(&native);
        FT_Vector nativeOffset{};
        Require(api.blend(library, &source.guest, position, &guest, &guestOffset, color) == 0);
        Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {static_cast<FT_Pos>(position.x & 63), static_cast<FT_Pos>(position.y & 63)}, &native,
                                &nativeOffset, nativeColor) == 0);
        Require(guestOffset.x == WholePixels(position.x) && guestOffset.y == WholePixels(position.y));
        CheckSame(guest, native, {}, nativeOffset);
        FT_Bitmap full;
        FT_Bitmap_Init(&full);
        FT_Vector fullOffset{};
        if constexpr (sizeof(FT_Pos) == sizeof(std::int64_t)) {
            Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {static_cast<FT_Pos>(position.x), static_cast<FT_Pos>(position.y)}, &full, &fullOffset,
                                    nativeColor) == 0);
            CheckSame(guest, full, guestOffset, fullOffset);
        }

        const GuestBitmap placed = guest;
        const GuestVector placedOffset = guestOffset;
        const auto pixels = Pixels(guest.buffer, guest.rows, guest.pitch);
        Require(api.blend(library, &source.guest, position, &guest, &guestOffset, color) == FT_Err_Invalid_Argument);
        Require(guest.buffer == placed.buffer && guest.rows == placed.rows && guest.width == placed.width && guest.pitch == placed.pitch);
        Require(guest.pixel_mode == placed.pixel_mode && Pixels(guest.buffer, guest.rows, guest.pitch) == pixels);
        Require(guestOffset.x == placedOffset.x && guestOffset.y == placedOffset.y);
        if constexpr (sizeof(FT_Pos) == sizeof(std::int64_t)) {
            Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {static_cast<FT_Pos>(position.x), static_cast<FT_Pos>(position.y)}, &full, &fullOffset,
                                    nativeColor) == FT_Err_Invalid_Argument);
            CheckSame(guest, full, guestOffset, fullOffset);
        }

        GuestVector farOffset{position.y, position.x};
        Require(api.blend(library, &source.guest, {64, 64}, &guest, &farOffset, color) == FT_Err_Invalid_Argument);
        Require(farOffset.x == position.y && farOffset.y == position.x && Pixels(guest.buffer, guest.rows, guest.pitch) == pixels);
        Require(guest.rows == placed.rows && guest.width == placed.width);
        if constexpr (sizeof(FT_Pos) == sizeof(std::int64_t)) {
            FT_Vector farNative{static_cast<FT_Pos>(position.y), static_cast<FT_Pos>(position.x)};
            Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {64, 64}, &full, &farNative, nativeColor) == FT_Err_Invalid_Argument);
            Require(farNative.x == farOffset.x && farNative.y == farOffset.y);
        }
        Require(api.doneBitmap(library, &guest) == 0 && FT_Bitmap_Done(nativeLibrary, &native) == 0 && FT_Bitmap_Done(nativeLibrary, &full) == 0);

        const Source none = MakeSource(FT_PIXEL_MODE_NONE, 2, 2, false, seed++);
        GuestBitmap empty{};
        GuestVector kept{position.y, position.x};
        Require(api.blend(library, &none.guest, position, &empty, &kept, color) == 0);
        Require(empty.buffer == nullptr && empty.rows == 0 && empty.width == 0 && kept.x == position.y && kept.y == position.x);
    }
}

static void CheckGlyphSlotTarget(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    const auto font = FontFixture::BuildFont(1, {});
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face nativeFace = nullptr;
    Require(api.newFace(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0);
    Require(FT_New_Memory_Face(nativeLibrary, font.data(), static_cast<FT_Long>(font.size()), 0, &nativeFace) == 0);
    FreeType::GuestFace* owner = nullptr;
    for (const auto& candidate : library->faces) {
        if (&candidate->rec == face) owner = candidate.get();
    }
    Require(owner != nullptr && face->glyph != nullptr);
    auto& guest = face->glyph->bitmap;
    auto& native = nativeFace->glyph->bitmap;
    GuestVector offset{0, 0};
    FT_Vector nativeOffset{0, 0};
    const Color color{33, 99, 177, 255};
    const FT_Color nativeColor{color.blue, color.green, color.red, color.alpha};
    for (const auto position : std::array<GuestVector, 3>{{{0, 0}, {-192, 320}, {256, -128}}}) {
        const Source source = MakeSource(FT_PIXEL_MODE_GRAY, 3, 5, false, 19);
        const FT_Bitmap nativeSource = source.Native();
        Require(api.blend(library, &source.guest, position, &guest, &offset, color) ==
                FT_Bitmap_Blend(nativeLibrary, &nativeSource, {static_cast<FT_Pos>(position.x), static_cast<FT_Pos>(position.y)}, &native, &nativeOffset, nativeColor));
        CheckSame(guest, native, offset, nativeOffset);
        CheckSame(guest, owner->host->glyph->bitmap, offset, nativeOffset);
        Require(guest.buffer != nullptr && guest.buffer == owner->host->glyph->bitmap.buffer);
    }
    guest.pixel_mode = FT_PIXEL_MODE_GRAY;
    native.pixel_mode = FT_PIXEL_MODE_GRAY;
    const Source source = MakeSource(FT_PIXEL_MODE_GRAY, 2, 2, false, 23);
    const FT_Bitmap nativeSource = source.Native();
    const auto before = Pixels(guest.buffer, guest.rows, guest.pitch);
    Require(api.blend(library, &source.guest, {}, &guest, &offset, color) ==
            FT_Bitmap_Blend(nativeLibrary, &nativeSource, {}, &native, &nativeOffset, nativeColor));
    Require(Pixels(guest.buffer, guest.rows, guest.pitch) == before);
    CheckSame(guest, native, offset, nativeOffset);
    CheckSame(guest, owner->host->glyph->bitmap, offset, nativeOffset);
    Require(api.doneBitmap(library, &guest) == 0 && FT_Bitmap_Done(nativeLibrary, &native) == 0);
    Require(owner->host->glyph->bitmap.buffer == nullptr);
    Require(api.doneFace(face) == 0 && FT_Done_Face(nativeFace) == 0);
}

static void CheckInPlace(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary, GuestBitmap* guestTarget, GuestVector* guestOffset) {
    const Source source = MakeSource(FT_PIXEL_MODE_GRAY, 3, 4, false, 31);
    const FT_Bitmap nativeSource = source.Native();
    std::vector<unsigned char> nativePixels = Pixels(guestTarget->buffer, guestTarget->rows, guestTarget->pitch);
    FT_Bitmap native{guestTarget->rows, guestTarget->width, guestTarget->pitch, nativePixels.data(), guestTarget->num_grays, guestTarget->pixel_mode, 0, nullptr};
    FT_Vector nativeOffset{static_cast<FT_Pos>(guestOffset->x), static_cast<FT_Pos>(guestOffset->y)};
    unsigned char* const buffer = guestTarget->buffer;
    Require(api.blend(library, &source.guest, {128, 192}, guestTarget, guestOffset, {40, 80, 120, 200}) == 0);
    Require(FT_Bitmap_Blend(nativeLibrary, &nativeSource, {128, 192}, &native, &nativeOffset, {40, 80, 120, 200}) == 0);
    Require(guestTarget->buffer == buffer && native.buffer == nativePixels.data());
    Require(guestTarget->rows == native.rows && guestTarget->width == native.width && guestTarget->pitch == native.pitch);
    Require(Pixels(guestTarget->buffer, guestTarget->rows, guestTarget->pitch) == nativePixels);
    Require(guestOffset->x == nativeOffset.x && guestOffset->y == nativeOffset.y);
}

static void CheckInPlaceHost(const Api& api, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    std::vector<unsigned char> pixels(8 * 8 * 4, 0x40);
    GuestBitmap target{8, 8, 32, pixels.data(), 256, FT_PIXEL_MODE_BGRA, 0, nullptr};
    GuestVector offset{0, 512};
    CheckInPlace(api, library, nativeLibrary, &target, &offset);
}

#ifdef _WIN32
struct KernelApi {
    decltype(&sceKernelAllocateDirectMemory) allocate;
    decltype(&sceKernelMapDirectMemory) map;
    decltype(&sceKernelMprotect) protect;
    decltype(&sceKernelMunmap) unmap;
    decltype(&sceKernelReleaseDirectMemory) release;
};

class GuestPages {
public:
    static constexpr std::size_t Page = 0x4000;

    explicit GuestPages(const KernelApi& api) : api(api) {
        Require(api.allocate(0, 0x7fffffffffll, Page * 3, 0, 0, &physical) == 0);
        Require(api.map(&mapping, Page * 3, 3, 0, physical, 0) == 0);
        std::memset(mapping, 0xA5, Page * 3);
    }

    ~GuestPages() {
        Require(api.unmap(reinterpret_cast<std::uint64_t>(mapping), Page * 3) == 0);
        Require(api.release(physical, Page * 3) == 0);
    }

    template <typename TValue>
    TValue* At(unsigned page, std::size_t offset = 16) const {
        return reinterpret_cast<TValue*>(static_cast<unsigned char*>(mapping) + Page * page + offset);
    }

    void Protect(unsigned page, int protection) const {
        Require(api.protect(static_cast<unsigned char*>(mapping) + Page * page, Page, protection) == 0);
        if (protection == 1) {
            MEMORY_BASIC_INFORMATION information{};
            Require(VirtualQuery(At<unsigned char>(page), &information, sizeof(information)) == sizeof(information));
            Require(information.Protect == PAGE_READONLY);
        }
    }

    std::vector<unsigned char> Snapshot() const {
        const auto* bytes = static_cast<const unsigned char*>(mapping);
        return {bytes, bytes + Page * 3};
    }

private:
    const KernelApi& api;
    std::int64_t physical = 0;
    void* mapping = nullptr;
};

static void CheckGuestMemory(const Api& api, const KernelApi& kernel, FreeType::GuestLibrary* library, FT_Library nativeLibrary) {
    GuestPages pages(kernel);
    auto* target = pages.At<GuestBitmap>(0);
    auto* offset = pages.At<GuestVector>(1);
    auto* pixels = pages.At<unsigned char>(2);
    std::memset(pixels, 0x40, 8 * 8 * 4);
    *target = {8, 8, 32, pixels, 256, FT_PIXEL_MODE_BGRA, 0, nullptr};
    *offset = {0, 512};
    const Source source = MakeSource(FT_PIXEL_MODE_GRAY, 3, 4, false, 31);
    for (unsigned page = 0; page < 3; ++page) {
        pages.Protect(page, 1);
        const auto before = pages.Snapshot();
        Require(api.blend(library, &source.guest, {128, 192}, target, offset, {40, 80, 120, 200}) == FT_Err_Invalid_Argument);
        Require(pages.Snapshot() == before);
        pages.Protect(page, 3);
    }
    pages.Protect(2, 1);
    GuestBitmap host{};
    GuestVector hostOffset{};
    const Source readOnlySource = [&] {
        Source copy = MakeSource(FT_PIXEL_MODE_BGRA, 2, 2, false, 41);
        copy.guest.buffer = pixels;
        copy.guest.pitch = 32;
        return copy;
    }();
    const auto readOnly = pages.Snapshot();
    Require(api.blend(library, &readOnlySource.guest, {0, 0}, &host, &hostOffset, {9, 9, 9, 255}) == 0 && pages.Snapshot() == readOnly);
    Require(api.doneBitmap(library, &host) == 0);
    pages.Protect(2, 3);
    CheckInPlace(api, library, nativeLibrary, target, offset);
}
#endif

int main(int argc, char** argv) {
    Require(argc == 4);
    const bool patched = std::strcmp(argv[3], "patched") == 0;
    Require(patched || std::strcmp(argv[3], "unpatched") == 0);
    auto module = Load(ArgumentPath(argv, 1));
    auto base = Load(ArgumentPath(argv, 2));
#ifdef _WIN32
    auto kernel = Load(ArgumentPath(argv, 2).parent_path() / "libkernel.prx");
    const KernelApi kernelApi{
        Import<decltype(KernelApi::allocate)>(kernel, patched ? "rTXw65xmLIA" : "sceKernelAllocateDirectMemory"),
        Import<decltype(KernelApi::map)>(kernel, patched ? "L-Q3LEjIbgA" : "sceKernelMapDirectMemory"),
        Import<decltype(KernelApi::protect)>(kernel, patched ? "vSMAm3cxYTY" : "sceKernelMprotect"),
        Import<decltype(KernelApi::unmap)>(kernel, patched ? "cQke9UuBQOk" : "sceKernelMunmap"),
        Import<decltype(KernelApi::release)>(kernel, patched ? "MBuItvba6z8" : "sceKernelReleaseDirectMemory")
    };
#endif
    Api api{};
    api.initialize = Import<decltype(api.initialize)>(base, patched ? "GNsiLzm4SH8" : "FT_Init_FreeType_nid_postfix");
    api.doneLibrary = Import<decltype(api.doneLibrary)>(base, patched ? "dH02CpEEcYk" : "FT_Done_FreeType_nid_postfix");
    api.newFace = Import<decltype(api.newFace)>(base, patched ? "40Wa2neSLM0" : "FT_New_Memory_Face_nid_postfix");
    api.doneFace = Import<decltype(api.doneFace)>(base, patched ? "OgFczHko0w8" : "FT_Done_Face_nid_postfix");
    api.doneBitmap = Import<decltype(api.doneBitmap)>(base, patched ? "Mu2upxmY2C8" : "FT_Bitmap_Done_nid_postfix");
    api.blend = Import<decltype(api.blend)>(module, patched ? "C3-qsnriefE" : "C3-qsnriefE_nid_no_patch_cut");
    FreeType::GuestLibrary* library = nullptr;
    FT_Library nativeLibrary = nullptr;
    Require(api.initialize(&library) == 0 && FT_Init_FreeType(&nativeLibrary) == 0);
    CheckSequences(api, library, nativeLibrary);
    CheckErrors(api, library, nativeLibrary);
    CheckWideOffsets(api, library, nativeLibrary);
    CheckInPlaceHost(api, library, nativeLibrary);
    CheckGlyphSlotTarget(api, library, nativeLibrary);
#ifdef _WIN32
    CheckGuestMemory(api, kernelApi, library, nativeLibrary);
#endif
    Require(api.doneLibrary(library) == 0 && FT_Done_FreeType(nativeLibrary) == 0);
#ifdef _WIN32
    Require(FreeLibrary(base) != 0 && FreeLibrary(module) != 0 && FreeLibrary(kernel) != 0);
#else
    Require(dlclose(base) == 0 && dlclose(module) == 0);
#endif
}
