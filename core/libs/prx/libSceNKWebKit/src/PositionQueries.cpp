#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/PositionQueryExports.hpp"
#include "prx/libSceNKWebKit/include/ElementNavigationExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"

#include <cerrno>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
using NKWebKit::WebCoreAbi::Position;

enum class AnchorType : std::uint8_t { OffsetInAnchor, BeforeAnchor, AfterAnchor, BeforeChildren, AfterChildren };
enum class Query { Container, Before, After };

template<typename T>
T ReadGuest(const void* source, const char* function) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(std::string(function) + ": unreadable position or node");
    return value;
}

Node* QueryPosition(const Position* self, Query query, const char* function) {
    NKWebKit::Dom::RequireWebKit613(function);
    const auto position = ReadGuest<Position>(self, function);
    Node* anchor = position.anchorNode;
    if (!anchor) return nullptr;

    const auto type = static_cast<AnchorType>(position.flags & 7u);
    if (type > AnchorType::AfterChildren) return nullptr;
    if (type == AnchorType::BeforeAnchor || type == AnchorType::AfterAnchor) {
        if (query == Query::Container) return ReadGuest<Node>(anchor, function).parentNode;
        if (type == AnchorType::BeforeAnchor) return query == Query::Before ? ReadGuest<Node>(anchor, function).previous : anchor;
        return query == Query::After ? ReadGuest<Node>(anchor, function).next : anchor;
    }

    if (query == Query::Container) return anchor;
    if (query == Query::Before && (type == AnchorType::BeforeChildren || (type == AnchorType::OffsetInAnchor && !position.offset)))
        return nullptr;
    if (query == Query::After && type == AnchorType::AfterChildren) return nullptr;
    if (!(ReadGuest<Node>(anchor, function).nodeFlags & NodeFlagIsContainerNode)) return nullptr;
    const auto container = ReadGuest<ContainerNode>(anchor, function);
    if (type == AnchorType::BeforeChildren) return container.firstChild;
    if (type == AnchorType::AfterChildren) return container.lastChild;
    const unsigned index = query == Query::Before ? position.offset - 1 : position.offset;
    return _ZNK7WebCore13ContainerNode17traverseToChildAtEj(&container, index);
}

}

extern "C" {

Node* APS5_VABI _ZNK7WebCore8Position13containerNodeEv(const Position* self) {
    return QueryPosition(self, Query::Container, __func__);
}

Node* APS5_VABI _ZNK7WebCore8Position25computeNodeBeforePositionEv(const Position* self) {
    return QueryPosition(self, Query::Before, __func__);
}

Node* APS5_VABI _ZNK7WebCore8Position24computeNodeAfterPositionEv(const Position* self) {
    return QueryPosition(self, Query::After, __func__);
}

}
