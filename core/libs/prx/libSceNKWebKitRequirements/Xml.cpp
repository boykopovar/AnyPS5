#include "prx/libSceNKWebKitRequirements/include/GuestXml.hpp"
#include "prx/libSceNKWebKitRequirements/include/Identified.hpp"
#include "prx/libc/include/General.hpp"

#include <libxml/parser.h>
#include <libxml/parserInternals.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlstring.h>
#include <libxml/dict.h>
#include <libxml/entities.h>
#include <libxml/xmlIO.h>
#include <libxml/SAX2.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct XmlBinding {
    NKWebKit::GuestParserCtxt guest_ctxt{};
    xmlParserCtxtPtr host_ctxt = nullptr;
    std::optional<NKWebKit::GuestSAXHandler> guest_sax;
    xmlSAXHandler host_sax{};
    NKWebKit::GuestXmlError guest_error{};
    std::string error_message;
    std::string error_file;
    std::string error_str1, error_str2, error_str3;
    NKWebKit::GuestParserInput guest_input{};
};

template <typename KeyPtr, typename Value>
class FlatPtrMap {
public:
    struct Slot {
        KeyPtr key = nullptr;
        Value value{};
    };

    Value* Find(KeyPtr key) {
        if (!key || slots_.empty()) return nullptr;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = Hash(key) & mask;
        while (slots_[index].key != nullptr) {
            if (slots_[index].key == key) return &slots_[index].value;
            index = (index + 1) & mask;
        }
        return nullptr;
    }

    Value& GetOrInsert(KeyPtr key) {
        if ((count_ + 1) * 10 > slots_.size() * 7) Rehash(slots_.empty() ? 16 : slots_.size() * 2);
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = Hash(key) & mask;
        while (slots_[index].key != nullptr) {
            if (slots_[index].key == key) return slots_[index].value;
            index = (index + 1) & mask;
        }
        slots_[index].key = key;
        ++count_;
        return slots_[index].value;
    }

    bool Erase(KeyPtr key, Value* extracted = nullptr) {
        if (!key || slots_.empty()) return false;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = Hash(key) & mask;
        while (slots_[index].key != nullptr && slots_[index].key != key) {
            index = (index + 1) & mask;
        }
        if (slots_[index].key == nullptr) return false;
        if (extracted) *extracted = std::move(slots_[index].value);
        std::size_t hole = index;
        while (true) {
            index = (index + 1) & mask;
            if (slots_[index].key == nullptr) {
                slots_[hole].key = nullptr;
                slots_[hole].value = Value{};
                --count_;
                return true;
            }
            const std::size_t ideal = Hash(slots_[index].key) & mask;
            if (((hole - ideal) & mask) < ((index - ideal) & mask)) {
                slots_[hole] = std::move(slots_[index]);
                hole = index;
            }
        }
    }

    template <typename Fn>
    void ForEachValue(Fn&& fn) {
        for (auto& slot : slots_) {
            if (slot.key != nullptr) fn(slot.value);
        }
    }

private:
    static std::size_t Hash(KeyPtr key) {
        std::uint64_t x = reinterpret_cast<std::uintptr_t>(key);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccduLL;
        x ^= x >> 33;
        return static_cast<std::size_t>(x);
    }

    void Rehash(std::size_t newCap) {
        std::vector<Slot> next(newCap);
        const std::size_t mask = newCap - 1;
        for (auto& slot : slots_) {
            if (slot.key == nullptr) continue;
            std::size_t index = Hash(slot.key) & mask;
            while (next[index].key != nullptr) index = (index + 1) & mask;
            next[index] = std::move(slot);
        }
        slots_ = std::move(next);
    }

    std::vector<Slot> slots_;
    std::size_t count_ = 0;
};

static std::mutex g_xmlMutex;
static FlatPtrMap<NKWebKit::GuestParserCtxt*, std::unique_ptr<XmlBinding>> g_xmlBindings;
static FlatPtrMap<const NKWebKit::GuestDoc*, xmlDocPtr> g_docMap;
static FlatPtrMap<xmlDocPtr, std::unique_ptr<NKWebKit::GuestDoc>> g_guestDocs;
static FlatPtrMap<xmlEntityPtr, std::unique_ptr<NKWebKit::GuestEntity>> g_globalEntities;
static FlatPtrMap<xmlDocPtr, FlatPtrMap<xmlEntityPtr, std::unique_ptr<NKWebKit::GuestEntity>>> g_docEntities;

constexpr std::size_t XmlInputSlotCount = 15;
constexpr std::size_t XmlOutputSlotCount = 15;

struct GuestInputSlot {
    NKWebKit::GuestInputMatchCallback match = nullptr;
    NKWebKit::GuestInputOpenCallback open = nullptr;
    NKWebKit::GuestInputReadCallback read = nullptr;
    NKWebKit::GuestInputCloseCallback close = nullptr;
};

struct GuestOutputSlot {
    NKWebKit::GuestOutputMatchCallback match = nullptr;
    NKWebKit::GuestOutputOpenCallback open = nullptr;
    NKWebKit::GuestOutputWriteCallback write = nullptr;
    NKWebKit::GuestOutputCloseCallback close = nullptr;
};

static std::mutex g_ioMutex;
static std::array<GuestInputSlot, XmlInputSlotCount> g_inputSlots{};
static std::array<GuestOutputSlot, XmlOutputSlotCount> g_outputSlots{};
static std::size_t g_inputSlotsUsed = 0;
static std::size_t g_outputSlotsUsed = 0;

