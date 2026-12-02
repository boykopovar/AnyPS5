#include "prx/libSceNKWebKit/include/MediaExports.hpp"

#include <stdexcept>

namespace {

bool Rejects(const WebCore::MediaSample* receiver, void** result) {
    try {
        _ZNK7WebCore11MediaSample16getRGBAImageDataEv(result, receiver);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

int main() {
    alignas(void*) unsigned char storage[sizeof(void*)]{};
    const auto* receiver = reinterpret_cast<const WebCore::MediaSample*>(storage);
    void* image = storage;
    if (_ZNK7WebCore11MediaSample16getRGBAImageDataEv(&image, receiver) != &image || image)
        return 1;
    image = storage;
    if (!Rejects(nullptr, &image) || image != storage || !Rejects(receiver, nullptr))
        return 2;
}
