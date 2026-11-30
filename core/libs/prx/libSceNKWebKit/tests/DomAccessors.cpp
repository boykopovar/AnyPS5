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
        std::fprintf(stderr, "DOM accessor check failed at line %u\n", location.line());
        std::abort();
    }
}

struct alignas(16) Guest {
    unsigned char bytes[1024] {};
    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(T)); }
    template<typename T> T Get(std::size_t offset) const { T value; std::memcpy(&value, bytes + offset, sizeof(T)); return value; }
};

struct alignas(16) HashTableStorage {
    unsigned metadata[4] {};
    unsigned char buckets[64] {};
    void* Table() { return buckets; }
};

void TestImportRuleHref() {
    Guest rule, importRule, href;
    rule.Set<void*>(24, &importRule);
    importRule.Set<void*>(32, &href);
    href.Set<std::uint32_t>(0, 2);
    void* result = nullptr;
    Require(_ZNK7WebCore13CSSImportRule4hrefEv(&result, &rule) == &result);
    Require(result == &href);
    Require(href.Get<std::uint32_t>(0) == 4);
    importRule.Set<void*>(32, nullptr);
    _ZNK7WebCore13CSSImportRule4hrefEv(&result, &rule);
    Require(result == nullptr);
}

void TestElementRareData() {
    Guest element, rareData, shadowRoot, before, after;
    Require(_ZNK7WebCore7Element10shadowRootEv(&element) == nullptr);
    Require(_ZNK7WebCore7Element19beforePseudoElementEv(&element) == nullptr);
    Require(_ZNK7WebCore7Element18afterPseudoElementEv(&element) == nullptr);
    element.Set<std::uint64_t>(72, std::uint64_t{0xabcd} << 48);
    Require(_ZNK7WebCore7Element10shadowRootEv(&element) == nullptr);

    element.Set<std::uint64_t>(72, (std::uint64_t{0xabcd} << 48) | reinterpret_cast<std::uint64_t>(&rareData));
    rareData.Set<void*>(64, &shadowRoot);
    rareData.Set<void*>(120, &before);
    rareData.Set<void*>(128, &after);
    Require(_ZNK7WebCore7Element10shadowRootEv(&element) == &shadowRoot);
    Require(_ZNK7WebCore7Element19beforePseudoElementEv(&element) == &before);
    Require(_ZNK7WebCore7Element18afterPseudoElementEv(&element) == &after);
}

void TestLists() {
    void* items[3] = {&items[0], &items[1], &items[2]};
    Guest files, nodes;
    files.Set<void*>(16, items);
    files.Set<std::uint32_t>(16 + 12, 3);
    nodes.Set<void*>(24, items);
    nodes.Set<std::uint32_t>(24 + 12, 2);
    for (unsigned i = 0; i < 3; ++i) Require(_ZNK7WebCore8FileList4itemEj(&files, i) == items[i]);
    Require(_ZNK7WebCore8FileList4itemEj(&files, 3) == nullptr);
    Require(_ZNK7WebCore8FileList4itemEj(&files, 0xffffffffu) == nullptr);
    Require(_ZNK7WebCore14StaticNodeList4itemEj(&nodes, 1) == items[1]);
    Require(_ZNK7WebCore14StaticNodeList4itemEj(&nodes, 2) == nullptr);
}

void TestFormAndOrigin() {
    Guest element, impl, form;
    Require(_ZNK7WebCore21FormAssociatedElement4formEv(&element) == nullptr);
    element.Set<void*>(16, &impl);
    Require(_ZNK7WebCore21FormAssociatedElement4formEv(&element) == nullptr);
    impl.Set<void*>(8, &form);
    Require(_ZNK7WebCore21FormAssociatedElement4formEv(&element) == &form);

    Guest context, policy, origin;
    Require(_ZNK7WebCore15SecurityContext14securityOriginEv(&context) == nullptr);
    context.Set<void*>(8, &policy);
    policy.Set<void*>(8, &origin);
    Require(_ZNK7WebCore15SecurityContext14securityOriginEv(&context) == &origin);
}

void TestMessagePortRef() {
    Guest port;
    port.Set<std::uint32_t>(152, 1);
    _ZNK7WebCore11MessagePort3refEv(&port);
    _ZNK7WebCore11MessagePort3refEv(&port);
    Require(port.Get<std::uint32_t>(152) == 3);
}

void TestRenderBox() {
    Guest node, renderer;
    Require(_ZNK7WebCore4Node9renderBoxEv(&node) == nullptr);
    node.Set<std::uint64_t>(64, (std::uint64_t{0x12} << 48) | reinterpret_cast<std::uint64_t>(&renderer));
    Require(_ZNK7WebCore4Node9renderBoxEv(&node) == nullptr);
    renderer.Set<std::uint8_t>(49, 0x08);
    Require(_ZNK7WebCore4Node9renderBoxEv(&node) == &renderer);
    renderer.Set<std::uint8_t>(49, 0xf7);
    Require(_ZNK7WebCore4Node9renderBoxEv(&node) == nullptr);
}