static XmlBinding* FindBinding(NKWebKit::GuestParserCtxt* ctxt) {
    if (!ctxt) return nullptr;
    std::lock_guard<std::mutex> lock(g_xmlMutex);
    auto* found = g_xmlBindings.Find(ctxt);
    return found ? found->get() : nullptr;
}

static XmlBinding* RequireBinding(void* ctx, const char* function) {
    auto* b = FindBinding(static_cast<NKWebKit::GuestParserCtxt*>(ctx));
    if (!b || !b->host_ctxt) throw std::invalid_argument(std::string(function) + ": not a parser context created by this library");
    return b;
}

static void SyncHostErrorToGuest(xmlErrorPtr h, NKWebKit::GuestXmlError* g, XmlBinding* b) {
    if (!h || !g) return;
    g->domain = h->domain;
    g->code = h->code;
    g->level = static_cast<int32_t>(h->level);
    g->line = h->line;
    g->int1 = h->int1;
    g->int2 = h->int2;
    g->ctxt = h->ctxt;
    g->node = h->node;

    if (b) {
        b->error_message = h->message ? h->message : "";
        b->error_file = h->file ? h->file : "";
        b->error_str1 = h->str1 ? h->str1 : "";
        b->error_str2 = h->str2 ? h->str2 : "";
        b->error_str3 = h->str3 ? h->str3 : "";
        g->message = b->error_message.empty() ? nullptr : b->error_message.data();
        g->file = b->error_file.empty() ? nullptr : b->error_file.data();
        g->str1 = b->error_str1.empty() ? nullptr : b->error_str1.data();
        g->str2 = b->error_str2.empty() ? nullptr : b->error_str2.data();
        g->str3 = b->error_str3.empty() ? nullptr : b->error_str3.data();
    } else {
        g->message = h->message;
        g->file = h->file;
        g->str1 = h->str1;
        g->str2 = h->str2;
        g->str3 = h->str3;
    }
}

static NKWebKit::GuestDoc* GuestDocForLocked(xmlDocPtr h) {
    auto& doc = g_guestDocs.GetOrInsert(h);
    if (!doc) doc = std::make_unique<NKWebKit::GuestDoc>();
    return doc.get();
}

static void SyncHostDocToGuestLocked(xmlDocPtr h, NKWebKit::GuestDoc* g) {
    if (!h || !g) return;
    g->_private = h->_private;
    g->type = static_cast<int32_t>(h->type);
    g->name = h->name;
    g->children = h->children;
    g->last = h->last;
    g->parent = h->parent;
    g->next = h->next;
    g->prev = h->prev;
    g->doc = g;
    g->compression = h->compression;
    g->standalone = h->standalone;
    g->intSubset = h->intSubset;
    g->extSubset = h->extSubset;
    g->oldNs = h->oldNs;
    g->version = h->version;
    g->encoding = h->encoding;
    g->ids = h->ids;
    g->refs = h->refs;
    g->URL = h->URL;
    g->charset = h->charset;
    g->dict = h->dict;
    g->psvi = h->psvi;
    g->parseFlags = h->parseFlags;
    g->properties = h->properties;

    g_docMap.GetOrInsert(g) = h;
}

static void SyncHostInputToGuest(xmlParserInputPtr h, NKWebKit::GuestParserInput* g) {
    if (!h || !g) return;
    g->buf = h->buf;
    g->filename = h->filename;
    g->directory = h->directory;
    g->base = h->base;
    g->cur = h->cur;
    g->end = h->end;
    g->length = h->length;
    g->line = h->line;
    g->col = h->col;
    g->consumed = static_cast<uint64_t>(h->consumed);
    g->free = reinterpret_cast<void*>(h->free);
    g->encoding = h->encoding;
    g->version = h->version;
    g->standalone = h->standalone;
    g->id = h->id;
}

static void SyncHostToGuest(XmlBinding* b) {
    if (!b || !b->host_ctxt) return;
    auto* h = b->host_ctxt;
    auto* g = &b->guest_ctxt;
    g->wellFormed = h->wellFormed;
    g->errNo = h->errNo;
    g->disableSAX = h->disableSAX;
    g->options = h->options;
    g->loadsubset = h->loadsubset;
    g->linenumbers = h->linenumbers;
    g->recovery = h->recovery;
    g->progressive = h->progressive;
    g->instate = static_cast<int32_t>(h->instate);
    g->token = h->token;
    g->nbChars = static_cast<int64_t>(h->nbChars);
    g->checkIndex = static_cast<int64_t>(h->checkIndex);
    g->dict = h->dict;
    g->sax2 = h->sax2;
    g->replaceEntities = h->replaceEntities;
    g->spaceNr = h->spaceNr;
    g->spaceMax = h->spaceMax;
    g->spaceTab = h->spaceTab;
    g->depth = h->depth;
    g->charset = h->charset;
    g->nodelen = h->nodelen;
    g->nodemem = h->nodemem;
    g->pedantic = h->pedantic;
    g->_private = h->_private;

    if (h->myDoc) {
        std::lock_guard<std::mutex> lock(g_xmlMutex);
        auto* doc = GuestDocForLocked(h->myDoc);
        SyncHostDocToGuestLocked(h->myDoc, doc);
        g->myDoc = doc;
    } else {
        g->myDoc = nullptr;
    }

    if (h->input) {
        SyncHostInputToGuest(h->input, &b->guest_input);
        g->input = &b->guest_input;
    } else {
        g->input = nullptr;
    }

    SyncHostErrorToGuest(&h->lastError, &g->lastError, b);
}

