#include "prx/libcairo/include/FontFace.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libfontconfig/libfontconfig.hpp"

#include <CairoBackend.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <functional>
#include <mutex>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

extern "C" {
extern const cairo_font_face_t _cairo_font_face_nil;
extern const cairo_font_face_t _cairo_font_face_nil_file_not_found;
}

namespace {

constexpr int kSuccess = 0;
constexpr int kNoMemory = 1;
constexpr int kFileNotFound = 18;

}

struct CairoFontFaceState {
    struct UserDataSlot {
        const CairoUserDataKey* key{};
        void* data{};
        CairoDestroyFunc destroy{};
    };
    std::atomic<unsigned> references{1};
    bool immortal{};
    bool finalizing{};
    int status{kSuccess};
    std::size_t keyHash{};
    CairoFtFontFaceKey key{};
    FcPattern* pattern{};
    cairo_font_face_t* backend{};
    std::vector<UserDataSlot> userData;
};

namespace {

std::size_t MixHash(std::size_t seed, std::uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccduLL;
    value ^= value >> 33;
    return seed ^ (static_cast<std::size_t>(value) + 0x9e3779b97f4a7c15uLL + (seed << 6) + (seed >> 2));
}

std::size_t HashKey(const CairoFtFontFaceKey& key) {
    std::size_t h = MixHash(0, static_cast<std::uint64_t>(key.fromFace));
    h = MixHash(h, reinterpret_cast<std::uintptr_t>(key.face));
    if (!key.filename.empty()) h = MixHash(h, std::hash<std::string_view>{}(key.filename));
    h = MixHash(h, static_cast<std::uint64_t>(key.id));
    const std::uint64_t flags = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.loadFlags)) << 32) |
                                static_cast<std::uint32_t>(key.synthFlags);
    h = MixHash(h, flags);
    const std::uint64_t options = (static_cast<std::uint64_t>(static_cast<std::uint16_t>(key.antialias)) << 48) |
                                  (static_cast<std::uint64_t>(static_cast<std::uint16_t>(key.subpixelOrder)) << 32) |
                                  (static_cast<std::uint64_t>(static_cast<std::uint16_t>(key.lcdFilter)) << 16) |
                                  static_cast<std::uint16_t>(key.hintStyle);
    h = MixHash(h, options);
    if (key.variations) h = MixHash(h, std::hash<std::string_view>{}(*key.variations) ^ 1uLL);
    return h;
}

class FontFaceCache {
public:
    CairoFontFaceState* Find(const CairoFtFontFaceKey& key, std::size_t hash) const {
        if (slots_.empty()) return nullptr;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = hash & mask;
        while (auto* entry = slots_[index]) {
            if (entry->keyHash == hash && entry->key == key) return entry;
            index = (index + 1) & mask;
        }
        return nullptr;
    }

    void Insert(CairoFontFaceState* state) {
        if ((count_ + 1) * 10 > slots_.size() * 7) Rehash(slots_.empty() ? 32 : slots_.size() * 2);
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = state->keyHash & mask;
        while (slots_[index] != nullptr) index = (index + 1) & mask;
        slots_[index] = state;
        ++count_;
    }

    void Erase(CairoFontFaceState* state) {
        if (slots_.empty()) return;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = state->keyHash & mask;
        while (slots_[index] != nullptr && slots_[index] != state) index = (index + 1) & mask;
        if (slots_[index] != state) return;
        std::size_t hole = index;
        while (true) {
            index = (index + 1) & mask;
            auto* candidate = slots_[index];
            if (!candidate) {
                slots_[hole] = nullptr;
                --count_;
                return;
            }
            const std::size_t ideal = candidate->keyHash & mask;
            if (((hole - ideal) & mask) < ((index - ideal) & mask)) {
                slots_[hole] = candidate;
                hole = index;
            }
        }
    }

private:
    void Rehash(std::size_t newCap) {
        std::vector<CairoFontFaceState*> next(newCap, nullptr);
        const std::size_t mask = newCap - 1;
        for (auto* entry : slots_) {
            if (!entry) continue;
            std::size_t index = entry->keyHash & mask;
            while (next[index] != nullptr) index = (index + 1) & mask;
            next[index] = entry;
        }
        slots_ = std::move(next);
    }

