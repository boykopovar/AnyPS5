#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;

struct Field {
    const char* name;
    std::size_t expected;
    std::size_t actual;
};

struct Extent {
    std::size_t start;
    std::size_t last;
    std::size_t size;
};

template <typename TClass, typename TOwner, typename TMember>
std::size_t OffsetOf(TMember TOwner::* member) {
    alignas(TClass) static unsigned char storage[sizeof(TClass)];
    const TClass* object = reinterpret_cast<const TClass*>(storage);
    return static_cast<std::size_t>(reinterpret_cast<const unsigned char*>(&(object->*member)) - storage);
}

void Check(const char* name, const std::vector<Field>& fields, std::size_t size, Extent expected) {
    bool fits = size == expected.size && fields.front().expected == expected.start && fields.back().expected == expected.last;
    for (std::size_t index = 0; index < fields.size(); ++index) {
        const Field& field = fields[index];
        const bool ascends = !index || fields[index - 1].expected < field.expected;
        if (field.actual == field.expected && ascends) continue;
        std::fprintf(stderr, "%s::%s is at %zu, expected %zu\n", name, field.name, field.actual, field.expected);
        fits = false;
    }
    if (fits) return;
    std::fprintf(stderr, "%s layout check failed, size %zu, expected %zu\n", name, size, expected.size);
    std::abort();
}

#define NKWEBKIT_FIELD(member, offset) {#member, offset, OffsetOf<Class>(&Class::member)},
#define NKWEBKIT_CHECK_LAYOUT(type, table, ...) \
    { \
        using Class = type; \
        Check(#type, {NKWEBKIT_##table##_LAYOUT(NKWEBKIT_FIELD)}, sizeof(type), Extent{__VA_ARGS__}); \
    }

}

int main() {
    NKWEBKIT_CHECK_LAYOUT(Node, NODE, 0, 72, 80)
    NKWEBKIT_CHECK_LAYOUT(ContainerNode, CONTAINER_NODE, 80, 88, 96)
    NKWEBKIT_CHECK_LAYOUT(Element, ELEMENT, 96, 112, 120)
    NKWEBKIT_CHECK_LAYOUT(HTMLTemplateElement, TEMPLATE_ELEMENT, 120, 120, 128)
    NKWEBKIT_CHECK_LAYOUT(HTMLInputElement, INPUT_ELEMENT, 248, 248, 264)
    NKWEBKIT_CHECK_LAYOUT(HTMLMediaElement, MEDIA_ELEMENT, 740, 800, 1344)
    NKWEBKIT_CHECK_LAYOUT(TemplateContentDocumentFragment, TEMPLATE_CONTENT, 96, 96, 104)
    NKWEBKIT_CHECK_LAYOUT(CharacterData, CHARACTER_DATA, 80, 80, 88)
    NKWEBKIT_CHECK_LAYOUT(DocumentType, DOCUMENT_TYPE, 80, 96, 104)
    NKWEBKIT_CHECK_LAYOUT(Attr, ATTR, 80, 104, 112)
    NKWEBKIT_CHECK_LAYOUT(NamedNodeMap, NAMED_NODE_MAP, 0, 8, 16)
    NKWEBKIT_CHECK_LAYOUT(DOMTokenList, DOM_TOKEN_LIST, 0, 40, 48)
    NKWEBKIT_CHECK_LAYOUT(NodeRareData, NODE_RARE_DATA, 0, 16, 24)
    NKWEBKIT_CHECK_LAYOUT(ElementRareData, ELEMENT_RARE_DATA, 24, 152, 160)
    NKWEBKIT_CHECK_LAYOUT(Attribute, ATTRIBUTE, 0, 8, 16)
    NKWEBKIT_CHECK_LAYOUT(ElementData, ELEMENT_DATA, 0, 24, 32)
    NKWEBKIT_CHECK_LAYOUT(UniqueElementData, UNIQUE_ELEMENT_DATA, 32, 40, 120)
    NKWEBKIT_CHECK_LAYOUT(TreeScope, TREE_SCOPE, 0, 72, 80)
    NKWEBKIT_CHECK_LAYOUT(SecurityOriginPolicy, SECURITY_ORIGIN_POLICY, 0, 8, 16)
    NKWEBKIT_CHECK_LAYOUT(CrossOriginPolicy, CROSS_ORIGIN_POLICY, 0, 24, 32)
    NKWEBKIT_CHECK_LAYOUT(ScriptExecutionContext, SCRIPT_EXECUTION_CONTEXT, 0, 184, 200)
    NKWEBKIT_CHECK_LAYOUT(DocumentEventTiming, DOCUMENT_EVENT_TIMING, 0, 32, 40)
    NKWEBKIT_CHECK_LAYOUT(Timer, TIMER, 0, 40, 48)
    NKWEBKIT_CHECK_LAYOUT(OrientationNotifier, ORIENTATION_NOTIFIER, 0, 16, 24)
    NKWEBKIT_CHECK_LAYOUT(SvgDocumentExtensions, SVG_DOCUMENT_EXTENSIONS, 0, 80, 88)
    NKWEBKIT_CHECK_LAYOUT(StringCallback, STRING_CALLBACK, 0, 16, 24)
    NKWEBKIT_CHECK_LAYOUT(Document, DOCUMENT, 96, 2520, 2528)
    NKWEBKIT_CHECK_LAYOUT(HTMLDocument, HTML_DOCUMENT, 2528, 2536, 2544)
    return 0;
}