static void SyncGuestToHost(XmlBinding* b) {
    if (!b || !b->host_ctxt) return;
    auto* h = b->host_ctxt;
    auto* g = &b->guest_ctxt;
    h->wellFormed = g->wellFormed;
    h->errNo = g->errNo;
    h->disableSAX = g->disableSAX;
    h->options = g->options;
    h->loadsubset = g->loadsubset;
    h->linenumbers = g->linenumbers;
    h->recovery = g->recovery;
    h->progressive = g->progressive;
    h->instate = static_cast<xmlParserInputState>(g->instate);
    h->token = g->token;
    h->nbChars = static_cast<long>(g->nbChars);
    h->checkIndex = static_cast<unsigned long>(g->checkIndex);
    h->replaceEntities = g->replaceEntities;
    h->spaceNr = g->spaceNr;
    h->spaceMax = g->spaceMax;
    h->spaceTab = g->spaceTab;
    h->depth = g->depth;
    h->charset = g->charset;
    h->nodelen = g->nodelen;
    h->nodemem = g->nodemem;
    h->pedantic = g->pedantic;
    h->_private = g->_private;
}

static NKWebKit::GuestEntity* SyncHostEntityToGuest(xmlEntityPtr h) {
    if (!h) return nullptr;
    NKWebKit::GuestDoc* owner = nullptr;
    std::lock_guard<std::mutex> lock(g_xmlMutex);
    if (h->doc) {
        owner = GuestDocForLocked(h->doc);
        SyncHostDocToGuestLocked(h->doc, owner);
    }
    auto& mirror = h->doc ? g_docEntities.GetOrInsert(h->doc).GetOrInsert(h) : g_globalEntities.GetOrInsert(h);
    if (!mirror) mirror = std::make_unique<NKWebKit::GuestEntity>();
    auto* g = mirror.get();
    g->_private = h->_private;
    g->type = static_cast<int32_t>(h->type);
    g->name = h->name;
    g->children = h->children;
    g->last = h->last;
    g->parent = h->parent;
    g->next = h->next;
    g->prev = h->prev;
    g->doc = owner;
    g->orig = h->orig;
    g->content = h->content;
    g->length = h->length;
    g->etype = static_cast<int32_t>(h->etype);
    g->ExternalID = h->ExternalID;
    g->SystemID = h->SystemID;
    g->nexte = nullptr;
    g->URI = h->URI;
    g->owner = h->owner;
    g->checked = h->checked;
    return g;
}

static void HostStartElementNs(void* ctx, const xmlChar* localname, const xmlChar* prefix, const xmlChar* URI, int nb_namespaces, const xmlChar** namespaces, int nb_attributes, int nb_defaulted, const xmlChar** attributes) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->startElementNs) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->startElementNs(guest_ctx,
        reinterpret_cast<const uint8_t*>(localname),
        reinterpret_cast<const uint8_t*>(prefix),
        reinterpret_cast<const uint8_t*>(URI),
        nb_namespaces,
        reinterpret_cast<const uint8_t**>(namespaces),
        nb_attributes,
        nb_defaulted,
        reinterpret_cast<const uint8_t**>(attributes));
}

static void HostEndElementNs(void* ctx, const xmlChar* localname, const xmlChar* prefix, const xmlChar* URI) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->endElementNs) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->endElementNs(guest_ctx,
        reinterpret_cast<const uint8_t*>(localname),
        reinterpret_cast<const uint8_t*>(prefix),
        reinterpret_cast<const uint8_t*>(URI));
}

static void HostCharacters(void* ctx, const xmlChar* ch, int len) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->characters) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->characters(guest_ctx, reinterpret_cast<const uint8_t*>(ch), len);
}

static void HostCdataBlock(void* ctx, const xmlChar* value, int len) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->cdataBlock) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->cdataBlock(guest_ctx, reinterpret_cast<const uint8_t*>(value), len);
}

static void HostComment(void* ctx, const xmlChar* value) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->comment) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->comment(guest_ctx, reinterpret_cast<const uint8_t*>(value));
}

static void HostProcessingInstruction(void* ctx, const xmlChar* target, const xmlChar* data) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->processingInstruction) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->processingInstruction(guest_ctx, reinterpret_cast<const uint8_t*>(target), reinterpret_cast<const uint8_t*>(data));
}

static void HostStartDocument(void* ctx) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->startDocument) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->startDocument(guest_ctx);
}

static void HostEndDocument(void* ctx) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->endDocument) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->endDocument(guest_ctx);
}

static void HostStartElement(void* ctx, const xmlChar* name, const xmlChar** atts) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->startElement) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->startElement(guest_ctx, reinterpret_cast<const uint8_t*>(name), reinterpret_cast<const uint8_t**>(atts));
}

static void HostEndElement(void* ctx, const xmlChar* name) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->endElement) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->endElement(guest_ctx, reinterpret_cast<const uint8_t*>(name));
}

static void HostInternalSubset(void* ctx, const xmlChar* name, const xmlChar* ExternalID, const xmlChar* SystemID) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->internalSubset) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->internalSubset(guest_ctx, reinterpret_cast<const uint8_t*>(name), reinterpret_cast<const uint8_t*>(ExternalID), reinterpret_cast<const uint8_t*>(SystemID));
}

