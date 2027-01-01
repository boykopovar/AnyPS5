#include "prx/libSceXml/src/DocumentBuilder.hpp"

#include "prx/libSceXml/src/Document.hpp"
#include "prx/libSceXml/src/DomParser.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace XmlDom {

XmlString ReadGuestStringDescriptor(const XmlString* guest, const char* function);
bool AppendGuestBuffer(std::string& destination, XmlString source);

namespace {

constexpr int ErrorNoMemory = static_cast<int>(0x80850001);
constexpr int ErrorNotInitialized = static_cast<int>(0x80850002);
constexpr int ErrorInvalidParameter = static_cast<int>(0x80850003);
constexpr int AlreadyInitialized = 0x00850003;

constexpr std::array<std::size_t, 15> BlockSizes{80, 440, 84, 84, 84, 104, 200, 72, 1240, 96, 2088, 5304, 2088, 1752, 1752};
constexpr std::array<std::size_t, 15> ReleaseOrder{6, 5, 7, 3, 4, 2, 1, 14, 13, 12, 11, 10, 9, 8, 0};
constexpr std::array<std::size_t, 4> LateFailureReleaseOrder{13, 11, 10, 12};
constexpr std::size_t FirstLateBlock = 9;
constexpr std::size_t DocumentBlockSize = 72;

struct BuilderState {
    XmlMemAllocator* allocator = nullptr;
    void* userData = nullptr;
    std::array<void*, 15> blocks{};
    ParseOptions options{false, true, false};
    ParseOptions documentOptions;
    bool initializeFailed = false;
    bool failed = false;
    bool inProgress = false;
    bool stalledInsideTag = false;
    std::string input;
    std::shared_ptr<Generation> generation;
    void* documentBlock = nullptr;
};

void* LoadHandleImpl(const XmlHandle* self, const char* function) {
    XmlHandle local{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&local, self, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": reading an unreadable object");
    return local.impl;
}

void StoreHandleImpl(XmlHandle* self, void* impl, const char* function) {
    const XmlHandle local{impl};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(self, &local, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": writing to an unwritable object");
}

BuilderState* StateOf(void* impl, const char* function) {
    BuilderState* state = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&state, impl, sizeof(state));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": reading an unreadable builder block");
    return state;
}

void Release(BuilderState* state, std::size_t block) {
    if (state->blocks[block] == nullptr) return;
    state->allocator->vtable->deallocate(state->allocator, state->blocks[block], state->userData);
    state->blocks[block] = nullptr;
}

bool SameOptions(const ParseOptions& a, const ParseOptions& b) {
    return a.resolveEntity == b.resolveEntity && a.skipWhiteSpace == b.skipWhiteSpace && a.skipText == b.skipText;
}

}

int BuilderInitialize(XmlHandle* self, const XmlHandle* initializer) {
    constexpr const char* InitializeFunction = "_ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE";
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder::initialize: null object");
    if (LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder::initialize") != nullptr) return AlreadyInitialized;
    if (initializer == nullptr) return ErrorNotInitialized;
    void* initImpl = LoadHandleImpl(initializer, "sce::Xml::Dom::DocumentBuilder::initialize");
    if (initImpl == nullptr) return ErrorNotInitialized;
    XmlInitParameter parameter{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&parameter, initImpl, sizeof(parameter));
    errno = savedErrno;
    if (!copied) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::initialize: reading an unreadable initializer");
    auto state = std::make_unique<BuilderState>();
    state->allocator = parameter.allocator;
    state->userData = parameter.userData;
    std::size_t block = 0;
    try {
        for (; block < BlockSizes.size(); ++block) {
            state->blocks[block] = state->allocator->vtable->allocate(state->allocator, BlockSizes[block], state->userData);
            if (state->blocks[block] != nullptr) continue;
            if (block == 0) return ErrorNoMemory;
            if (block == 1 || block == 8) GuestFault_nid_no_patch(InitializeFunction);
            if (block < FirstLateBlock) {
                throw std::logic_error("sce::Xml::Dom::DocumentBuilder::initialize: 13.42 keeps a partial engine when allocation " +
                        std::to_string(block + 1) + " fails");
            }
            state->initializeFailed = true;
            break;
        }
    } catch (...) {
        while (block != 0) Release(state.get(), --block);
        throw;
    }
    if (state->initializeFailed) {
        for (std::size_t release : LateFailureReleaseOrder) Release(state.get(), release);
    }
    BuilderState* owned = state.release();
    const int writeErrno = errno;
    const bool wroteBlock = GuestCopyOut_nid_no_patch(owned->blocks[0], &owned, sizeof(owned));
    errno = writeErrno;
    if (!wroteBlock) {
        for (std::size_t release : ReleaseOrder) Release(owned, release);
        delete owned;
        throw std::logic_error("sce::Xml::Dom::DocumentBuilder::initialize: writing to an unwritable builder block");
    }
    try {
        StoreHandleImpl(self, owned->blocks[0], "sce::Xml::Dom::DocumentBuilder::initialize");
    } catch (...) {
        for (std::size_t release : ReleaseOrder) Release(owned, release);
        delete owned;
        throw;
    }
    return owned->initializeFailed ? ErrorNoMemory : 0;
}

void BuilderDestroy(XmlHandle* self) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder::~DocumentBuilder: null object");
    void* impl = LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder::~DocumentBuilder");
    if (impl == nullptr) return;
    BuilderState* state = StateOf(impl, "sce::Xml::Dom::DocumentBuilder::~DocumentBuilder");
    if (state->generation) state->generation->alive = false;
    if (state->documentBlock != nullptr) state->allocator->vtable->deallocate(state->allocator, state->documentBlock, state->userData);
    for (std::size_t block : ReleaseOrder) Release(state, block);
    delete state;
    StoreHandleImpl(self, nullptr, "sce::Xml::Dom::DocumentBuilder::~DocumentBuilder");
}