    std::vector<CairoFontFaceState*> slots_;
    std::size_t count_ = 0;
};

std::mutex& CacheMutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}

FontFaceCache& Cache() {
    static auto* cache = new FontFaceCache;
    return *cache;
}

CairoFontFaceState* State(CairoFontFace* face) {
    return reinterpret_cast<CairoFontFaceState*>(face);
}

CairoFontFace* Handle(CairoFontFaceState* state) {
    return reinterpret_cast<CairoFontFace*>(state);
}

std::mutex& BackendMutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}

const cairo_user_data_key_t backendKey{};

void Finalize(CairoFontFaceState* state) {
    if (state->pattern) FcPatternDestroy_nid_postfix(state->pattern);
    for (std::size_t slot = state->userData.size(); slot-- > 0;) {
        const auto& entry = state->userData[slot];
        if (entry.data && entry.destroy) entry.destroy(entry.data);
    }
    delete state;
}

void FinalizeBackend(void* data) {
    auto* state = static_cast<CairoFontFaceState*>(data);
    state->finalizing = true;
    Finalize(state);
}

}

CairoFontFace* CairoFontFaceFromBackend_nid_no_patch(cairo_font_face_t* face) {
    if (!face) return nullptr;
    if (face == &_cairo_font_face_nil) return CairoFontFaceNilNoMemory();
    if (face == &_cairo_font_face_nil_file_not_found) return CairoFontFaceNilFileNotFound();
    std::lock_guard lock(BackendMutex());
    if (aps5_cairo_font_face_get_reference_count(face) == 0) {
        static auto* faces = new std::vector<std::pair<cairo_font_face_t*, CairoFontFaceState*>>;
        const auto slot = std::lower_bound(faces->begin(), faces->end(), face,
            [](const auto& entry, cairo_font_face_t* target) { return entry.first < target; });
        if (slot != faces->end() && slot->first == face) return Handle(slot->second);
        auto* state = new CairoFontFaceState{.immortal = true, .status = aps5_cairo_font_face_status(face), .backend = face};
        try {
            faces->emplace(slot, face, state);
        } catch (...) {
            delete state;
            throw;
        }
        return Handle(state);
    }
    if (auto* found = aps5_cairo_font_face_get_user_data(face, &backendKey))
        return Handle(static_cast<CairoFontFaceState*>(found));
    auto* state = new CairoFontFaceState{.backend = face};
    if (aps5_cairo_font_face_set_user_data(face, &backendKey, state, FinalizeBackend) != CAIRO_STATUS_SUCCESS) {
        delete state;
        throw std::bad_alloc();
    }
    return Handle(state);
}

cairo_font_face_t* CairoFontFaceBackend_nid_no_patch(CairoFontFace* face, const char* function) {
    if (!face) return nullptr;
    auto* backend = State(face)->backend;
    if (!backend) NotImplemented_nid_no_patch(function);
    return backend;
}

CairoFontFace* CairoFontFaceNilNoMemory() {
    static CairoFontFaceState nil{.immortal = true, .status = kNoMemory,
        .backend = const_cast<cairo_font_face_t*>(&_cairo_font_face_nil)};
    return Handle(&nil);
}

CairoFontFace* CairoFontFaceNilFileNotFound() {
    static CairoFontFaceState nil{.immortal = true, .status = kFileNotFound,
        .backend = const_cast<cairo_font_face_t*>(&_cairo_font_face_nil_file_not_found)};
    return Handle(&nil);
}

CairoFontFace* CairoFtFontFaceFind(const CairoFtFontFaceKey& key) {
    const std::size_t hash = HashKey(key);
    std::lock_guard lock(CacheMutex());
    auto& cache = Cache();
    if (auto* found = cache.Find(key, hash)) {
        found->references.fetch_add(1, std::memory_order_relaxed);
        return Handle(found);
    }
    auto* state = new (std::nothrow) CairoFontFaceState;
    if (!state) return CairoFontFaceNilNoMemory();
    try {
        state->keyHash = hash;
        state->key = key;
        cache.Insert(state);
    } catch (const std::bad_alloc&) {
        delete state;
        return CairoFontFaceNilNoMemory();
    }
    return Handle(state);
}