static void HostExternalSubset(void* ctx, const xmlChar* name, const xmlChar* ExternalID, const xmlChar* SystemID) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->externalSubset) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->externalSubset(guest_ctx, reinterpret_cast<const uint8_t*>(name), reinterpret_cast<const uint8_t*>(ExternalID), reinterpret_cast<const uint8_t*>(SystemID));
}

static int HostIsStandalone(void* ctx) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->isStandalone) return 0;
    void* guest_ctx = b->guest_ctxt.userData;
    return b->guest_sax->isStandalone(guest_ctx);
}

static int HostHasInternalSubset(void* ctx) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->hasInternalSubset) return 0;
    void* guest_ctx = b->guest_ctxt.userData;
    return b->guest_sax->hasInternalSubset(guest_ctx);
}

static int HostHasExternalSubset(void* ctx) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->hasExternalSubset) return 0;
    void* guest_ctx = b->guest_ctxt.userData;
    return b->guest_sax->hasExternalSubset(guest_ctx);
}

static xmlEntityPtr HostGetEntity(void* ctx, const xmlChar* name) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->getEntity) return nullptr;
    void* guest_ctx = b->guest_ctxt.userData;
    auto* gent = b->guest_sax->getEntity(guest_ctx, reinterpret_cast<const uint8_t*>(name));
    if (!gent) return nullptr;
    static thread_local xmlEntity s_hostEntity{};
    s_hostEntity._private = gent->_private;
    s_hostEntity.type = static_cast<xmlElementType>(gent->type);
    s_hostEntity.name = const_cast<xmlChar*>(reinterpret_cast<const xmlChar*>(gent->name));
    s_hostEntity.children = static_cast<xmlNodePtr>(gent->children);
    s_hostEntity.last = static_cast<xmlNodePtr>(gent->last);
    s_hostEntity.parent = reinterpret_cast<struct _xmlDtd*>(gent->parent);
    s_hostEntity.next = static_cast<xmlNodePtr>(gent->next);
    s_hostEntity.prev = static_cast<xmlNodePtr>(gent->prev);
    s_hostEntity.doc = nullptr;
    s_hostEntity.orig = gent->orig;
    s_hostEntity.content = gent->content;
    s_hostEntity.length = gent->length;
    s_hostEntity.etype = static_cast<xmlEntityType>(gent->etype);
    s_hostEntity.ExternalID = reinterpret_cast<const xmlChar*>(gent->ExternalID);
    s_hostEntity.SystemID = reinterpret_cast<const xmlChar*>(gent->SystemID);
    s_hostEntity.nexte = nullptr;
    s_hostEntity.URI = reinterpret_cast<const xmlChar*>(gent->URI);
    s_hostEntity.owner = gent->owner;
    s_hostEntity.checked = gent->checked;
    return &s_hostEntity;
}

static xmlEntityPtr HostGetParameterEntity(void* ctx, const xmlChar* name) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->getParameterEntity) return nullptr;
    void* guest_ctx = b->guest_ctxt.userData;
    auto* gent = b->guest_sax->getParameterEntity(guest_ctx, reinterpret_cast<const uint8_t*>(name));
    if (!gent) return nullptr;
    static thread_local xmlEntity s_hostPE{};
    s_hostPE._private = gent->_private;
    s_hostPE.type = static_cast<xmlElementType>(gent->type);
    s_hostPE.name = const_cast<xmlChar*>(reinterpret_cast<const xmlChar*>(gent->name));
    s_hostPE.children = static_cast<xmlNodePtr>(gent->children);
    s_hostPE.last = static_cast<xmlNodePtr>(gent->last);
    s_hostPE.parent = reinterpret_cast<struct _xmlDtd*>(gent->parent);
    s_hostPE.next = static_cast<xmlNodePtr>(gent->next);
    s_hostPE.prev = static_cast<xmlNodePtr>(gent->prev);
    s_hostPE.doc = nullptr;
    s_hostPE.orig = gent->orig;
    s_hostPE.content = gent->content;
    s_hostPE.length = gent->length;
    s_hostPE.etype = static_cast<xmlEntityType>(gent->etype);
    s_hostPE.ExternalID = reinterpret_cast<const xmlChar*>(gent->ExternalID);
    s_hostPE.SystemID = reinterpret_cast<const xmlChar*>(gent->SystemID);
    s_hostPE.nexte = nullptr;
    s_hostPE.URI = reinterpret_cast<const xmlChar*>(gent->URI);
    s_hostPE.owner = gent->owner;
    s_hostPE.checked = gent->checked;
    return &s_hostPE;
}

static void HostEntityDecl(void* ctx, const xmlChar* name, int type, const xmlChar* publicId, const xmlChar* systemId, xmlChar* content) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->entityDecl) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->entityDecl(guest_ctx,
        reinterpret_cast<const uint8_t*>(name),
        type,
        reinterpret_cast<const uint8_t*>(publicId),
        reinterpret_cast<const uint8_t*>(systemId),
        reinterpret_cast<const uint8_t*>(content));
}

static void HostNotationDecl(void* ctx, const xmlChar* name, const xmlChar* publicId, const xmlChar* systemId) {
    auto& b = *static_cast<XmlBinding*>(ctx);
    if (auto callback = b.guest_sax->notationDecl) callback(b.guest_ctxt.userData, name, publicId, systemId);
}