void TestXPathIteratorState() {
    Guest result, document;
    result.Set<void*>(72, &document);
    result.Set<std::uint64_t>(80, 7);
    document.Set<std::uint64_t>(808, 8);
    for (std::uint16_t type : {0, 1, 2, 3, 6, 7, 8, 9}) {
        result.Set<std::uint16_t>(64, type);
        Require(!_ZNK7WebCore11XPathResult20invalidIteratorStateEv(&result));
    }
    for (std::uint16_t type : {4, 5}) {
        result.Set<std::uint16_t>(64, type);
        Require(_ZNK7WebCore11XPathResult20invalidIteratorStateEv(&result));
        document.Set<std::uint64_t>(808, 7);
        Require(!_ZNK7WebCore11XPathResult20invalidIteratorStateEv(&result));
        document.Set<std::uint64_t>(808, 8);
    }
}

void TestGuardedObject() {
    Guest object, guarded, global, cell;
    Require(_ZNK7WebCore16DOMGuardedObject7isEmptyEv(&object));
    Require(_ZNK7WebCore16DOMGuardedObject13guardedObjectEv(&object) == 0);
    Require(_ZNK7WebCore16DOMGuardedObject12globalObjectEv(&object) == nullptr);

    object.Set<void*>(24, &guarded);
    object.Set<void*>(32, &global);
    Require(_ZNK7WebCore16DOMGuardedObject7isEmptyEv(&object));
    guarded.Set<std::uint64_t>(0, reinterpret_cast<std::uint64_t>(&cell));
    global.Set<std::uint64_t>(0, reinterpret_cast<std::uint64_t>(&cell));
    guarded.Set<std::uint64_t>(8, 0x1000);
    Require(!_ZNK7WebCore16DOMGuardedObject7isEmptyEv(&object));
    Require(_ZNK7WebCore16DOMGuardedObject13guardedObjectEv(&object) == reinterpret_cast<std::uint64_t>(&cell));
    Require(_ZNK7WebCore16DOMGuardedObject12globalObjectEv(&object) == &cell);
    for (std::uint64_t state : {1, 2, 3}) {
        guarded.Set<std::uint64_t>(8, 0x1000 | state);
        global.Set<std::uint64_t>(8, state);
        Require(_ZNK7WebCore16DOMGuardedObject7isEmptyEv(&object));
        Require(_ZNK7WebCore16DOMGuardedObject13guardedObjectEv(&object) == 0);
        Require(_ZNK7WebCore16DOMGuardedObject12globalObjectEv(&object) == nullptr);
    }
}

void TestMicrotaskQueueConstructor() {
    Guest queue, vm;
    std::memset(queue.bytes, 0xcc, 48);
    vm.Set<std::uint32_t>(0, 1);
    _ZN7WebCore14MicrotaskQueueC1ERN3JSC2VME(&queue, &vm);
    Require(queue.Get<std::uint8_t>(0) == 0);
    for (std::size_t vector : {8, 32}) {
        Require(queue.Get<void*>(vector) == nullptr);
        Require(queue.Get<std::uint32_t>(vector + 8) == 0 && queue.Get<std::uint32_t>(vector + 12) == 0);
    }
    Require(queue.Get<void*>(24) == &vm);
    Require(vm.Get<std::uint32_t>(0) == 2);
    _ZN7WebCore14MicrotaskQueueC2ERN3JSC2VME(&queue, &vm);
    Require(vm.Get<std::uint32_t>(0) == 3);
}

void TestStorageMapLength() {
    Guest map, impl;
    map.Set<void*>(0, &impl);
    Require(_ZNK7WebCore10StorageMap6lengthEv(&map) == 0);
    HashTableStorage table;
    table.metadata[1] = 5;
    impl.Set<void*>(8, table.Table());
    Require(_ZNK7WebCore10StorageMap6lengthEv(&map) == 5);
}

void TestEditorCommandTextInsertion() {
    Guest command, internal;
    Require(!_ZNK7WebCore6Editor7Command15isTextInsertionEv(&command));
    command.Set<void*>(0, &internal);
    Require(!_ZNK7WebCore6Editor7Command15isTextInsertionEv(&command));
    internal.Set<std::uint8_t>(40, 1);
    Require(_ZNK7WebCore6Editor7Command15isTextInsertionEv(&command));
}

}

int main() {
    TestImportRuleHref();
    TestElementRareData();
    TestLists();
    TestFormAndOrigin();
    TestMessagePortRef();
    TestRenderBox();
    TestXPathIteratorState();
    TestGuardedObject();
    TestMicrotaskQueueConstructor();
    TestStorageMapLength();
    TestEditorCommandTextInsertion();
    std::puts("DOM accessors: ok");
    return 0;
}
