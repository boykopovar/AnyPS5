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
        std::fprintf(stderr, "rendering accessor check failed at line %u\n", location.line());
        std::abort();
    }
}

struct alignas(16) Guest {
    unsigned char bytes[256] {};
    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(T)); }
};

void TestScrollbarModes() {
    Guest view;
    view.Set<std::uint8_t>(144, 1);
    view.Set<std::uint8_t>(145, 2);
    std::uint8_t horizontal = 9, vertical = 9;
    _ZNK7WebCore10ScrollView14scrollbarModesERNS_13ScrollbarModeES2_(&view, &horizontal, &vertical);
    Require(horizontal == 1 && vertical == 2);
    view.Set<void*>(40, &view);
    _ZNK7WebCore10ScrollView14scrollbarModesERNS_13ScrollbarModeES2_(&view, &horizontal, &vertical);
    Require(horizontal == 0 && vertical == 0);
}

void TestWidget() {
    Guest widget, impl, parent;
    widget.Set<int>(48, -3);
    widget.Set<int>(52, 4);
    widget.Set<int>(56, 640);
    widget.Set<int>(60, 480);
    const NKWebKit::FieldAccess::IntRect rect = _ZNK7WebCore6Widget9frameRectEv(&widget);
    Require(rect.location.x == -3 && rect.location.y == 4 && rect.size.width == 640 && rect.size.height == 480);
    Require(_ZNK7WebCore6Widget6parentEv(&widget) == nullptr);
    widget.Set<void*>(32, &impl);
    impl.Set<void*>(8, &parent);
    Require(_ZNK7WebCore6Widget6parentEv(&widget) == &parent);
}

void TestTextNode() {
    Guest renderer, node;
    renderer.Set<void*>(16, &node);
    Require(_ZNK7WebCore10RenderText8textNodeEv(&renderer) == &node);
    renderer.Set<std::uint8_t>(49, 0x02);
    Require(_ZNK7WebCore10RenderText8textNodeEv(&renderer) == nullptr);
    renderer.Set<std::uint8_t>(49, 0xfd);
    Require(_ZNK7WebCore10RenderText8textNodeEv(&renderer) == &node);
}

void TestHitTestNodes() {
    Guest result, text, element;
    Require(_ZNK7WebCore13HitTestResult10targetNodeEv(&result) == nullptr);
    Require(_ZNK7WebCore13HitTestResult21innerNonSharedElementEv(&result) == nullptr);

    result.Set<void*>(72, &text);
    result.Set<void*>(80, &text);
    text.Set<void*>(0x20, &element);
    Require(_ZNK7WebCore13HitTestResult21innerNonSharedElementEv(&result) == nullptr);
    Require(_ZNK7WebCore13HitTestResult10targetNodeEv(&result) == &text);

    element.Set<std::uint32_t>(0x1c, 1u << 3);
    Require(_ZNK7WebCore13HitTestResult21innerNonSharedElementEv(&result) == &element);
    Require(_ZNK7WebCore13HitTestResult10targetNodeEv(&result) == &text);
    element.Set<std::uint32_t>(0x1c, (1u << 3) | (1u << 10));
    Require(_ZNK7WebCore13HitTestResult10targetNodeEv(&result) == &element);
    text.Set<std::uint32_t>(0x1c, 1u << 10);
    Require(_ZNK7WebCore13HitTestResult10targetNodeEv(&result) == &text);

    result.Set<void*>(80, &element);
    Require(_ZNK7WebCore13HitTestResult21innerNonSharedElementEv(&result) == &element);
}

}

int main() {
    TestScrollbarModes();
    TestWidget();
    TestTextNode();
    TestHitTestNodes();
    std::puts("rendering accessors: ok");
    return 0;
}