static void HostAttributeDecl(void* ctx, const xmlChar* element, const xmlChar* name, int type, int def,
                              const xmlChar* value, xmlEnumerationPtr tree) {
    auto& b = *static_cast<XmlBinding*>(ctx);
    if (auto callback = b.guest_sax->attributeDecl) callback(b.guest_ctxt.userData, element, name, type, def, value, tree);
    else xmlFreeEnumeration(tree);
}

static void HostElementDecl(void* ctx, const xmlChar* name, int type, xmlElementContentPtr content) {
    auto& b = *static_cast<XmlBinding*>(ctx);
    if (auto callback = b.guest_sax->elementDecl) callback(b.guest_ctxt.userData, name, type, content);
}

static void HostUnparsedEntityDecl(void* ctx, const xmlChar* name, const xmlChar* publicId, const xmlChar* systemId,
                                   const xmlChar* notation) {
    auto& b = *static_cast<XmlBinding*>(ctx);
    if (auto callback = b.guest_sax->unparsedEntityDecl) callback(b.guest_ctxt.userData, name, publicId, systemId, notation);
}

static void HostIgnorableWhitespace(void* ctx, const xmlChar* ch, int len) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->ignorableWhitespace) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->ignorableWhitespace(guest_ctx, reinterpret_cast<const uint8_t*>(ch), len);
}

static void HostReference(void* ctx, const xmlChar* name) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->reference) return;
    void* guest_ctx = b->guest_ctxt.userData;
    b->guest_sax->reference(guest_ctx, reinterpret_cast<const uint8_t*>(name));
}

static void HostSerror(void* userData, xmlErrorPtr error) {
    auto* b = static_cast<XmlBinding*>(userData);
    if (!b || !b->guest_sax || !b->guest_sax->serror) return;
    void* guest_ctx = b->guest_ctxt.userData;
    SyncHostErrorToGuest(error, &b->guest_error, b);
    b->guest_sax->serror(guest_ctx, &b->guest_error);
}

static std::string FormatDiagnostic(const char* format, va_list args) {
    va_list measure;
    va_copy(measure, args);
    const int length = std::vsnprintf(nullptr, 0, format, measure);
    va_end(measure);
    if (length < 0) throw std::runtime_error("libxml2: diagnostic formatting failed");
    std::string text(static_cast<std::size_t>(length), '\0');
    std::vsnprintf(text.data(), text.size() + 1, format, args);
    return text;
}

static void HostWarning(void* ctx, const char* msg, ...) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->warning) return;
    void* guest_ctx = b->guest_ctxt.userData;
    va_list args;
    va_start(args, msg);
    const std::string text = FormatDiagnostic(msg, args);
    va_end(args);
    b->guest_sax->warning(guest_ctx, "%s", text.c_str());
}

static void HostError(void* ctx, const char* msg, ...) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->error) return;
    void* guest_ctx = b->guest_ctxt.userData;
    va_list args;
    va_start(args, msg);
    const std::string text = FormatDiagnostic(msg, args);
    va_end(args);
    b->guest_sax->error(guest_ctx, "%s", text.c_str());
}

static void HostFatalError(void* ctx, const char* msg, ...) {
    auto* b = static_cast<XmlBinding*>(ctx);
    if (!b || !b->guest_sax || !b->guest_sax->fatalError) return;
    void* guest_ctx = b->guest_ctxt.userData;
    va_list args;
    va_start(args, msg);
    const std::string text = FormatDiagnostic(msg, args);
    va_end(args);
    b->guest_sax->fatalError(guest_ctx, "%s", text.c_str());
}

static void InitHostSax(NKWebKit::GuestSAXHandler* guest_sax, xmlSAXHandler* host_sax) {
    if (!guest_sax || !host_sax) return;
    host_sax->initialized = guest_sax->initialized;
    host_sax->notationDecl = HostNotationDecl;
    host_sax->attributeDecl = HostAttributeDecl;
    host_sax->elementDecl = HostElementDecl;
    host_sax->unparsedEntityDecl = HostUnparsedEntityDecl;
    if (guest_sax->startElementNs) host_sax->startElementNs = HostStartElementNs;
    if (guest_sax->endElementNs) host_sax->endElementNs = HostEndElementNs;
    if (guest_sax->characters) host_sax->characters = HostCharacters;
    if (guest_sax->cdataBlock) host_sax->cdataBlock = HostCdataBlock;
    if (guest_sax->comment) host_sax->comment = HostComment;
    if (guest_sax->processingInstruction) host_sax->processingInstruction = HostProcessingInstruction;
    if (guest_sax->startDocument) host_sax->startDocument = HostStartDocument;
    if (guest_sax->endDocument) host_sax->endDocument = HostEndDocument;
    if (guest_sax->startElement) host_sax->startElement = HostStartElement;
    if (guest_sax->endElement) host_sax->endElement = HostEndElement;
    if (guest_sax->internalSubset) host_sax->internalSubset = HostInternalSubset;
    if (guest_sax->externalSubset) host_sax->externalSubset = HostExternalSubset;
    if (guest_sax->isStandalone) host_sax->isStandalone = HostIsStandalone;
    if (guest_sax->hasInternalSubset) host_sax->hasInternalSubset = HostHasInternalSubset;
    if (guest_sax->hasExternalSubset) host_sax->hasExternalSubset = HostHasExternalSubset;
    if (guest_sax->getEntity) host_sax->getEntity = HostGetEntity;
    if (guest_sax->getParameterEntity) host_sax->getParameterEntity = HostGetParameterEntity;
    if (guest_sax->entityDecl) host_sax->entityDecl = HostEntityDecl;
    if (guest_sax->ignorableWhitespace) host_sax->ignorableWhitespace = HostIgnorableWhitespace;
    if (guest_sax->reference) host_sax->reference = HostReference;
    if (guest_sax->serror) host_sax->serror = HostSerror;
    if (guest_sax->warning) host_sax->warning = HostWarning;
    if (guest_sax->error) host_sax->error = HostError;
    if (guest_sax->fatalError) host_sax->fatalError = HostFatalError;
}

