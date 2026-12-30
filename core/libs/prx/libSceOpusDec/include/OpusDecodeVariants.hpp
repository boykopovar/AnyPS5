#ifndef CORE_LIBS_PRX_LIBSCEOPUSDEC_INCLUDE_OPUSDECODEVARIANTS_HPP
#define CORE_LIBS_PRX_LIBSCEOPUSDEC_INCLUDE_OPUSDECODEVARIANTS_HPP

#include <cstdint>

namespace {

constexpr int OpusDefaultDecodePriority = 40;

inline int OpusCheckVariant(std::uint32_t errorBase, const void* state, const std::uint8_t* data, int bytes, const void* pcm, int capacity, int priority) {
    const auto error = [errorBase](std::uint32_t offset) { return static_cast<int>(errorBase + offset); };
    if (!state) return error(0);
    if (bytes != 0 && !data) return error(6);
    if (bytes < 0) return error(7);
    if (!pcm) return error(8);
    if (capacity < 0) return error(9);
    if (priority < 20 || priority > 100) return error(10);
    return 0;
}

template <typename TLibrary>
int OpusDecodeVariant(TLibrary& library, std::uint32_t errorBase, void* state, const std::uint8_t* data, int bytes, void* pcm,
                      int capacity, int priority, bool asFloat) {
    if (const int check = OpusCheckVariant(errorBase, state, data, bytes, pcm, capacity, priority)) return check;
    if (asFloat) return library.Decode(state, data, bytes, static_cast<float*>(pcm), capacity);
    return library.Decode(state, data, bytes, static_cast<std::int16_t*>(pcm), capacity);
}

} // namespace

#endif
