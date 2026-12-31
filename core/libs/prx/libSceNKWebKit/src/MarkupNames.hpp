#pragma once

#include "prx/libSceNKWebKit/include/QualifiedNameExports.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#define NKWEBKIT_HTML_ELEMENTS(X) \
    X(abbr) X(acronym) X(address) X(applet) X(area) X(article) X(aside) X(attachment) X(audio) X(b) X(base) \
    X(basefont) X(bdi) X(bdo) X(bgsound) X(big) X(blockquote) X(body) X(br) X(button) X(canvas) X(caption) X(center) \
    X(cite) X(code) X(col) X(colgroup) X(command) X(data) X(datalist) X(dd) X(del) X(details) X(dfn) X(dialog) X(dir) \
    X(div) X(dl) X(dt) X(em) X(embed) X(fieldset) X(figcaption) X(figure) X(footer) X(form) X(frame) X(frameset) X(h1) \
    X(h2) X(h3) X(h4) X(h5) X(h6) X(head) X(header) X(hgroup) X(hr) X(html) X(i) X(iframe) X(img) X(input) X(ins) \
    X(kbd) X(keygen) X(label) X(layer) X(legend) X(li) X(link) X(listing) X(main) X(map) X(mark) X(marquee) X(menu) \
    X(menuitem) X(meta) X(meter) X(model) X(nav) X(nobr) X(noembed) X(noframes) X(nolayer) X(noscript) X(object) X(ol) \
    X(optgroup) X(option) X(output) X(p) X(param) X(picture) X(plaintext) X(pre) X(progress) X(q) X(rb) X(rp) X(rt) \
    X(rtc) X(ruby) X(s) X(samp) X(section) X(select) X(slot) X(small_) X(source) X(span) X(strike) X(strong) X(sub) \
    X(summary) X(sup) X(table) X(tbody) X(td) X(template_) X(textarea) X(tfoot) X(th) X(thead) X(time) X(tr) X(track) \
    X(tt) X(u) X(ul) X(var) X(video) X(wbr) X(xmp)

#define NKWEBKIT_MATHML_ELEMENTS(X) \
    X(annotation) X(annotation_xml) X(maction) X(maligngroup) X(malignmark) X(math) X(menclose) X(merror) X(mfenced) \
    X(mfrac) X(mglyph) X(mi) X(mlabeledtr) X(mlongdiv) X(mmultiscripts) X(mn) X(mo) X(mover) X(mpadded) X(mphantom) \
    X(mprescripts) X(mroot) X(mrow) X(ms) X(mscarries) X(mscarry) X(msgroup) X(msline) X(mspace) X(msqrt) X(msrow) \
    X(mstack) X(mstyle) X(msub) X(msubsup) X(msup) X(mtable) X(mtd) X(mtext) X(mtr) X(munder) X(munderover) X(none) \
    X(semantics)

#define NKWEBKIT_SVG_ELEMENTS(X) \
    X(altGlyph) X(altGlyphDef) X(altGlyphItem) X(animate) X(animateColor) X(animateMotion) X(animateTransform) \
    X(circle) X(clipPath) X(cursor) X(defs) X(desc) X(ellipse) X(feBlend) X(feColorMatrix) X(feComponentTransfer) \
    X(feComposite) X(feConvolveMatrix) X(feDiffuseLighting) X(feDisplacementMap) X(feDistantLight) X(feDropShadow) \
    X(feFlood) X(feFuncA) X(feFuncB) X(feFuncG) X(feFuncR) X(feGaussianBlur) X(feImage) X(feMerge) X(feMergeNode) \
    X(feMorphology) X(feOffset) X(fePointLight) X(feSpecularLighting) X(feSpotLight) X(feTile) X(feTurbulence) \
    X(filter) X(font_face) X(font_face_format) X(font_face_name) X(font_face_src) X(font_face_uri) X(foreignObject) \
    X(g) X(glyph) X(glyphRef) X(hkern) X(line) X(linearGradient) X(marker) X(mask) X(metadata) X(missing_glyph) \
    X(mpath) X(path) X(pattern) X(polygon) X(polyline) X(radialGradient) X(rect) X(set) X(stop) X(svg) X(switch_) \
    X(symbol) X(text) X(textPath) X(tref) X(tspan) X(use) X(view) X(vkern)

#define NKWEBKIT_SHARED_ELEMENTS(X) \
    X(a) X(font) X(image) X(script) X(style) X(title)