template <std::size_t Slot>
int HostInputMatch(const char* filename) {
    return g_inputSlots[Slot].match(filename);
}

template <std::size_t Slot>
void* HostInputOpen(const char* filename) {
    return g_inputSlots[Slot].open(filename);
}

template <std::size_t Slot>
int HostInputRead(void* context, char* buffer, int len) {
    return g_inputSlots[Slot].read(context, buffer, len);
}

template <std::size_t Slot>
int HostInputClose(void* context) {
    return g_inputSlots[Slot].close(context);
}

template <std::size_t Slot>
int HostOutputMatch(const char* filename) {
    return g_outputSlots[Slot].match(filename);
}

template <std::size_t Slot>
void* HostOutputOpen(const char* filename) {
    return g_outputSlots[Slot].open(filename);
}

template <std::size_t Slot>
int HostOutputWrite(void* context, const char* buffer, int len) {
    return g_outputSlots[Slot].write(context, buffer, len);
}

template <std::size_t Slot>
int HostOutputClose(void* context) {
    return g_outputSlots[Slot].close(context);
}

struct HostInputTrampolines {
    xmlInputMatchCallback match;
    xmlInputOpenCallback open;
    xmlInputReadCallback read;
    xmlInputCloseCallback close;
};

struct HostOutputTrampolines {
    xmlOutputMatchCallback match;
    xmlOutputOpenCallback open;
    xmlOutputWriteCallback write;
    xmlOutputCloseCallback close;
};

template <std::size_t... Slots>
constexpr std::array<HostInputTrampolines, sizeof...(Slots)> MakeInputTrampolines(std::index_sequence<Slots...>) {
    return {{{HostInputMatch<Slots>, HostInputOpen<Slots>, HostInputRead<Slots>, HostInputClose<Slots>}...}};
}

template <std::size_t... Slots>
constexpr std::array<HostOutputTrampolines, sizeof...(Slots)> MakeOutputTrampolines(std::index_sequence<Slots...>) {
    return {{{HostOutputMatch<Slots>, HostOutputOpen<Slots>, HostOutputWrite<Slots>, HostOutputClose<Slots>}...}};
}

constexpr auto InputTrampolines = MakeInputTrampolines(std::make_index_sequence<XmlInputSlotCount>{});
constexpr auto OutputTrampolines = MakeOutputTrampolines(std::make_index_sequence<XmlOutputSlotCount>{});

constexpr std::size_t kHostPageSize = 4096;

void RequireGuestBytes(const void* source, std::size_t bytes, const char* caller) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (address > std::numeric_limits<std::uintptr_t>::max() - (bytes - 1)) {
        errno = savedErrno;
        GuestFault_nid_no_patch(caller);
    }
    std::array<char, kHostPageSize> chunk{};
    std::size_t offset = 0;
    while (offset < bytes) {
        const auto current = address + offset;
        const std::size_t pageRemain = kHostPageSize - static_cast<std::size_t>(current & (kHostPageSize - 1));
        const std::size_t count = std::min(pageRemain, bytes - offset);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(current), count)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        offset += count;
    }
    errno = savedErrno;
}

void RequireGuestCString(const char* source, const char* caller) {
    const int savedErrno = errno;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    std::array<char, kHostPageSize> chunk{};
    std::size_t offset = 0;
    for (;;) {
        if (address > std::numeric_limits<std::uintptr_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        const auto current = address + offset;
        const std::size_t pageRemain = kHostPageSize - static_cast<std::size_t>(current & (kHostPageSize - 1));
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(current), pageRemain)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        if (std::memchr(chunk.data(), '\0', pageRemain) != nullptr) {
            errno = savedErrno;
            return;
        }
        if (pageRemain > std::numeric_limits<std::size_t>::max() - offset) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        offset += pageRemain;
    }
}

} // namespace

extern "C" {

int64_t APS5_VABI xmlByteConsumed_nid_postfix(NKWebKit::GuestParserCtxt* ctxt) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return 0;
    return static_cast<int64_t>(xmlByteConsumed(b->host_ctxt));
}

NKWebKit::GuestParserCtxt* APS5_VABI xmlCreateMemoryParserCtxt_nid_postfix(const char* buffer, int size) {
    if (buffer && size > 0) RequireGuestBytes(buffer, static_cast<std::size_t>(size), __func__);
    auto b = std::make_unique<XmlBinding>();
    b->host_ctxt = xmlCreateMemoryParserCtxt(buffer, size);
    if (!b->host_ctxt) {
        return nullptr;
    }
    SyncHostToGuest(b.get());
    auto* ret = &b->guest_ctxt;
    std::lock_guard<std::mutex> lock(g_xmlMutex);
    g_xmlBindings.GetOrInsert(ret) = std::move(b);
    return ret;
}

