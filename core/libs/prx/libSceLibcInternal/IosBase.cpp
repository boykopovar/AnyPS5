#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/IosBase.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

static_assert(offsetof(GuestLocale::IosBase, exceptions) == 0x14);

constexpr std::int32_t FormatMask = 0xffff;
constexpr std::int32_t BaseDec = 0x10;
constexpr std::int32_t BaseOct = 0x20;
constexpr std::int32_t BaseHex = 0x40;
constexpr std::int32_t BaseField = 0x70;
constexpr std::int32_t IosFailBit = 0x2;
constexpr std::int32_t IosBadBit = 0x4;
constexpr std::int32_t IosStateMask = 0x17;
constexpr int IosStreamError = 1;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite write;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t size) : write(address, size) {
        ok = address != nullptr && write.Open() && GuestWritable_nid_no_patch(address, size);
    }
};

struct FailureGuard {
    LibcException::SystemErrorObject object{};

    FailureGuard(const char* message, const LibcException::ErrorCode& code) {
        _ZNSt8ios_base7failureC1EPKcRKSt10error_code_nid_postfix(&object, message, &code);
    }

    ~FailureGuard() {
        _ZNSt8ios_base7failureD1Ev_nid_no_patch(&object.base);
    }
};

std::int32_t LoadInt32(const void* source, const char* message) {
    if (source == nullptr) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(std::int32_t));
    std::int32_t value = 0;
    if (!GuestReadable_nid_no_patch(source, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) {
        throw std::invalid_argument(message);
    }
    return value;
}

[[noreturn]] void ThrowFailure(const char* message) {
    const LibcException::ErrorCode code{0, IosStreamError, _ZSt17iostream_categoryv_nid_postfix()};
    const FailureGuard failure(message, code);
    _ZNKSt8ios_base7failure8_DoraiseEv_nid_postfix(&failure.object);
}

std::int32_t LoadFlags(const GuestLocale::IosBase* stream, const char* message) {
    std::int32_t flags = 0;
    if (!GuestCopyIn_nid_no_patch(&flags, &stream->flags, sizeof(flags))) throw std::invalid_argument(message);
    return flags;
}

void StoreFlags(GuestLocale::IosBase* stream, std::int32_t flags, const char* message) {
    if (!GuestCopyOut_nid_no_patch(&stream->flags, &flags, sizeof(flags))) throw std::invalid_argument(message);
}

GuestLocale::IosBase* APS5_VABI SetStreamFormatFlags(GuestLocale::IosBase* stream, std::int32_t mask) {
    if (stream == nullptr) throw std::invalid_argument("setiosflags: null stream");
    StoreFlags(stream, (LoadFlags(stream, "setiosflags: unreadable stream") & ~mask) | (mask & FormatMask), "setiosflags: unwritable stream");
    return stream;
}

GuestLocale::IosBase* APS5_VABI ResetStreamFormatFlags(GuestLocale::IosBase* stream, std::int32_t mask) {
    if (stream == nullptr) throw std::invalid_argument("resetiosflags: null stream");
    StoreFlags(stream, LoadFlags(stream, "resetiosflags: unreadable stream") & ~mask, "resetiosflags: unwritable stream");
    return stream;
}

GuestLocale::IosBase* APS5_VABI SetStreamBase(GuestLocale::IosBase* stream, std::int32_t base) {
    if (stream == nullptr) throw std::invalid_argument("setbase: null stream");
    const std::int32_t field = base == 8 ? BaseOct : base == 10 ? BaseDec : base == 16 ? BaseHex : 0;
    StoreFlags(stream, (LoadFlags(stream, "setbase: unreadable stream") & ~BaseField) | field, "setbase: unwritable stream");
    return stream;
}

}

extern "C" {

StreamManipulator APS5_VABI _ZSt11setiosflagsNSt5_IosbIiE9_FmtflagsE_nid_postfix(std::int32_t mask) {
    return {&SetStreamFormatFlags, mask};
}

StreamManipulator APS5_VABI sceLibcInternalResetiosflags_nid_no_patch(std::int32_t mask) {
    return {&ResetStreamFormatFlags, mask};
}
APS5_EXPORT("qMXslRdZVj4", sceLibcInternalResetiosflags_nid_no_patch);

StreamManipulator APS5_VABI sceLibcInternalSetbase_nid_no_patch(std::int32_t base) {
    return {&SetStreamBase, base};
}
APS5_EXPORT("4rrOHCHAV1w", sceLibcInternalSetbase_nid_no_patch);

void APS5_VABI sceLibcInternalIosBaseCompleteDestructor_nid_no_patch(void* self) {
    _ZNSt8ios_baseD2Ev_nid_postfix(static_cast<GuestLocale::IosBase*>(self));
}
APS5_EXPORT("X9D8WWSG3As", sceLibcInternalIosBaseCompleteDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalIosBaseDeletingDestructor_nid_no_patch(void* self) {
    _ZNSt8ios_baseD2Ev_nid_postfix(static_cast<GuestLocale::IosBase*>(self));
    _ZdlPv_nid_no_patch(self);
}
APS5_EXPORT("I5jcbATyIWo", sceLibcInternalIosBaseDeletingDestructor_nid_no_patch);

void APS5_VABI _ZNSt8ios_base5clearENSt5_IosbIiE8_IostateEb_nid_no_patch(GuestLocale::IosBase* self, std::int32_t state, bool reraise) {
    if (self == nullptr) throw std::invalid_argument("ios_base::clear: null stream");
    const std::int32_t exceptions = LoadInt32(&self->exceptions, "ios_base::clear: unreadable stream");
    const std::int32_t nextState = state & IosStateMask;
    {
        const GuestWriteScope stateWrite(&self->state, sizeof(self->state));
        if (!stateWrite.ok || !GuestCopyOut_nid_no_patch(&self->state, &nextState, sizeof(nextState))) {
            throw std::invalid_argument("ios_base::clear: unwritable stream");
        }
    }
    const std::int32_t filteredState = nextState & exceptions;
    if (filteredState == 0) return;
    if (reraise) __cxa_rethrow_nid_no_patch();
    if ((filteredState & IosBadBit) != 0) ThrowFailure("ios_base::badbit set");
    if ((filteredState & IosFailBit) != 0) ThrowFailure("ios_base::failbit set");
    ThrowFailure("ios_base::eofbit set");
}
APS5_EXPORT("QXJCcrXoqpU", _ZNSt8ios_base5clearENSt5_IosbIiE8_IostateEb_nid_no_patch);

}
