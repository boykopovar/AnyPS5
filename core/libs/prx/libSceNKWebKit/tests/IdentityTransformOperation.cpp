#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "../src/WtfTextAbi.hpp"

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::TextStream;
using OpType = WebCore::LegacyTransformOperationType;
using Identity = WebCore::IdentityTransformOperation;
using Base = WebCore::LegacyTransformOperation;

constexpr std::uint32_t TypeValue(OpType type) {
    return static_cast<std::uint32_t>(type);
}

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "IdentityTransformOperation check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template<typename Function> bool ThrowsInvalid(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename Function>
void RequireNotImplemented(Function&& function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    bool threw = false;
    try {
        function();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
    Require(NotImplementedCalls_nid_no_patch() == before + 1);
}

constexpr auto Create = _ZN7WebCore26IdentityTransformOperation6createEv;
constexpr auto C1 = _ZN7WebCore26IdentityTransformOperationC1Ev;
constexpr auto C2 = _ZN7WebCore26IdentityTransformOperationC2Ev;
constexpr auto D0 = _ZN7WebCore26IdentityTransformOperationD0Ev;
constexpr auto D1 = _ZN7WebCore26IdentityTransformOperationD1Ev;
constexpr auto D2 = _ZN7WebCore26IdentityTransformOperationD2Ev;
constexpr auto CloneOp = _ZNK7WebCore26IdentityTransformOperation5cloneEv;
constexpr auto IsIdentity = _ZNK7WebCore26IdentityTransformOperation10isIdentityEv;
constexpr auto EqualOp = _ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE;
constexpr auto ApplyOp = _ZNK7WebCore26IdentityTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE;
constexpr auto BlendOp = _ZN7WebCore26IdentityTransformOperation5blendEPKNS_18TransformOperationEdb;
constexpr auto DumpOp = _ZNK7WebCore26IdentityTransformOperation4dumpERN3WTF10TextStreamE;

Identity* NewIdentity() {
    Identity* result = reinterpret_cast<Identity*>(std::uintptr_t{0x1234});
    Require(Create(&result) == &result);
    Require(result != nullptr);
    return result;
}

template<typename Function>
Function SlotAs(const Base* object, int index) {
    return reinterpret_cast<Function>(static_cast<void* const*>(object->m_vptr)[index]);
}

void Deref(Base* object) {
    Require(object->m_refCount > 0);
    if (!--object->m_refCount) SlotAs<void (APS5_VABI*)(Base*)>(object, 1)(object);
}

TextStream NewStream() {
    StringBuilder builder{String()};
    builder.shouldCrashOnOverflow = true;
    builder.is8Bit = true;
    TextStream stream{builder};
    stream.formattingFlags = 0;
    stream.multiLineMode = false;
    stream.indent = 0;
    return stream;
}

std::string Release(TextStream& stream) {
    String released = _ZN3WTF10TextStream7releaseEv(&stream);
    std::string result;
    if (!released.impl) return result;
    for (unsigned i = 0; i < released.impl->length; ++i) {
        result.push_back(static_cast<char>(static_cast<const unsigned char*>(released.impl->data)[i]));
    }
    return result;
}

std::string DumpToString(const Identity* self) {
    TextStream stream = NewStream();
    DumpOp(self, stream);
    Require(stream.formattingFlags == 0);
    return Release(stream);
}

void TestConstructors() {
    Identity object{};
    object.m_vptr = nullptr;
    object.m_refCount = 7;
    object.m_type = 0xdeadbeef;
    C1(&object);
    Require(object.m_vptr != nullptr);
    Require(object.m_refCount == 1);
    Require(object.m_type == TypeValue(OpType::Identity) && object.m_type == 20);

    Identity second{};
    C2(&second);
    Require(second.m_vptr == object.m_vptr);
    Require(second.m_refCount == 1 && second.m_type == TypeValue(OpType::Identity));

    D2(&object);
    D1(&object);
    Require(object.m_refCount == 1 && object.m_type == TypeValue(OpType::Identity));
    D2(nullptr);
    D1(nullptr);
}

void TestCreateAndClone() {
    Identity* self = NewIdentity();
    Require(self->m_refCount == 1);
    Require(self->m_type == TypeValue(OpType::Identity));

    Base* cloned = nullptr;
    Require(CloneOp(&cloned, self) == &cloned);
    Require(cloned != nullptr && cloned != self);
    Require(cloned->m_refCount == 1 && cloned->m_type == TypeValue(OpType::Identity));
    Require(cloned->m_vptr == self->m_vptr);

    Base* clonedFromNull = nullptr;
    Require(CloneOp(&clonedFromNull, nullptr) == &clonedFromNull);
    Require(clonedFromNull != nullptr && clonedFromNull->m_type == TypeValue(OpType::Identity));

    D0(clonedFromNull);
    D0(cloned);
    D0(self);
}

void TestQueries() {
    Identity* self = NewIdentity();
    Require(IsIdentity(self));
    Require(IsIdentity(nullptr));

    WebCore::TransformationMatrix matrix;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) matrix.m_matrix[row][column] = row * 4 + column + 0.5;
    const WebCore::TransformationMatrix before = matrix;
    Require(!ApplyOp(self, matrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(std::memcmp(&matrix, &before, sizeof(matrix)) == 0);
    Require(!ApplyOp(nullptr, matrix, WebCore::FloatSize{1.0f, 1.0f}));

    Identity* other = NewIdentity();
    Require(EqualOp(self, *other));
    Require(EqualOp(self, *self));

    Base scale{};
    scale.m_type = TypeValue(OpType::Scale);
    Require(!EqualOp(self, scale));
    Base none{};
    none.m_type = TypeValue(OpType::None);
    Require(!EqualOp(self, none));
    Base wide{};
    wide.m_type = TypeValue(OpType::Identity) | 0x100;
    Require(!EqualOp(self, wide));

    other->m_type = TypeValue(OpType::Translate);
    Require(!EqualOp(self, *other));
    self->m_type = TypeValue(OpType::Translate);
    Require(EqualOp(self, *other));
    self->m_type = TypeValue(OpType::Identity);
    other->m_type = TypeValue(OpType::Identity);

    D0(other);
    D0(self);
}

void TestBlend() {
    Identity* self = NewIdentity();
    Identity* from = NewIdentity();
    Base scale{};
    scale.m_type = TypeValue(OpType::Scale3D);

    Base* result = nullptr;
    Require(BlendOp(&result, self, nullptr, 0.5, false) == &result);
    Require(result == self);
    Require(self->m_refCount == 2);

    Base* fromIdentity = nullptr;
    BlendOp(&fromIdentity, self, from, 0.25, false);
    Require(fromIdentity == self && self->m_refCount == 3);

    Base* fromOther = nullptr;
    BlendOp(&fromOther, self, &scale, 0.75, true);
    Require(fromOther == self && self->m_refCount == 4);
    Require(from->m_refCount == 1);

    Deref(self);
    Deref(self);
    Deref(self);
    Require(self->m_refCount == 1);
    Deref(from);
    Deref(self);
}

void TestDump() {
    Identity* self = NewIdentity();
    Require(DumpToString(self) == "identity");

    TextStream stream = NewStream();
    _ZN3WTF10TextStreamlsEPKc(&stream, "[");
    DumpOp(self, stream);
    _ZN3WTF10TextStreamlsEPKc(&stream, "]");
    Require(Release(stream) == "[identity]");

    const struct {
        std::uint32_t type;
        const char* text;
    } names[] = {
        {0, "scaleX"}, {1, "scaleY"}, {2, "scale"}, {3, "translateX"}, {4, "translateY"}, {5, "translate"},
        {6, "rotate"}, {7, "skewX"}, {8, "skewY"}, {9, "skew"}, {10, "matrix"}, {11, "scaleX"}, {12, "scale3d"},
        {13, "translateZ"}, {14, "translate3d"}, {15, "rotateX"}, {16, "rotateY"}, {17, "rotate3d"},
        {18, "matrix3d"}, {19, "perspective"}, {20, "identity"}, {21, "none"}, {22, ""}, {0x7fffffff, ""},
    };
    for (const auto& name : names) {
        self->m_type = name.type;
        Require(DumpToString(self) == name.text);
    }
    self->m_type = TypeValue(OpType::Identity);
    D0(self);
}

void TestVtableSlots() {
    Identity* self = NewIdentity();
    const WebCore::FloatSize box{200.0f, 100.0f};

    using DtorSlot = void (APS5_VABI*)(Identity*);
    using CloneSlot = Base** (APS5_VABI*)(Base**, const Identity*);
    using EqualSlot = bool (APS5_VABI*)(const Identity*, const Base&);
    using BoolSlot = bool (APS5_VABI*)(const Identity*);
    using ApplySlot = bool (APS5_VABI*)(const Identity*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    using BlendSlot = Base** (APS5_VABI*)(Base**, Identity*, const Base*, double, bool);
    using DumpSlot = void (APS5_VABI*)(const Identity*, TextStream&);

    Base* cloned = nullptr;
    SlotAs<CloneSlot>(self, 2)(&cloned, self);
    Require(cloned != nullptr && cloned != self && cloned->m_type == TypeValue(OpType::Identity));

    Require(SlotAs<EqualSlot>(self, 3)(self, *cloned));
    Require(SlotAs<BoolSlot>(self, 4)(self));
    WebCore::TransformationMatrix matrix;
    Require(!SlotAs<ApplySlot>(self, 5)(self, matrix, box));

    Base* blended = nullptr;
    SlotAs<BlendSlot>(self, 6)(&blended, self, nullptr, 0.5, false);
    Require(blended == self && self->m_refCount == 2);
    Deref(self);

    Require(!SlotAs<BoolSlot>(self, 7)(self));
    Require(SlotAs<BoolSlot>(self, 8)(self));

    TextStream stream = NewStream();
    SlotAs<DumpSlot>(self, 9)(self, stream);
    Require(Release(stream) == "identity");

    SlotAs<DtorSlot>(self, 1)(cloned);
    SlotAs<DtorSlot>(self, 0)(self);
    _ZN3WTF8fastFreeEPv(self);
}

void TestNullThis() {
    TextStream stream = NewStream();
    Base other{};
    other.m_type = TypeValue(OpType::Identity);
    Base* result = nullptr;
    Require(ThrowsInvalid([&] { C1(nullptr); }));
    Require(ThrowsInvalid([&] { C2(nullptr); }));
    Require(ThrowsInvalid([&] { EqualOp(nullptr, other); }));
    Require(ThrowsInvalid([&] { BlendOp(&result, nullptr, nullptr, 0.5, false); }));
    Require(ThrowsInvalid([&] { DumpOp(nullptr, stream); }));
    Require(result == nullptr);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void TestGuestPointers() {
    GuardedPages pages;
    auto* guardOp = reinterpret_cast<Identity*>(pages.Guard());
    auto* roOp = reinterpret_cast<Identity*>(pages.ReadOnly());
    auto* guardBase = reinterpret_cast<const Base*>(pages.Guard());
    auto* guardResult = reinterpret_cast<Identity**>(pages.Guard());
    auto* roResult = reinterpret_cast<Identity**>(pages.ReadOnly());
    auto* guardStream = reinterpret_cast<TextStream*>(pages.Guard());
    auto* roStream = reinterpret_cast<TextStream*>(pages.ReadOnly());

    Identity* valid = NewIdentity();
    TextStream stream = NewStream();
    Base* result = nullptr;

    RequireNotImplemented([&] { C1(guardOp); });
    RequireNotImplemented([&] { C1(roOp); });
    RequireNotImplemented([&] { Create(guardResult); });
    RequireNotImplemented([&] { Create(roResult); });
    RequireNotImplemented([&] { CloneOp(roResult, valid); });
    RequireNotImplemented([&] { EqualOp(guardOp, *valid); });
    RequireNotImplemented([&] { EqualOp(valid, *guardBase); });
    RequireNotImplemented([&] { DumpOp(guardOp, stream); });
    RequireNotImplemented([&] { DumpOp(valid, *guardStream); });
    RequireNotImplemented([&] { DumpOp(valid, *roStream); });
    RequireNotImplemented([&] { BlendOp(roResult, valid, nullptr, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(&result, roOp, nullptr, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(&result, guardOp, nullptr, 0.5, false); });
    Require(valid->m_refCount == 1);
    Require(result == nullptr);

    Require(IsIdentity(guardOp));
    WebCore::TransformationMatrix matrix;
    Require(!ApplyOp(guardOp, *reinterpret_cast<WebCore::TransformationMatrix*>(pages.Guard()),
        *reinterpret_cast<const WebCore::FloatSize*>(pages.Guard())));
    Require(!ApplyOp(valid, matrix, *reinterpret_cast<const WebCore::FloatSize*>(pages.Guard())));
    D2(guardOp);
    D1(guardOp);

    D0(valid);
}

}  // namespace

int main() {
    TestConstructors();
    TestCreateAndClone();
    TestQueries();
    TestBlend();
    TestDump();
    TestVtableSlots();
    TestNullThis();
    TestGuestPointers();
    return 0;
}