NKWebKit::GuestParserCtxt* APS5_VABI xmlCreatePushParserCtxt_nid_postfix(NKWebKit::GuestSAXHandler* sax, void* user_data, const char* chunk, int size, const char* filename) {
    auto b = std::make_unique<XmlBinding>();
    b->guest_ctxt.userData = sax && user_data ? user_data : &b->guest_ctxt;

    if (sax) {
        auto& handler = b->guest_sax.emplace();
        constexpr auto sax1Size = offsetof(NKWebKit::GuestSAXHandler, _private);
        if (!GuestCopyIn_nid_no_patch(&handler, sax, sax1Size)) throw std::invalid_argument("unreadable XML SAX handler");
        if (handler.initialized == XML_SAX2_MAGIC &&
            !GuestCopyIn_nid_no_patch(&handler._private, &sax->_private, sizeof(*sax) - sax1Size)) {
            throw std::invalid_argument("unreadable XML SAX2 handler");
        }
        b->guest_ctxt.sax = &handler;
        InitHostSax(&handler, &b->host_sax);
        b->host_ctxt = xmlCreatePushParserCtxt(&b->host_sax, b.get(), chunk, size, filename);
    } else {
        b->host_ctxt = xmlCreatePushParserCtxt(nullptr, user_data, chunk, size, filename);
    }

    if (!b->host_ctxt) {
        return nullptr;
    }

    SyncHostToGuest(b.get());

    auto* ret = &b->guest_ctxt;
    std::lock_guard<std::mutex> lock(g_xmlMutex);
    g_xmlBindings.GetOrInsert(ret) = std::move(b);
    return ret;
}

NKWebKit::GuestXmlError* APS5_VABI xmlCtxtGetLastError_nid_postfix(void* ctx) {
    if (!ctx) return nullptr;
    auto* b = RequireBinding(ctx, __func__);
    xmlErrorPtr err = xmlCtxtGetLastError(b->host_ctxt);
    if (!err) return nullptr;
    SyncHostErrorToGuest(err, &b->guest_error, b);
    return &b->guest_error;
}

int APS5_VABI xmlCtxtUseOptions_nid_postfix(NKWebKit::GuestParserCtxt* ctxt, int options) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return -1;
    SyncGuestToHost(b);
    int ret = xmlCtxtUseOptions(b->host_ctxt, options);
    SyncHostToGuest(b);
    return ret;
}

const uint8_t* APS5_VABI xmlDictLookup_nid_postfix(void* dict, const uint8_t* name, int len) {
    if (dict && name) {
        if (len < 0) RequireGuestCString(reinterpret_cast<const char*>(name), __func__);
        else RequireGuestBytes(name, static_cast<std::size_t>(len), __func__);
    }
    return reinterpret_cast<const uint8_t*>(xmlDictLookup(reinterpret_cast<xmlDictPtr>(dict), reinterpret_cast<const xmlChar*>(name), len));
}

void APS5_VABI xmlFreeDoc_nid_postfix(NKWebKit::GuestDoc* cur) {
    if (!cur) return;
    xmlDocPtr host_doc = nullptr;
    std::unique_ptr<NKWebKit::GuestDoc> guest_doc;
    {
        std::lock_guard<std::mutex> lock(g_xmlMutex);
        if (g_docMap.Erase(cur, &host_doc)) {
            g_guestDocs.Erase(host_doc, &guest_doc);
            g_docEntities.Erase(host_doc);
            g_xmlBindings.ForEachValue([host_doc](std::unique_ptr<XmlBinding>& binding) {
                if (binding->host_ctxt && binding->host_ctxt->myDoc == host_doc) {
                    binding->host_ctxt->myDoc = nullptr;
                    binding->guest_ctxt.myDoc = nullptr;
                }
            });
        }
    }
    if (host_doc) {
        xmlFreeDoc(host_doc);
    }
}

void APS5_VABI xmlFreeParserCtxt_nid_postfix(NKWebKit::GuestParserCtxt* ctxt) {
    if (!ctxt) return;
    std::unique_ptr<XmlBinding> b;
    {
        std::lock_guard<std::mutex> lock(g_xmlMutex);
        g_xmlBindings.Erase(ctxt, &b);
    }
    if (b && b->host_ctxt) {
        xmlFreeParserCtxt(b->host_ctxt);
    }
}

NKWebKit::GuestEntity* APS5_VABI xmlGetDocEntity_nid_postfix(const NKWebKit::GuestDoc* doc, const uint8_t* name) {
    xmlDocPtr host_doc = nullptr;
    if (doc) {
        std::lock_guard<std::mutex> lock(g_xmlMutex);
        if (auto* found = g_docMap.Find(doc)) host_doc = *found;
    }
    xmlEntityPtr ent = xmlGetDocEntity(host_doc, reinterpret_cast<const xmlChar*>(name));
    return SyncHostEntityToGuest(ent);
}

NKWebKit::GuestEntity* APS5_VABI xmlGetPredefinedEntity_nid_postfix(const uint8_t* name) {
    xmlEntityPtr ent = xmlGetPredefinedEntity(reinterpret_cast<const xmlChar*>(name));
    return SyncHostEntityToGuest(ent);
}

void APS5_VABI xmlInitParser_nid_postfix() {
    xmlInitParser();
}

