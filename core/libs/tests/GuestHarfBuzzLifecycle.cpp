#include "FontFixture.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libharfbuzz/include/Lifecycle.hpp"
#include "prx/libharfbuzz/include/InventoryExports.hpp"
#include "tests/CommandLineArgument.hpp"

#include <hb-ft.h>

#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#endif

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "HarfBuzz lifecycle check failed at line %u\n", location.line());
        std::abort();
    }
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
    decltype(&hb_blob_create_nid_postfix) blob;
    decltype(&hb_face_create_for_tables_nid_postfix) face;
    decltype(&hb_face_destroy_nid_postfix) destroyFace;
    decltype(&hb_font_create_nid_postfix) font;
    decltype(&hb_font_destroy_nid_postfix) destroyFont;
    decltype(&hb_ft_face_create_cached_nid_postfix) cachedFace;
};

struct FreeTypeApi {
    decltype(&FT_Init_FreeType_nid_postfix) initialize;
    decltype(&FT_Done_FreeType_nid_postfix) doneLibrary;
    decltype(&FT_New_Memory_Face_nid_postfix) newFace;
    decltype(&FT_Done_Face_nid_postfix) doneFace;
    decltype(&FT_Set_Pixel_Sizes_nid_postfix) setPixelSizes;
};

struct Owner {
    unsigned destroyed = 0;
    const Api* api = nullptr;
    bool reenter = false;
};

static void APS5_VABI Destroy(void* opaque) {
    auto& owner = *static_cast<Owner*>(opaque);
    Require(owner.destroyed++ == 0);
    if (owner.reenter) {
        Owner nested;
        auto* face = owner.api->face(nullptr, &nested, Destroy);
        Require(face != nullptr && nested.destroyed == 1);
        owner.api->destroyFace(face);
    }
}

template <typename TCall>
static std::string Rejection(TCall&& call) {
    try { call(); }
    catch (const std::runtime_error& error) { return error.what(); }
    return {};
}

static bool NotImplemented(const std::string& message) {
    return message.ends_with(" not implemented");
}

static bool Faults(const std::string& message) {
    return message.find(" called with an input the console module faults on") != std::string::npos;
}

struct ReadOnlyFace {
    static constexpr std::size_t size = 65536;
    FreeType::GuestFaceRec* face = nullptr;

