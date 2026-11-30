#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "frame accessor check failed at line %u\n", location.line());
        std::abort();
    }
}

struct alignas(16) Guest {
    unsigned char bytes[512] {};
    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(T)); }
};

void TestOpener() {
    Guest loader, impl, opener;
    Require(_ZN7WebCore11FrameLoader6openerEv(&loader) == nullptr);
    loader.Set<void*>(296, &impl);
    Require(_ZN7WebCore11FrameLoader6openerEv(&loader) == nullptr);
    impl.Set<void*>(8, &opener);
    Require(_ZN7WebCore11FrameLoader6openerEv(&loader) == &opener);
}

void TestResourceLoaderFrameLoader() {
    Guest resourceLoader, frame, frameLoader;
    Require(_ZNK7WebCore14ResourceLoader11frameLoaderEv(&resourceLoader) == nullptr);
    resourceLoader.Set<void*>(32, &frame);
    frame.Set<void*>(160, &frameLoader);
    Require(_ZNK7WebCore14ResourceLoader11frameLoaderEv(&resourceLoader) == &frameLoader);
}

void TestFrameTreeParent() {
    Guest tree, impl, parent;
    Require(_ZNK7WebCore9FrameTree6parentEv(&tree) == nullptr);
    tree.Set<void*>(8, &impl);
    impl.Set<void*>(8, &parent);
    Require(_ZNK7WebCore9FrameTree6parentEv(&tree) == &parent);
    bool threw = false;
    try {
        _ZNK7WebCore9FrameTree6parentEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

}

int main() {
    TestOpener();
    TestResourceLoaderFrameLoader();
    TestFrameTreeParent();
    std::puts("frame accessors: ok");
    return 0;
}