#define NKWEBKIT_ATTRIBUTES(X, N) \
    X(action) X(alink) X(alt) X(as) X(autocomplete) X(autofocus) X(background) X(bgcolor) X(charset) X(checked) X(class) X(classid) X(color) X(colspan) X(content) X(contenteditable) X(crossorigin) X(data) X(default) X(dir) X(disabled) X(encoding) X(enterkeyhint) X(event) \
    X(face) X(for) X(form) X(formaction) X(formenctype) X(formmethod) X(href) X(http_equiv) X(id) X(imagesrcset) X(inputmode) X(integrity) X(kind) X(label) X(language) X(link) X(loading) X(loop) X(manifest) X(max) X(media) X(method) X(min) X(multiple) X(muted) X(name) X(nomodule) X(nonce) \
    X(onerror) X(onmousewheel) X(onwheel) X(pattern) X(placeholder) X(poster) X(preload) X(readonly) X(referrerpolicy) X(rel) X(required) X(rowspan) X(scope) X(scrollamount) X(scrolldelay) X(selected) X(size) X(spellcheck) X(src) X(srcset) X(step) X(style) X(target) X(text) X(title) X(translate) X(type) X(usemap) X(value) X(vlink) \
    N(XLink, href) N(XMLNS, xmlns)

namespace NKWebKit::Markup {

enum class Namespace : std::uint8_t { Unknown, None, HTML, MathML, SVG, XLink, XML, XMLNS };

#define NKWEBKIT_TAG(name) name,
#define NKWEBKIT_HTML_NODE(name) HTML_##name,
#define NKWEBKIT_MATHML_NODE(name) MathML_##name,
#define NKWEBKIT_SVG_NODE(name) SVG_##name,
#define NKWEBKIT_ATTRIBUTE_NODE(name) name##Attr,
#define NKWEBKIT_NAMESPACED_ATTRIBUTE_NODE(space, name) space##_##name##Attr,

enum class TagName : std::uint16_t {
    Unknown,
    NKWEBKIT_HTML_ELEMENTS(NKWEBKIT_TAG)
    NKWEBKIT_MATHML_ELEMENTS(NKWEBKIT_TAG)
    NKWEBKIT_SVG_ELEMENTS(NKWEBKIT_TAG)
    NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_TAG)
    FirstCaseUnadjusted
};

enum class NodeName : std::uint16_t {
    Unknown,
    NKWEBKIT_HTML_ELEMENTS(NKWEBKIT_HTML_NODE)
    NKWEBKIT_MATHML_ELEMENTS(NKWEBKIT_MATHML_NODE)
    NKWEBKIT_SVG_ELEMENTS(NKWEBKIT_SVG_NODE)
    NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_HTML_NODE)
    NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_SVG_NODE)
    NKWEBKIT_ATTRIBUTES(NKWEBKIT_ATTRIBUTE_NODE, NKWEBKIT_NAMESPACED_ATTRIBUTE_NODE)
};

using ElementName = NodeName;

#undef NKWEBKIT_TAG
#undef NKWEBKIT_HTML_NODE
#undef NKWEBKIT_MATHML_NODE
#undef NKWEBKIT_SVG_NODE
#undef NKWEBKIT_ATTRIBUTE_NODE
#undef NKWEBKIT_NAMESPACED_ATTRIBUTE_NODE

class Name {
public:
    Name() = default;
    Name(const WtfAbi::String& prefix, const WtfAbi::String& localName, const WtfAbi::String& namespaceURI);
    explicit Name(WebCore::QualifiedNameImpl* value) : impl(value) { if (impl) ++impl->m_refCount; }
    Name(const Name& other) : Name(other.impl) {}
    Name(Name&& other) noexcept : impl(std::exchange(other.impl, nullptr)) {}
    ~Name() { ReleaseImpl(impl); }
    Name& operator=(Name other) noexcept { std::swap(impl, other.impl); return *this; }

    static void ReleaseImpl(WebCore::QualifiedNameImpl* impl);

    WebCore::QualifiedNameImpl* Get() const { return impl; }
    WebCore::QualifiedNameImpl* Leak() { return std::exchange(impl, nullptr); }
    explicit operator bool() const { return impl != nullptr; }
    bool operator==(const Name& other) const { return impl == other.impl; }

    WtfAbi::StringImpl* Prefix() const { return impl->m_prefix; }
    WtfAbi::StringImpl* LocalName() const { return impl->m_localName; }
    WtfAbi::StringImpl* NamespaceURI() const { return impl->m_namespace; }

private:
    WebCore::QualifiedNameImpl* impl{nullptr};
};

bool NamesMatch(const WebCore::QualifiedNameImpl& left, const WebCore::QualifiedNameImpl& right);

TagName FindTagName(std::u16string_view lowercaseName);
TagName AdjustSvgTagName(TagName tagName);
const WtfAbi::String& TagNameString(TagName tagName);

ElementName ElementNameForTag(Namespace nodeNamespace, TagName tagName);
TagName TagNameForElement(ElementName elementName);

Namespace FindNamespace(const WtfAbi::StringImpl* namespaceURI);
ElementName FindElementName(const WebCore::QualifiedNameImpl& name);
const WtfAbi::String& NamespaceURI(Namespace nodeNamespace);
const Name& NameForNode(NodeName nodeName);

}