    explicit ReadOnlyFace(const FreeType::GuestFaceRec& source) {
        static_assert(sizeof(FreeType::GuestFaceRec) <= size);
#ifdef _WIN32
        void* memory = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(memory != nullptr);
#else
        void* memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(memory != MAP_FAILED);
#endif
        std::memcpy(memory, &source, sizeof(source));
        face = static_cast<FreeType::GuestFaceRec*>(memory);
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(memory, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyFace() {
#ifdef _WIN32
        Require(VirtualFree(face, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(face, size) == 0);
#endif
    }

    ReadOnlyFace(const ReadOnlyFace&) = delete;
    ReadOnlyFace& operator=(const ReadOnlyFace&) = delete;
};

struct GuardedBytes {
    static constexpr std::size_t size = 65536;
    std::uint8_t* memory = nullptr;

    GuardedBytes() {
#ifdef _WIN32
        memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous;
        Require(VirtualProtect(memory + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        void* mapping = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        memory = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(memory + size, size, PROT_NONE) == 0);
#endif
    }

    ~GuardedBytes() {
#ifdef _WIN32
        Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(memory, 2 * size) == 0);
#endif
    }

    std::uint8_t* Before(std::span<const std::uint8_t> bytes) const {
        auto* start = memory + size - bytes.size();
        std::memcpy(start, bytes.data(), bytes.size());
        return start;
    }

    GuardedBytes(const GuardedBytes&) = delete;
    GuardedBytes& operator=(const GuardedBytes&) = delete;
};

static void CheckData(hb_blob_t* blob, const char* expected, unsigned expectedLength) {
    unsigned length = 99;
    const auto* data = hb_blob_get_data(blob, &length);
    Require(length == expectedLength && hb_blob_get_length(blob) == expectedLength);
    Require(!length || std::memcmp(data, expected, length) == 0);
}

static void CheckBlobModes(const Api& api) {
    for (std::uint32_t mode = 0; mode != 4; ++mode) {
        std::array<char, 5> data{'a', '\0', 'c', '\xff', 'e'};
        const auto original = data;
        Owner owner{0, &api, true};
        auto* blob = api.blob(data.data(), data.size(), mode, &owner, Destroy);
        Require(blob != nullptr);
        CheckData(blob, original.data(), original.size());
        unsigned length = 0;
        const auto* borrowed = hb_blob_get_data(blob, &length);
        Require(length == data.size());
        if (mode == HB_MEMORY_MODE_DUPLICATE) {
            Require(owner.destroyed == 1 && borrowed != data.data());
        } else {
            Require(owner.destroyed == 0 && borrowed == data.data());
        }
        auto* retained = hb_blob_reference(blob);
        hb_blob_destroy(blob);
        Require(owner.destroyed == (mode == HB_MEMORY_MODE_DUPLICATE ? 1u : 0u));
        auto* writable = hb_blob_get_data_writable(retained, &length);
        Require(writable != nullptr && length == original.size());
        writable[2] = 'z';
        auto changed = original;
        changed[2] = 'z';
        CheckData(retained, changed.data(), changed.size());
        if (mode == HB_MEMORY_MODE_DUPLICATE || mode == HB_MEMORY_MODE_READONLY) Require(data == original);
        if (mode == HB_MEMORY_MODE_WRITABLE) Require(data[2] == 'z');
        hb_blob_make_immutable(retained);
        Require(hb_blob_get_data_writable(retained, &length) == nullptr && length == 0);
        hb_blob_destroy(retained);
        Require(owner.destroyed == 1);
    }
}

static void CheckBlobBoundaries(const Api& api) {
    char byte = 'x';
    for (const auto length : {0u, 1u << 31, std::numeric_limits<unsigned>::max()}) {
        for (std::uint32_t mode = 0; mode != 4; ++mode) {
            for (const auto* data : std::array<const char*, 2>{&byte, nullptr}) {
                Owner owner;
                auto* blob = api.blob(data, length, mode, &owner, Destroy);
                Require(blob != nullptr && hb_blob_get_length(blob) == 0 && owner.destroyed == 1);
                hb_blob_destroy(blob);
                Require(owner.destroyed == 1);
            }
        }
    }
    for (std::uint32_t mode = 0; mode != 4; ++mode) {
        auto* blob = api.blob(&byte, 1, mode, nullptr, nullptr);
        CheckData(blob, &byte, 1);
        hb_blob_destroy(blob);
    }
    Owner owner;
    for (const auto mode : {4u, std::numeric_limits<std::uint32_t>::max()}) {
        Require(NotImplemented(Rejection([&] { api.blob(&byte, 1, mode, &owner, Destroy); })) && owner.destroyed == 0);
    }
    Require(Faults(Rejection([&] { api.blob(nullptr, 1, HB_MEMORY_MODE_DUPLICATE, &owner, Destroy); })) && owner.destroyed == 0);
    for (std::uint32_t mode = HB_MEMORY_MODE_READONLY; mode != 4; ++mode) {
        Owner stored;
        auto* blob = api.blob(nullptr, 4, mode, &stored, Destroy);
        unsigned length = 0;
        Require(blob != hb_blob_get_empty() && hb_blob_get_data(blob, &length) == nullptr && length == 4);
        Require(hb_blob_get_length(blob) == 4 && stored.destroyed == 0);
        hb_blob_destroy(blob);
        Require(stored.destroyed == 1);
    }
}

static void CheckSubBlobLifetime(const Api& api) {
    std::array<char, 8> data{'s', 'u', 'b', '\0', 'b', 'l', 'o', 'b'};
    const auto original = data;
    Owner owner{0, &api, true};
    auto* parent = api.blob(data.data(), data.size(), HB_MEMORY_MODE_READONLY, &owner, Destroy);
    Require(parent != nullptr && owner.destroyed == 0);
    CheckData(parent, original.data(), original.size());

    auto* first = hb_blob_create_sub_blob(parent, 1, 4);
    auto* second = hb_blob_create_sub_blob(parent, 5, 10);
    Require(first != nullptr && second != nullptr && first != parent && second != parent && first != second);
    CheckData(first, original.data() + 1, 4);
    CheckData(second, original.data() + 5, 3);
    Require(owner.destroyed == 0);

    hb_blob_destroy(parent);
    Require(owner.destroyed == 0);
    CheckData(first, original.data() + 1, 4);
    CheckData(second, original.data() + 5, 3);

    hb_blob_destroy(first);
    Require(owner.destroyed == 0);
    CheckData(second, original.data() + 5, 3);

    hb_blob_destroy(second);
    Require(owner.destroyed == 1);
}

struct FaceState {
    const Api* api;
    hb_face_t* face = nullptr;
    Owner faceOwner;
    Owner tableOwner;
    std::array<char, 4> bytes{'t', '\0', 'b', 'l'};
    unsigned requests = 0;
    unsigned reentries = 0;
};

static hb_blob_t* APS5_VABI Table(hb_face_t* face, std::uint32_t tag, void* opaque) {
    auto& state = *static_cast<FaceState*>(opaque);
    Require(face == state.face && state.faceOwner.destroyed == 0);
    ++state.requests;
    if (tag == HB_TAG('T', 'E', 'S', 'T')) {
        auto* missing = hb_face_reference_table(face, HB_TAG('N', 'O', 'N', 'E'));
        Require(hb_blob_get_length(missing) == 0);
        hb_blob_destroy(missing);
        ++state.reentries;
        return state.api->blob(state.bytes.data(), state.bytes.size(), HB_MEMORY_MODE_READONLY, &state.tableOwner, Destroy);
    }
    return nullptr;
}

static void APS5_VABI DestroyTableFace(void* opaque) {
    auto& state = *static_cast<FaceState*>(opaque);
    Destroy(&state.faceOwner);
}

static void CheckFaceLifetime(const Api& api) {
    FaceState state{&api};
    state.faceOwner.api = &api;
    state.faceOwner.reenter = true;
    state.face = api.face(Table, &state, DestroyTableFace);
    Require(state.face != nullptr && state.faceOwner.destroyed == 0 && state.requests == 0);
    auto* table = hb_face_reference_table(state.face, HB_TAG('T', 'E', 'S', 'T'));
    Require(state.requests == 2 && state.reentries == 1);
    CheckData(table, state.bytes.data(), state.bytes.size());
    Require(state.tableOwner.destroyed == 0);
    auto* retained = hb_face_reference(state.face);
    auto* font = api.font(state.face);
    Require(font != nullptr);
    api.destroyFace(state.face);
    api.destroyFace(retained);
    Require(state.faceOwner.destroyed == 0);
    api.destroyFont(font);
    Require(state.faceOwner.destroyed == 1 && state.tableOwner.destroyed == 0);
    CheckData(table, state.bytes.data(), state.bytes.size());
    hb_blob_destroy(table);
    Require(state.tableOwner.destroyed == 1);
}

struct IsolatedFaceState {
    const Api* api;
    hb_face_t* face = nullptr;
    Owner faceOwner;
    std::array<Owner, 2> tableOwners;
    std::uint32_t expectedTag = 0;
    const char* payload = nullptr;
    unsigned payloadLength = 0;
    unsigned requests = 0;
};

static hb_blob_t* APS5_VABI IsolatedTable(hb_face_t* face, std::uint32_t tag, void* opaque) {
    auto& state = *static_cast<IsolatedFaceState*>(opaque);
    Require(face == state.face && state.faceOwner.destroyed == 0);
    Require(tag == state.expectedTag);
    Require(state.requests < state.tableOwners.size());
    auto& owner = state.tableOwners[state.requests++];
    return state.api->blob(state.payload, state.payloadLength, HB_MEMORY_MODE_READONLY, &owner, Destroy);
}

static void APS5_VABI DestroyIsolatedFace(void* opaque) {
    auto& state = *static_cast<IsolatedFaceState*>(opaque);
    Destroy(&state.faceOwner);
}

static void CheckFaceContextIsolation(const Api& api) {
    constexpr auto tag = HB_TAG('C', 'T', 'X', 'T');
    std::array<char, 4> payloadA{'a', '\0', '1', 'A'};
    std::array<char, 6> payloadB{'b', '\0', '2', 'B', '\xff', '!'};
    IsolatedFaceState stateA{&api, nullptr, {}, {}, tag, payloadA.data(), static_cast<unsigned>(payloadA.size())};
    IsolatedFaceState stateB{&api, nullptr, {}, {}, tag, payloadB.data(), static_cast<unsigned>(payloadB.size())};
    stateA.face = api.face(IsolatedTable, &stateA, DestroyIsolatedFace);
    stateB.face = api.face(IsolatedTable, &stateB, DestroyIsolatedFace);
    Require(stateA.face != nullptr && stateB.face != nullptr && stateA.face != stateB.face);
    Require(stateA.faceOwner.destroyed == 0 && stateB.faceOwner.destroyed == 0);
    Require(stateA.requests == 0 && stateB.requests == 0);

    auto* blobA1 = hb_face_reference_table(stateA.face, tag);
    Require(stateA.requests == 1 && stateB.requests == 0);
    CheckData(blobA1, payloadA.data(), payloadA.size());

    auto* blobB1 = hb_face_reference_table(stateB.face, tag);
    Require(stateA.requests == 1 && stateB.requests == 1);
    CheckData(blobB1, payloadB.data(), payloadB.size());

    auto* blobA2 = hb_face_reference_table(stateA.face, tag);
    Require(stateA.requests == 2 && stateB.requests == 1);
    CheckData(blobA2, payloadA.data(), payloadA.size());
    Require(blobA1 != blobB1 && blobA2 != blobB1);

    hb_blob_destroy(blobA2);
    Require(stateA.tableOwners[1].destroyed == 1);
    Require(stateA.tableOwners[0].destroyed == 0 && stateB.tableOwners[0].destroyed == 0);

    api.destroyFace(stateA.face);
    Require(stateA.faceOwner.destroyed == 1 && stateB.faceOwner.destroyed == 0);
    Require(stateA.tableOwners[0].destroyed == 0 && stateB.tableOwners[0].destroyed == 0);
    CheckData(blobA1, payloadA.data(), payloadA.size());

    auto* blobB2 = hb_face_reference_table(stateB.face, tag);
    Require(stateA.requests == 2 && stateB.requests == 2);
    CheckData(blobB2, payloadB.data(), payloadB.size());
    CheckData(blobB1, payloadB.data(), payloadB.size());
    CheckData(blobA1, payloadA.data(), payloadA.size());

    hb_blob_destroy(blobA1);
    Require(stateA.tableOwners[0].destroyed == 1);
    Require(stateB.tableOwners[0].destroyed == 0 && stateB.tableOwners[1].destroyed == 0);

    hb_blob_destroy(blobB1);
    Require(stateB.tableOwners[0].destroyed == 1 && stateB.tableOwners[1].destroyed == 0);
    Require(stateB.faceOwner.destroyed == 0);

    api.destroyFace(stateB.face);
    Require(stateB.faceOwner.destroyed == 1 && stateB.tableOwners[1].destroyed == 0);
    CheckData(blobB2, payloadB.data(), payloadB.size());

    hb_blob_destroy(blobB2);
    Require(stateB.tableOwners[1].destroyed == 1);
}

static void CheckEmptyFaces(const Api& api) {
    Owner owner;
    auto* empty = api.face(nullptr, &owner, Destroy);
    Require(empty != nullptr && hb_face_get_glyph_count(empty) == 0 && owner.destroyed == 1);
    api.destroyFace(empty);
    Require(owner.destroyed == 1);
    empty = api.face(nullptr, nullptr, nullptr);
    Require(empty != nullptr && hb_face_get_glyph_count(empty) == 0);
    api.destroyFace(empty);
    FaceState state{&api};
    state.face = api.face(Table, &state, nullptr);
    auto* table = hb_face_reference_table(state.face, HB_TAG('N', 'O', 'N', 'E'));
    Require(hb_blob_get_length(table) == 0 && state.requests == 1);
    hb_blob_destroy(table);
    api.destroyFace(state.face);
    Require(state.faceOwner.destroyed == 0);
    api.destroyFace(nullptr);
}

struct FaceGenericState {
    FreeType::GuestFaceRec* face;
    unsigned calls = 0;
};

static void APS5_VABI FinalizeGuestGeneric(void* object) {
    auto* face = static_cast<FreeType::GuestFaceRec*>(object);
    auto& state = *static_cast<FaceGenericState*>(face->generic.data);
    Require(face == state.face && state.calls++ == 0);
}

static std::uint64_t APS5_VABI ReadNothing(FreeType::GuestStreamRec*, std::uint64_t, std::uint8_t*, std::uint64_t) {
    return 0;
}

static void CheckCachedFace(const Api& api, const FreeTypeApi& ft) {
    constexpr auto tag = HB_TAG('T', 'E', 'S', 'T');
    const auto payload = FontFixture::Words({0, 0x1234, 0xFEFF});
    const auto bytes = FontFixture::BuildFont(3, {{"TEST", payload}});
    FreeType::GuestLibrary* library = nullptr;
    Require(ft.initialize(&library) == 0);
    FreeType::GuestFaceRec* first = nullptr;
    FreeType::GuestFaceRec* second = nullptr;
    Require(ft.newFace(library, bytes.data(), bytes.size(), 0, &first) == 0);
    Require(ft.newFace(library, bytes.data(), bytes.size(), 0, &second) == 0);

    FaceGenericState previous{first};
    first->generic = {&previous, FinalizeGuestGeneric};
    auto* cached = api.cachedFace(first);
    Require(cached && previous.calls == 1 && first->generic.data == cached);
    auto* retained = api.cachedFace(first);
    Require(retained == cached && previous.calls == 1);
    Require(ft.setPixelSizes(first, 0, 16) == 0 && first->size->metrics.y_ppem == 16);
    auto* other = api.cachedFace(second);
    Require(other && other != cached && second->generic.data == other);
    auto copy = *first;
    copy.stream = nullptr;
    Require(NotImplemented(Rejection([&] { api.cachedFace(&copy); })) && copy.generic.data == cached);
    const ReadOnlyFace readOnlyCopy(copy);
    Require(NotImplemented(Rejection([&] { api.cachedFace(readOnlyCopy.face); })));
    FreeType::GuestStreamRec stream{};
    FreeType::GuestFaceRec foreign{};
    foreign.stream = &stream;
    Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })) && !foreign.generic.data);
    const ReadOnlyFace readOnlyForeign(foreign);
    Require(Faults(Rejection([&] { api.cachedFace(readOnlyForeign.face); })));
    auto* const unreadable = reinterpret_cast<std::uint8_t*>(std::uintptr_t{0x10});
    foreign.stream = unreadable;
    Require(Faults(Rejection([&] { api.cachedFace(&foreign); })));
    foreign.stream = &stream;
    stream.base = unreadable;
    for (const std::uint64_t size : {std::uint64_t{3}, std::uint64_t{1} << 31, std::uint64_t{1} << 32}) {
        stream.size = size;
        Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })));
    }
    stream.size = 4;
    Require(Faults(Rejection([&] { api.cachedFace(&foreign); })));
    std::array<std::uint8_t, 4> data{};
    stream.base = data.data();
    Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })));
    const GuardedBytes guarded;
    constexpr std::array<std::array<std::uint8_t, 4>, 4> singleFontTags{{{0, 1, 0, 0}, {'O', 'T', 'T', 'O'}, {'t', 'r', 'u', 'e'}, {'t', 'y', 'p', '1'}}};
    for (const auto& sfnt : singleFontTags) {
        stream.base = guarded.Before(sfnt);
        stream.size = 12;
        Require(Faults(Rejection([&] { api.cachedFace(&foreign); })));
        stream.size = 11;
        Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })));
        const std::array<std::uint8_t, 6> counted{sfnt[0], sfnt[1], sfnt[2], sfnt[3], 0, 0};
        stream.base = guarded.Before(counted);
        stream.size = 12;
        Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })));
    }
    stream.base = guarded.Before(std::array<std::uint8_t, 4>{'T', 'E', 'S', 'T'});
    Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })));
    stream.base = unreadable;
    stream.read = ReadNothing;
    Require(NotImplemented(Rejection([&] { api.cachedFace(&foreign); })) && !foreign.generic.data);

    FT_Library nativeLibrary = nullptr;
    FT_Face nativeFace = nullptr;
    Require(FT_Init_FreeType(&nativeLibrary) == 0);
    Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), bytes.size(), 0, &nativeFace) == 0);
    auto* native = hb_ft_face_create_cached(nativeFace);
    Require(hb_face_get_upem(retained) == hb_face_get_upem(native));
    Require(hb_face_get_index(retained) == hb_face_get_index(native));
    Require(hb_face_get_glyph_count(retained) == 3 && hb_face_get_glyph_count(native) == 3);
    auto* table = hb_face_reference_table(retained, tag);
    auto* nativeTable = hb_face_reference_table(native, tag);
    CheckData(table, reinterpret_cast<const char*>(payload.data()), payload.size());
    CheckData(nativeTable, reinterpret_cast<const char*>(payload.data()), payload.size());
    hb_blob_destroy(table);
    hb_blob_destroy(nativeTable);
    hb_face_destroy(native);
    Require(FT_Done_Face(nativeFace) == 0 && FT_Done_FreeType(nativeLibrary) == 0);

    hb_user_data_key_t key{};
    Owner firstOwner;
    Owner secondOwner;
    const auto destroy = [](void* object) { Destroy(object); };
    Require(hb_face_set_user_data(cached, &key, &firstOwner, destroy, false));
    Require(hb_face_set_user_data(other, &key, &secondOwner, destroy, false));
    api.destroyFace(cached);
    Require(hb_face_get_user_data(retained, &key) == &firstOwner);
    api.destroyFace(retained);
    api.destroyFace(other);
    Require(firstOwner.destroyed == 0 && secondOwner.destroyed == 0);
    auto* again = api.cachedFace(first);
    Require(again == cached && hb_face_get_user_data(again, &key) == &firstOwner);
    api.destroyFace(again);
    Require(ft.doneFace(first) == 0 && previous.calls == 1 && firstOwner.destroyed == 1);
    Require(secondOwner.destroyed == 0);
    Require(ft.doneLibrary(library) == 0 && secondOwner.destroyed == 1);

    FreeType::GuestFaceRec empty{};
    Require(Faults(Rejection([&] { api.cachedFace(nullptr); })));
    Require(Faults(Rejection([&] { api.cachedFace(&empty); })));

    auto keepsErrno = [](auto&& call) {
        errno = 71;
        auto message = Rejection(call);
        Require(errno == 71);
        return message;
    };
    Require(Faults(keepsErrno([&] { api.cachedFace(reinterpret_cast<FreeType::GuestFaceRec*>(std::uintptr_t{0x10})); })));
    FreeType::GuestFaceRec badOwner{};
    badOwner.internal = reinterpret_cast<void*>(std::uintptr_t{0x10});
    Require(Faults(keepsErrno([&] { api.cachedFace(&badOwner); })));
}

