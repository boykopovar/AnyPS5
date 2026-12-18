#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WtfAbi::ExternalStringFreeCallableWrapper;
using NKWebKit::WtfAbi::ExternalStringFreeCallableWrapperVtable;
using NKWebKit::WtfAbi::ExternalStringFreeFunction;
using NKWebKit::WtfAbi::ExternalStringImpl;
using NKWebKit::WtfAbi::ExternalStringImplRef;
using NKWebKit::WtfAbi::Release;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ExternalStringImpl check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct FreeEvent {
    enum Kind {
        Call,
        CompleteDestructor,
        DeletingDestructor
    };
    Kind kind;
    ExternalStringImpl* impl;
    void* buffer;
    unsigned bufferSize;
};

struct RecordingWrapper {
    ExternalStringFreeCallableWrapper base;
    std::vector<FreeEvent>* events;
};

RecordingWrapper* Self(ExternalStringFreeCallableWrapper* wrapper) {
    return reinterpret_cast<RecordingWrapper*>(wrapper);
}

void APS5_VABI CompleteDestructor(ExternalStringFreeCallableWrapper* wrapper) {
    Self(wrapper)->events->push_back({FreeEvent::CompleteDestructor, nullptr, nullptr, 0});
}

void APS5_VABI DeletingDestructor(ExternalStringFreeCallableWrapper* wrapper) {
    Self(wrapper)->events->push_back({FreeEvent::DeletingDestructor, nullptr, nullptr, 0});
}

void APS5_VABI CallFree(ExternalStringFreeCallableWrapper* wrapper, ExternalStringImpl* impl, void* buffer, unsigned bufferSize) {
    Self(wrapper)->events->push_back({FreeEvent::Call, impl, buffer, bufferSize});
}

const ExternalStringFreeCallableWrapperVtable s_vtable{CompleteDestructor, DeletingDestructor, CallFree};

template<typename Exception, typename Fn>
void RequireThrows(Fn fn) {
    bool threw = false;
    try {
        fn();
    } catch (const Exception&) {
        threw = true;
    }
    Require(threw);
}

void TestCreate8Bit() {
    static const unsigned char buffer[] = "hello external";
    constexpr unsigned length = sizeof(buffer) - 1;
    std::vector<FreeEvent> events;
    RecordingWrapper wrapper{{&s_vtable}, &events};
    ExternalStringFreeFunction freeFn{&wrapper.base};

    ExternalStringImpl* rawImpl = nullptr;
    {
        ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer, length, &freeFn);
        Require(freeFn.callableWrapper == nullptr);
        rawImpl = ref.Get();
        Require(rawImpl != nullptr);
        Require(rawImpl->base.refCount == 2U);
        Require(rawImpl->base.length == length);
        Require(rawImpl->base.data == buffer);
        Require((rawImpl->base.hashAndFlags & 0xFFU) == 7U);
        Require((rawImpl->base.hashAndFlags & 3U) == 3U);
        Require((rawImpl->base.hashAndFlags & 4U) != 0U);
        Require((rawImpl->base.hashAndFlags & 48U) == 0U);
        Require(_ZNK3WTF10StringImpl11sizeInBytesEv(&rawImpl->base) == sizeof(StringImpl) + length);
        Require(_ZN3WTF5equalEPKNS_10StringImplEPKhj(&rawImpl->base, buffer, length));
        Require(_ZN3WTF10StringImpl19characterStartingAtEj(&rawImpl->base, 1) == 'e');
        const unsigned hash = _ZNK3WTF10StringImpl12hashSlowCaseEv(&rawImpl->base);
        Require(hash != 0U);
        Require((rawImpl->base.hashAndFlags >> 8) == hash);
        Require((rawImpl->base.hashAndFlags & 0xFFU) == 7U);

        {
            ExternalStringImplRef copy(ref);
            Require(rawImpl->base.refCount == 4U);
            Require(events.empty());
        }
        Require(rawImpl->base.refCount == 2U);
        Require(events.empty());
    }

    Require(events.size() == 2U);
    Require(events[0].kind == FreeEvent::Call);
    Require(events[0].impl == rawImpl);
    Require(events[0].buffer == buffer);
    Require(events[0].bufferSize == sizeof(StringImpl) + length);
    Require(events[1].kind == FreeEvent::DeletingDestructor);
}