CairoFontFace* CairoFtFontFaceForPattern(FcPattern* duplicate) {
    auto* state = new (std::nothrow) CairoFontFaceState;
    if (!state) {
        FcPatternDestroy_nid_postfix(duplicate);
        return CairoFontFaceNilNoMemory();
    }
    state->pattern = duplicate;
    return Handle(state);
}

extern "C" {

CairoFontFace* APS5_VABI cairo_ft_font_face_create_for_ft_face(FreeType::GuestFaceRec* face, int loadFlags) {
    if (!face) NotImplemented_nid_no_patch(__func__);
    std::int64_t faceIndex{};
    const bool readable = GuestCopyIn_nid_no_patch(&faceIndex, &face->face_index, sizeof(faceIndex));
    if (!readable) NotImplemented_nid_no_patch(__func__);
    CairoFtFontFaceKey key;
    key.fromFace = true;
    key.face = face;
    key.id = faceIndex;
    key.loadFlags = loadFlags;
    return CairoFtFontFaceFind(key);
}

CairoFontFace* APS5_VABI cairo_font_face_reference(CairoFontFace* fontFace) {
    if (fontFace && State(fontFace)->backend) {
        if (State(fontFace)->finalizing) NotImplemented_nid_no_patch(__func__);
        aps5_cairo_font_face_reference(State(fontFace)->backend);
        return fontFace;
    }
    if (fontFace && !State(fontFace)->immortal)
        State(fontFace)->references.fetch_add(1, std::memory_order_relaxed);
    return fontFace;
}

void APS5_VABI cairo_font_face_destroy(CairoFontFace* fontFace) {
    if (!fontFace || State(fontFace)->immortal) return;
    auto* state = State(fontFace);
    if (state->backend) {
        if (state->finalizing) NotImplemented_nid_no_patch(__func__);
        aps5_cairo_font_face_destroy(state->backend);
        return;
    }
    if (state->pattern) {
        if (state->references.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
        if (state->finalizing) NotImplemented_nid_no_patch(__func__);
        state->finalizing = true;
        Finalize(state);
        return;
    }
    auto count = state->references.load(std::memory_order_acquire);
    while (count > 1) {
        if (state->references.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel, std::memory_order_acquire))
            return;
    }
    {
        std::lock_guard lock(CacheMutex());
        count = state->references.load(std::memory_order_acquire);
        while (count != 1 && !state->references.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel)) {}
        if (count != 1) return;
        if (state->finalizing) NotImplemented_nid_no_patch(__func__);
        state->finalizing = true;
        Cache().Erase(state);
    }
    Finalize(state);
}

void* APS5_VABI cairo_font_face_get_user_data(CairoFontFace* fontFace, const CairoUserDataKey* key) {
    if (!fontFace) NotImplemented_nid_no_patch(__func__);
    for (const auto& slot : State(fontFace)->userData)
        if (slot.key == key) return slot.data;
    return nullptr;
}

int APS5_VABI cairo_font_face_set_user_data(CairoFontFace* fontFace, const CairoUserDataKey* key,
                                            void* data, CairoDestroyFunc destroy) {
    if (!fontFace) NotImplemented_nid_no_patch(__func__);
    auto* state = State(fontFace);
    if (state->immortal) return state->status;
    if (state->finalizing) NotImplemented_nid_no_patch(__func__);
    const CairoFontFaceState::UserDataSlot replacement =
        data ? CairoFontFaceState::UserDataSlot{key, data, destroy} : CairoFontFaceState::UserDataSlot{};
    std::size_t selected = state->userData.size();
    for (std::size_t slot = 0; slot < state->userData.size(); ++slot) {
        if (state->userData[slot].key == key) {
            const auto previous = state->userData[slot];
            if (previous.destroy && previous.data) previous.destroy(previous.data);
            selected = slot;
            break;
        }
        if (data && !state->userData[slot].data) selected = slot;
    }
    if (selected < state->userData.size()) {
        state->userData[selected] = replacement;
        return kSuccess;
    }
    if (!data) return kSuccess;
    try {
        state->userData.push_back(replacement);
    } catch (const std::bad_alloc&) {
        return kNoMemory;
    }
    return kSuccess;
}

}