static auto OpenModule(const std::filesystem::path& path) {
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

int main(int argc, char** argv) try {
    Require(argc == 4);
    const bool patched = std::strcmp(argv[3], "patched") == 0;
    Require(patched || std::strcmp(argv[3], "unpatched") == 0);
    auto module = OpenModule(ArgumentPath(argv, 1));
    auto freeType = OpenModule(ArgumentPath(argv, 2));
    Api api{
        Import<decltype(Api::blob)>(module, patched ? "hj1KIIN5D54" : "hb_blob_create_nid_postfix"),
        Import<decltype(Api::face)>(module, patched ? "l7GEYs5PMVU" : "hb_face_create_for_tables_nid_postfix"),
        Import<decltype(Api::destroyFace)>(module, patched ? "ULNHQXciJ3s" : "hb_face_destroy_nid_postfix"),
        Import<decltype(Api::font)>(module, patched ? "FVhYusaWqA4" : "hb_font_create_nid_postfix"),
        Import<decltype(Api::destroyFont)>(module, patched ? "-8t2aEtFws4" : "hb_font_destroy_nid_postfix"),
        Import<decltype(Api::cachedFace)>(module, patched ? "RTxFQhlbF+U" : "hb_ft_face_create_cached_nid_postfix")};
    FreeTypeApi ft{
        Import<decltype(FreeTypeApi::initialize)>(freeType, patched ? "GNsiLzm4SH8" : "FT_Init_FreeType_nid_postfix"),
        Import<decltype(FreeTypeApi::doneLibrary)>(freeType, patched ? "dH02CpEEcYk" : "FT_Done_FreeType_nid_postfix"),
        Import<decltype(FreeTypeApi::newFace)>(freeType, patched ? "40Wa2neSLM0" : "FT_New_Memory_Face_nid_postfix"),
        Import<decltype(FreeTypeApi::doneFace)>(freeType, patched ? "OgFczHko0w8" : "FT_Done_Face_nid_postfix"),
        Import<decltype(FreeTypeApi::setPixelSizes)>(freeType, patched ? "lJxMIwj81SQ" : "FT_Set_Pixel_Sizes_nid_postfix")};
    CheckBlobModes(api);
    CheckBlobBoundaries(api);
    CheckSubBlobLifetime(api);
    CheckFaceLifetime(api);
    CheckFaceContextIsolation(api);
    CheckEmptyFaces(api);
    CheckCachedFace(api, ft);
#ifdef _WIN32
    Require(FreeLibrary(freeType) != 0);
    Require(FreeLibrary(module) != 0);
#else
    Require(dlclose(freeType) == 0);
    Require(dlclose(module) == 0);
#endif
    std::puts("HarfBuzz lifecycle checks passed");
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