void TestCreate16Bit() {
    static const char16_t buffer[] = {u'h', u'\u00e9', char16_t(0xD83D), char16_t(0xDE00), u'!'};
    constexpr unsigned length = sizeof(buffer) / sizeof(buffer[0]);
    std::vector<FreeEvent> events;
    RecordingWrapper wrapper{{&s_vtable}, &events};
    ExternalStringFreeFunction freeFn{&wrapper.base};

    ExternalStringImpl* rawImpl = nullptr;
    {
        ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer, length, &freeFn);
        Require(freeFn.callableWrapper == nullptr);
        rawImpl = ref.Get();
        Require(rawImpl != nullptr);
        Require(rawImpl->base.refCount == 2U);
        Require(rawImpl->base.length == length);
        Require(rawImpl->base.data == buffer);
        Require((rawImpl->base.hashAndFlags & 0xFFU) == 3U);
        Require((rawImpl->base.hashAndFlags & 3U) == 3U);
        Require((rawImpl->base.hashAndFlags & 4U) == 0U);
        Require((rawImpl->base.hashAndFlags & 48U) == 0U);
        Require(_ZNK3WTF10StringImpl11sizeInBytesEv(&rawImpl->base) == sizeof(StringImpl) + length * 2U);
        Require(_ZN3WTF5equalEPKNS_10StringImplEPKDsj(&rawImpl->base, buffer, length));
        Require(_ZN3WTF10StringImpl19characterStartingAtEj(&rawImpl->base, 1) == 0x00E9);
        Require(_ZN3WTF10StringImpl19characterStartingAtEj(&rawImpl->base, 2) == 0x1F600);
        Require(events.empty());
    }

    Require(events.size() == 2U);
    Require(events[0].kind == FreeEvent::Call);
    Require(events[0].impl == rawImpl);
    Require(events[0].buffer == buffer);
    Require(events[0].bufferSize == sizeof(StringImpl) + length * 2U);
    Require(events[1].kind == FreeEvent::DeletingDestructor);
}

void TestEmptyNonNullBuffer() {
    static const unsigned char buffer8[] = "";
    static const char16_t buffer16[] = u"";

    {
        std::vector<FreeEvent> events;
        RecordingWrapper wrapper{{&s_vtable}, &events};
        ExternalStringFreeFunction freeFn{&wrapper.base};
        ExternalStringImpl* rawImpl = nullptr;
        {
            ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer8, 0U, &freeFn);
            rawImpl = ref.Get();
            Require(rawImpl != nullptr);
            Require(rawImpl->base.length == 0U);
            Require(rawImpl->base.data == buffer8);
            Require((rawImpl->base.hashAndFlags & 0xFFU) == 7U);
        }
        Require(events.size() == 2U);
        Require(events[0].kind == FreeEvent::Call);
        Require(events[0].impl == rawImpl);
        Require(events[0].buffer == buffer8);
        Require(events[0].bufferSize == sizeof(StringImpl));
        Require(events[1].kind == FreeEvent::DeletingDestructor);
    }

    {
        std::vector<FreeEvent> events;
        RecordingWrapper wrapper{{&s_vtable}, &events};
        ExternalStringFreeFunction freeFn{&wrapper.base};
        ExternalStringImpl* rawImpl = nullptr;
        {
            ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, 0U, &freeFn);
            rawImpl = ref.Get();
            Require(rawImpl != nullptr);
            Require(rawImpl->base.length == 0U);
            Require(rawImpl->base.data == buffer16);
            Require((rawImpl->base.hashAndFlags & 0xFFU) == 3U);
        }
        Require(events.size() == 2U);
        Require(events[0].kind == FreeEvent::Call);
        Require(events[0].impl == rawImpl);
        Require(events[0].buffer == buffer16);
        Require(events[0].bufferSize == sizeof(StringImpl));
        Require(events[1].kind == FreeEvent::DeletingDestructor);
    }
}