int APS5_VABI xmlParseChunk_nid_postfix(NKWebKit::GuestParserCtxt* ctxt, const char* chunk, int size, int terminate) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return -1;
    SyncGuestToHost(b);
    int ret = xmlParseChunk(b->host_ctxt, chunk, size, terminate);
    SyncHostToGuest(b);
    return ret;
}

int APS5_VABI xmlParseContent_nid_postfix(NKWebKit::GuestParserCtxt* ctxt) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return -1;
    SyncGuestToHost(b);
    xmlParseContent(b->host_ctxt);
    SyncHostToGuest(b);
    return 0;
}

int APS5_VABI xmlRegisterInputCallbacks_nid_postfix(NKWebKit::GuestInputMatchCallback matchFunc, NKWebKit::GuestInputOpenCallback openFunc, NKWebKit::GuestInputReadCallback readFunc, NKWebKit::GuestInputCloseCallback closeFunc) {
    std::lock_guard<std::mutex> lock(g_ioMutex);
    if (g_inputSlotsUsed == XmlInputSlotCount) {
        return -1;
    }
    const std::size_t slot = g_inputSlotsUsed;
    g_inputSlots[slot] = {matchFunc, openFunc, readFunc, closeFunc};
    const auto& host = InputTrampolines[slot];
    const int result = xmlRegisterInputCallbacks(matchFunc ? host.match : nullptr, openFunc ? host.open : nullptr,
                                                 readFunc ? host.read : nullptr, closeFunc ? host.close : nullptr);
    if (result < 0) {
        g_inputSlots[slot] = {};
        return result;
    }
    ++g_inputSlotsUsed;
    return result;
}

int APS5_VABI xmlRegisterOutputCallbacks_nid_postfix(NKWebKit::GuestOutputMatchCallback matchFunc, NKWebKit::GuestOutputOpenCallback openFunc, NKWebKit::GuestOutputWriteCallback writeFunc, NKWebKit::GuestOutputCloseCallback closeFunc) {
    std::lock_guard<std::mutex> lock(g_ioMutex);
    if (g_outputSlotsUsed == XmlOutputSlotCount) {
        return -1;
    }
    const std::size_t slot = g_outputSlotsUsed;
    g_outputSlots[slot] = {matchFunc, openFunc, writeFunc, closeFunc};
    const auto& host = OutputTrampolines[slot];
    const int result = xmlRegisterOutputCallbacks(matchFunc ? host.match : nullptr, openFunc ? host.open : nullptr,
                                                  writeFunc ? host.write : nullptr, closeFunc ? host.close : nullptr);
    if (result < 0) {
        g_outputSlots[slot] = {};
        return result;
    }
    ++g_outputSlotsUsed;
    return result;
}

void APS5_VABI xmlSAX2EndDocument_nid_postfix(void* ctx) {
    if (!ctx) return;
    xmlSAX2EndDocument(RequireBinding(ctx, __func__)->host_ctxt);
}

void APS5_VABI xmlSAX2EntityDecl_nid_postfix(void* ctx, const uint8_t* name, int type, const uint8_t* publicId, const uint8_t* systemId, const uint8_t* content) {
    if (!ctx) return;
    xmlSAX2EntityDecl(RequireBinding(ctx, __func__)->host_ctxt, reinterpret_cast<const xmlChar*>(name), type, reinterpret_cast<const xmlChar*>(publicId), reinterpret_cast<const xmlChar*>(systemId), const_cast<xmlChar*>(reinterpret_cast<const xmlChar*>(content)));
}

void APS5_VABI xmlSAX2InternalSubset_nid_postfix(void* ctx, const uint8_t* name, const uint8_t* ExternalID, const uint8_t* SystemID) {
    if (!ctx) return;
    xmlSAX2InternalSubset(RequireBinding(ctx, __func__)->host_ctxt, reinterpret_cast<const xmlChar*>(name), reinterpret_cast<const xmlChar*>(ExternalID), reinterpret_cast<const xmlChar*>(SystemID));
}

void APS5_VABI xmlSAX2StartDocument_nid_postfix(void* ctx) {
    if (!ctx) return;
    xmlSAX2StartDocument(RequireBinding(ctx, __func__)->host_ctxt);
}

void APS5_VABI xmlStopParser_nid_postfix(NKWebKit::GuestParserCtxt* ctxt) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return;
    xmlStopParser(b->host_ctxt);
    SyncHostToGuest(b);
}

uint8_t* APS5_VABI xmlStrdup_nid_postfix(const uint8_t* cur) {
    if (cur) RequireGuestCString(reinterpret_cast<const char*>(cur), __func__);
    return reinterpret_cast<uint8_t*>(xmlStrdup(reinterpret_cast<const xmlChar*>(cur)));
}

uint8_t* APS5_VABI xmlStrndup_nid_postfix(const uint8_t* cur, int len) {
    if (cur && len >= 0) RequireGuestBytes(cur, static_cast<std::size_t>(len), __func__);
    return reinterpret_cast<uint8_t*>(xmlStrndup(reinterpret_cast<const xmlChar*>(cur), len));
}

int APS5_VABI xmlSwitchEncoding_nid_postfix(NKWebKit::GuestParserCtxt* ctxt, int enc) {
    auto* b = FindBinding(ctxt);
    if (!b || !b->host_ctxt) return -1;
    SyncGuestToHost(b);
    int ret = xmlSwitchEncoding(b->host_ctxt, static_cast<xmlCharEncoding>(enc));
    SyncHostToGuest(b);
    return ret;
}

}