int BuilderTerminate(XmlHandle* self) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder::terminate: null object");
    if (LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder::terminate") == nullptr) return ErrorNotInitialized;
    BuilderDestroy(self);
    return 0;
}

int BuilderParse(XmlHandle* self, const XmlString* text, bool last) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder::parse: null object");
    void* impl = LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder::parse");
    if (impl == nullptr) return ErrorNotInitialized;
    const XmlString input = ReadGuestStringDescriptor(text, "sce::Xml::Dom::DocumentBuilder::parse");
    if (input.buffer == nullptr || input.size == 0) return ErrorInvalidParameter;
    BuilderState* state = StateOf(impl, "sce::Xml::Dom::DocumentBuilder::parse");
    if (state->initializeFailed) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: parsing after a failed 13.42 initialize is not measured");
    if (state->failed) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: the builder stopped at an unmeasured case; terminate it first");
    if (state->inProgress) {
        if (!AppendGuestBuffer(state->input, input)) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: reading an unreadable buffer");
        if (state->stalledInsideTag) {
            state->failed = true;
            throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: 13.42 resumes a stall inside a tag differently by chunk");
        }
        if (!SameOptions(state->options, state->documentOptions)) {
            state->failed = true;
            throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: options changed during a document");
        }
    } else {
        state->input.clear();
        if (!AppendGuestBuffer(state->input, input)) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::parse: reading an unreadable buffer");
        state->documentOptions = state->options;
        state->stalledInsideTag = false;
        if (state->generation) state->generation->alive = false;
        state->generation = NewGeneration();
        state->generation->allocator = state->allocator;
        state->generation->userData = state->userData;
    }
    ParseResult result;
    try {
        result = Parse(reinterpret_cast<const std::uint8_t*>(state->input.data()), state->input.size(), state->documentOptions, last);
    } catch (...) {
        state->failed = true;
        throw;
    }
    if (state->generation->lent) state->generation->lentBuffers.push_back(std::move(state->generation->buffers));
    state->generation->lent = false;
    state->generation->buffers = std::move(result.buffers);
    state->generation->status = result.status < 0 ? result.status : 0;
    state->stalledInsideTag = result.stalledInsideTag;
    state->inProgress = result.status == StatusInProgress;
    return result.status;
}

XmlHandle* BuilderGetDocument(XmlHandle* result, XmlHandle* self) {
    if (self == nullptr || result == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder::getDocument: null object");
    StoreHandleImpl(result, nullptr, "sce::Xml::Dom::DocumentBuilder::getDocument");
    void* impl = LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder::getDocument");
    if (impl == nullptr) return result;
    BuilderState* state = StateOf(impl, "sce::Xml::Dom::DocumentBuilder::getDocument");
    if (state->initializeFailed) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::getDocument: a document after a failed 13.42 initialize is not measured");
    if (state->failed) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::getDocument: the builder stopped at an unmeasured case; terminate it first");
    if (!state->generation) return result;
    if (state->documentBlock == nullptr) {
        state->documentBlock = state->allocator->vtable->allocate(state->allocator, DocumentBlockSize, state->userData);
        if (state->documentBlock == nullptr) throw std::logic_error("sce::Xml::Dom::DocumentBuilder::getDocument: an allocation failure was not measured");
    }
    DocumentCreate(result, state->allocator, state->userData, state->generation);
    return result;
}

void BuilderSetOption(XmlHandle* self, BuilderOption option, bool value) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::DocumentBuilder: null object");
    void* impl = LoadHandleImpl(self, "sce::Xml::Dom::DocumentBuilder");
    if (impl == nullptr) return;
    BuilderState* state = StateOf(impl, "sce::Xml::Dom::DocumentBuilder");
    switch (option) {
    case BuilderOption::ResolveEntity:
        state->options.resolveEntity = value;
        break;
    case BuilderOption::SkipIgnorableWhiteSpace:
        state->options.skipWhiteSpace = value;
        break;
    case BuilderOption::SkipIgnorableText:
        state->options.skipText = value;
        break;
    }
}

}
