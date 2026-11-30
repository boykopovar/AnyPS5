#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdlib>

int main() {
    const std::uint64_t sampleStorage = ~std::uint64_t(0);
    const auto* sample = reinterpret_cast<const WebCore::MediaSample*>(&sampleStorage);
    if (_ZNK7WebCore11MediaSample16videoPixelFormatEv(sample) != 0) return EXIT_FAILURE;
    if (_ZNK7WebCore11MediaSample13videoRotationEv(sample) != WebCore::MediaSampleVideoRotation::None) return EXIT_FAILURE;
    if (_ZNK7WebCore11MediaSample13videoMirroredEv(sample)) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