void TestSharedSubstringLifetime() {
    static const unsigned char buffer[] = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    constexpr unsigned length = sizeof(buffer) - 1;
    std::vector<FreeEvent> events;
    RecordingWrapper wrapper{{&s_vtable}, &events};
    ExternalStringFreeFunction freeFn{&wrapper.base};

    ExternalStringImpl* rawImpl = nullptr;
    {
        String slice;
        {
            ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer, length, &freeFn);
            rawImpl = ref.Get();
            String whole(reinterpret_cast<StringImpl*>(ref.Leak()));
            slice = _ZNK3WTF6String20substringSharingImplEjj(&whole, 4U, 24U);
            Require(slice.impl != nullptr);
            Require((slice.impl->hashAndFlags & 3U) == 2U);
            Require(rawImpl->base.refCount == 4U);
        }
        Require(events.empty());
        Require(rawImpl->base.refCount == 2U);
        Require(_ZN3WTF5equalEPKNS_10StringImplEPKhj(slice.impl, buffer + 4U, 24U));
    }
    Require(events.size() == 2U);
    Require(events[0].kind == FreeEvent::Call);
    Require(events[0].impl == rawImpl);
    Require(events[0].buffer == buffer);
    Require(events[0].bufferSize == sizeof(StringImpl) + length);
    Require(events[1].kind == FreeEvent::DeletingDestructor);
}

void TestErrorCases() {
    static const unsigned char buffer8[] = "abc";
    static const char16_t buffer16[] = u"abc";
    std::vector<FreeEvent> events;
    RecordingWrapper wrapper{{&s_vtable}, &events};
    ExternalStringFreeFunction freeFn{&wrapper.base};
    ExternalStringFreeFunction emptyFn{nullptr};

    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer8, 3U, nullptr);
    });
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, 3U, nullptr);
    });
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer8, 3U, &emptyFn);
    });
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, 3U, &emptyFn);
    });
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(nullptr, 3U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(nullptr, 0U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(nullptr, 3U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::invalid_argument>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(nullptr, 0U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::length_error>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer8, 0x80000000U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::length_error>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, 0x7FFFFFF4U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    RequireThrows<std::length_error>([&] {
        _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, 0x80000000U, &freeFn);
    });
    Require(freeFn.callableWrapper == &wrapper.base);
    Require(events.empty());
}

void TestMaxLengthBoundaries() {
    static const unsigned char buffer8[] = "x";
    static const char16_t buffer16[] = u"x";

    {
        constexpr unsigned max8BitLength = 0x7FFFFFFFU;
        std::vector<FreeEvent> events;
        RecordingWrapper wrapper{{&s_vtable}, &events};
        ExternalStringFreeFunction freeFn{&wrapper.base};
        ExternalStringImpl* rawImpl = nullptr;
        {
            ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(buffer8, max8BitLength, &freeFn);
            rawImpl = ref.Get();
            Require(rawImpl != nullptr);
            Require(rawImpl->base.length == max8BitLength);
            Require(_ZNK3WTF10StringImpl11sizeInBytesEv(&rawImpl->base) == sizeof(StringImpl) + std::size_t(max8BitLength));
        }
        Require(events.size() == 2U);
        Require(events[0].kind == FreeEvent::Call);
        Require(events[0].impl == rawImpl);
        Require(events[0].buffer == buffer8);
        Require(events[0].bufferSize == static_cast<unsigned>(sizeof(StringImpl) + std::size_t(max8BitLength)));
        Require(events[1].kind == FreeEvent::DeletingDestructor);
    }

    {
        constexpr unsigned max16BitLength = 0x7FFFFFF3U;
        std::vector<FreeEvent> events;
        RecordingWrapper wrapper{{&s_vtable}, &events};
        ExternalStringFreeFunction freeFn{&wrapper.base};
        ExternalStringImpl* rawImpl = nullptr;
        {
            ExternalStringImplRef ref = _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(buffer16, max16BitLength, &freeFn);
            rawImpl = ref.Get();
            Require(rawImpl != nullptr);
            Require(rawImpl->base.length == max16BitLength);
            Require(_ZNK3WTF10StringImpl11sizeInBytesEv(&rawImpl->base) == sizeof(StringImpl) + std::size_t(max16BitLength) * 2U);
        }
        Require(events.size() == 2U);
        Require(events[0].kind == FreeEvent::Call);
        Require(events[0].impl == rawImpl);
        Require(events[0].buffer == buffer16);
        Require(events[0].bufferSize == static_cast<unsigned>(sizeof(StringImpl) + std::size_t(max16BitLength) * 2U));
        Require(events[1].kind == FreeEvent::DeletingDestructor);
    }
}

}  // namespace

int main() {
    TestCreate8Bit();
    TestCreate16Bit();
    TestEmptyNonNullBuffer();
    TestSharedSubstringLifetime();
    TestErrorCases();
    TestMaxLengthBoundaries();
    return 0;
}
