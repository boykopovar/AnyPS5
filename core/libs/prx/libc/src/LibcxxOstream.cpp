#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxIosBase;
using GuestLocale::LibcxxLocale;
using GuestLocale::LibcxxLocaleId;
using GuestLocale::LibcxxBasicNumPutVtable;
using GuestLocale::LibcxxBasicPutMethod;
using GuestLocale::LibcxxNumPutVtable;
using GuestLocale::LibcxxWideNumPutVtable;

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t BoolAlpha = 0x1;
constexpr std::uint32_t Fixed = 0x4;
constexpr std::uint32_t Hex = 0x8;
constexpr std::uint32_t Internal = 0x10;
constexpr std::uint32_t Left = 0x20;
constexpr std::uint32_t Oct = 0x40;
constexpr std::uint32_t Scientific = 0x100;
constexpr std::uint32_t ShowBase = 0x200;
constexpr std::uint32_t ShowPoint = 0x400;
constexpr std::uint32_t ShowPos = 0x800;
constexpr std::uint32_t Uppercase = 0x4000;
constexpr std::uint32_t AdjustField = 0xb0;
constexpr std::uint32_t BaseField = 0x4a;
constexpr std::uint32_t FloatField = 0x104;
constexpr std::uint32_t UnitBuffered = 0x2000;
constexpr int StreamError = 1;
constexpr int Eof = -1;
constexpr std::ptrdiff_t VirtualBaseOffsetSlot = -24;

struct BasicIos {
    LibcxxIosBase base;
    void* tie;
    int fill;
};

static_assert(offsetof(BasicIos, tie) == 0x88);
static_assert(offsetof(BasicIos, fill) == 0x90);
static_assert(sizeof(BasicIos) == 0x98);

struct Sentry {
    bool ok;
    void* stream;
};

static_assert(offsetof(Sentry, stream) == 0x8);
static_assert(sizeof(Sentry) == 0x10);

class InaccessibleObject : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

[[noreturn]] void Inaccessible(const char* what) {
    throw InaccessibleObject(what);
}

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) Inaccessible("libc++ ostream: unreadable guest object");
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value)) Inaccessible("libc++ ostream: unwritable guest object");
}

template <typename TChar, typename TMethod>
TMethod Virtual(LibcxxBasicStreambuf<TChar>* buffer, TMethod LibcxxBasicStreambufVtable<TChar>::*slot) {
    if (buffer == nullptr) Inaccessible("libc++ ostream: null stream buffer");
    const auto* vtable = Read(&buffer->vtable);
    if (vtable == nullptr) Inaccessible("libc++ ostream: null stream buffer vtable");
    const auto method = Read(vtable).*slot;
    if (method == nullptr) Inaccessible("libc++ ostream: missing stream buffer virtual function");
    return method;
}

void* AdjustVirtualBase(void* object) {
    if (object == nullptr) Inaccessible("libc++ ostream: null object");
    const auto* vtable = Read(static_cast<const std::byte* const*>(object));
    if (vtable == nullptr) Inaccessible("libc++ ostream: null vtable");
    const auto offset = Read(reinterpret_cast<const std::ptrdiff_t*>(vtable + VirtualBaseOffsetSlot));
    return static_cast<std::byte*>(object) + offset;
}

BasicIos* IosOf(void* stream) {
    return static_cast<BasicIos*>(AdjustVirtualBase(stream));
}

template <typename TChar = char>
LibcxxBasicStreambuf<TChar>* BufferOf(BasicIos* ios) {
    return static_cast<LibcxxBasicStreambuf<TChar>*>(Read(&ios->base.buffer));
}

[[noreturn]] void ThrowFailure(const char* what) {
    const LibcException::LibcxxErrorCode code{StreamError, 0, _ZNSt3__117iostream_categoryEv_nid_postfix()};
    auto* object = static_cast<LibcException::LibcxxSystemErrorObject*>(
        __cxa_allocate_exception_nid_postfix(sizeof(LibcException::LibcxxSystemErrorObject)));
    try {
        _ZNSt3__18ios_base7failureC1EPKcRKNS_10error_codeE_nid_postfix(object, what, &code);
    } catch (...) {
        __cxa_free_exception_nid_postfix(object);
        throw;
    }
    __cxa_throw_nid_postfix(object,
        reinterpret_cast<std::type_info*>(const_cast<LibcException::TypeRecord*>(&_ZTINSt3__18ios_base7failureE_nid_postfix)),
        reinterpret_cast<void (*)(void*)>(&_ZNSt3__18ios_base7failureD1Ev_nid_postfix));
}

void Clear(LibcxxIosBase* ios, std::uint32_t state) {
    if (ios == nullptr) Inaccessible("libc++ ostream: null ios_base");
    const bool buffered = Read(&ios->buffer) != nullptr;
    Write(&ios->state, buffered ? state : state | BadBit);
    if (((state | (buffered ? 0u : BadBit)) & Read(&ios->exceptions)) != 0) ThrowFailure("ios_base::clear");
}

void SetState(BasicIos* ios, std::uint32_t state) {
    Clear(&ios->base, Read(&ios->base.state) | state);
}

void SetBadBitAndConsiderRethrow(BasicIos* ios) {
    Write(&ios->base.state, Read(&ios->base.state) | BadBit);
    if ((Read(&ios->base.exceptions) & BadBit) != 0) throw;
}

void* Flush(void* stream);

bool Prefix(BasicIos* ios) {
    if (Read(&ios->base.state) != 0) return false;
    if (auto* const tie = Read(&ios->tie)) Flush(tie);
    return true;
}

void Suffix(BasicIos* ios) {
    auto* const buffer = BufferOf(ios);
    if (buffer == nullptr || Read(&ios->base.state) != 0 || (Read(&ios->base.flags) & UnitBuffered) == 0 ||
        std::uncaught_exceptions() != 0 || __cxa_uncaught_exception_nid_postfix())
        return;
    try {
        if (Virtual(buffer, &LibcxxStreambufVtable::sync)(buffer) == Eof) SetState(ios, BadBit);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
    }
}

template <typename TChar>
int PutCharacter(LibcxxBasicStreambuf<TChar>* buffer, TChar value) {
    const int widened = static_cast<std::make_unsigned_t<TChar>>(value);
    auto* const current = Read(&buffer->putCurrent);
    if (current == Read(&buffer->putEnd)) return Virtual(buffer, &LibcxxBasicStreambufVtable<TChar>::overflow)(buffer, widened);
    Write(current, value);
    Write(&buffer->putCurrent, current + 1);
    return widened;
}

template <typename TChar>
struct CtypeVtable {
    GuestLocale::LibcxxFacetVtable facet;
    std::uintptr_t classMethods[std::is_same_v<TChar, char> ? 4 : 8];
    TChar (APS5_VABI* widen)(const LibcxxFacet*, char);
    const char* (APS5_VABI* widenRange)(const LibcxxFacet*, const char*, const char*, TChar*);
};

static_assert(offsetof(CtypeVtable<char>, widen) == 0x38 && offsetof(CtypeVtable<char>, widenRange) == 0x40);
static_assert(offsetof(CtypeVtable<char16_t>, widen) == 0x58 && offsetof(CtypeVtable<char16_t>, widenRange) == 0x60);

using StringMethod = void* (APS5_VABI*)(void*, const LibcxxFacet*);

template <typename TChar>
struct NumpunctVtable {
    GuestLocale::LibcxxFacetVtable facet;
    TChar (APS5_VABI* decimalPoint)(const LibcxxFacet*);
    TChar (APS5_VABI* thousandsSep)(const LibcxxFacet*);
    StringMethod grouping;
    StringMethod truename;
    StringMethod falsename;
};

static_assert(offsetof(NumpunctVtable<char>, decimalPoint) == 0x18 && offsetof(NumpunctVtable<char>, falsename) == 0x38);
static_assert(offsetof(NumpunctVtable<char16_t>, decimalPoint) == 0x18 && offsetof(NumpunctVtable<char16_t>, falsename) == 0x38);

template <typename TVtable, typename TMethod>
TMethod FacetVirtual(const LibcxxFacet* facet, TMethod TVtable::*slot) {
    const auto* vtable = reinterpret_cast<const TVtable*>(Read(&facet->vtable));
    if (vtable == nullptr) Inaccessible("libc++ facet: null vtable");
    const auto method = Read(&(vtable->*slot));
    if (method == nullptr) Inaccessible("libc++ facet: missing virtual function");
    return method;
}

class LocaleOf {
public:
    explicit LocaleOf(const LibcxxIosBase* ios) {
        const auto source = Read(&ios->locale);
        if (source.imp == nullptr) Inaccessible("libc++ ios_base: null locale");
        _ZNSt3__16localeC1ERKS0__nid_postfix(&locale, &source);
    }
    ~LocaleOf() { _ZNSt3__16localeD1Ev_nid_postfix(&locale); }
    LocaleOf(const LocaleOf&) = delete;
    LocaleOf& operator=(const LocaleOf&) = delete;
    operator const LibcxxLocale&() const { return locale; }

private:
    LibcxxLocale locale{};
};

template <typename TChar>
LibcxxLocaleId* FacetId(LibcxxLocaleId& narrow, LibcxxLocaleId& wide) {
    return std::is_same_v<TChar, char> ? &narrow : &wide;
}

template <typename TChar>
const LibcxxFacet* Ctype(const LibcxxLocale& locale) {
    return LibcxxProvidedFacet_nid_no_patch(&locale, FacetId<TChar>(_ZNSt3__15ctypeIcE2idE_nid_postfix, _ZNSt3__15ctypeIwE2idE_nid_postfix));
}

template <typename TChar>
const LibcxxFacet* Numpunct(const LibcxxLocale& locale) {
    return LibcxxProvidedFacet_nid_no_patch(&locale, FacetId<TChar>(_ZNSt3__18numpunctIcE2idE_nid_postfix, _ZNSt3__18numpunctIwE2idE_nid_postfix));
}

template <typename TChar>
TChar Widen(const LibcxxFacet* ctype, char value) {
    return ctype == nullptr ? static_cast<TChar>(value) : FacetVirtual(ctype, &CtypeVtable<TChar>::widen)(ctype, value);
}

template <typename TChar>
void Widen(const LibcxxFacet* ctype, const char* first, const char* last, TChar* destination) {
    if (ctype == nullptr)
        std::copy(first, last, destination);
    else
        FacetVirtual(ctype, &CtypeVtable<TChar>::widenRange)(ctype, first, last, destination);
}

template <typename TResult, typename TChar>
std::basic_string<TResult> CallString(const LibcxxFacet* numpunct, StringMethod NumpunctVtable<TChar>::*slot) {
    std::array<std::uint64_t, 3> result{};
    FacetVirtual(numpunct, slot)(result.data(), numpunct);
    const auto* bytes = reinterpret_cast<const unsigned char*>(result.data());
    if ((bytes[0] & 1) == 0) {
        const std::size_t size = bytes[0] >> 1;
        if (size >= (sizeof(result) - 1) / sizeof(TResult)) Inaccessible("libc++ numpunct: invalid short string");
        std::basic_string<TResult> text(size, TResult{});
        std::memcpy(text.data(), bytes + sizeof(TResult), size * sizeof(TResult));
        return text;
    }
    auto* const data = reinterpret_cast<void*>(result[2]);
    std::basic_string<TResult> text;
    try {
        text.assign(result[1], TResult{});
    } catch (...) {
        _ZdlPv_nid_postfix(data);
        throw;
    }
    const bool copied = GuestCopyIn_nid_no_patch(text.data(), data, text.size() * sizeof(TResult));
    _ZdlPv_nid_postfix(data);
    if (!copied) Inaccessible("libc++ numpunct: unreadable long string");
    return text;
}

template <typename TChar>
std::string Grouping(const LibcxxFacet* numpunct) {
    return numpunct == nullptr ? std::string() : CallString<char>(numpunct, &NumpunctVtable<TChar>::grouping);
}

template <typename TChar>
TChar ThousandsSeparator(const LibcxxFacet* numpunct) {
    return numpunct == nullptr ? TChar(',') : FacetVirtual(numpunct, &NumpunctVtable<TChar>::thousandsSep)(numpunct);
}

template <typename TChar>
TChar DecimalPoint(const LibcxxFacet* numpunct) {
    return numpunct == nullptr ? TChar('.') : FacetVirtual(numpunct, &NumpunctVtable<TChar>::decimalPoint)(numpunct);
}

template <typename TChar>
std::basic_string<TChar> BoolName(const LibcxxFacet* numpunct, bool value) {
    if (numpunct == nullptr) {
        const std::string_view name = value ? "true" : "false";
        return {name.begin(), name.end()};
    }
    return CallString<TChar>(numpunct, value ? &NumpunctVtable<TChar>::truename : &NumpunctVtable<TChar>::falsename);
}

template <typename... TArguments>
std::string Format(const std::string& format, TArguments... arguments) {
    std::string text(30, '\0');
    int count = snprintf_nid_postfix(text.data(), text.size(), format.c_str(), arguments...);
    if (count >= 0 && static_cast<std::size_t>(count) >= text.size()) {
        text.resize(static_cast<std::size_t>(count) + 1);
        count = snprintf_nid_postfix(text.data(), text.size(), format.c_str(), arguments...);
    }
    if (count < 0) throw std::runtime_error("libc++ num_put: the number could not be formatted");
    text.resize(static_cast<std::size_t>(count));
    return text;
}

bool HasSign(const std::string& narrow, std::size_t index) {
    return index < narrow.size() && (narrow[index] == '-' || narrow[index] == '+');
}

bool HasHexPrefix(const std::string& narrow, std::size_t index) {
    return narrow.size() - index >= 2 && narrow[index] == '0' && (narrow[index + 1] == 'x' || narrow[index + 1] == 'X');
}

std::size_t IdentifyPadding(const std::string& narrow, std::uint32_t flags) {
    switch (flags & AdjustField) {
    case Internal:
        if (HasSign(narrow, 0)) return 1;
        if (HasHexPrefix(narrow, 0)) return 2;
        return 0;
    case Left:
        return narrow.size();
    default:
        return 0;
    }
}

template <typename TChar>
void AppendWidened(std::basic_string<TChar>& wide, const LibcxxFacet* ctype, const std::string& narrow, std::size_t first, std::size_t last) {
    const auto start = wide.size();
    wide.resize(start + (last - first));
    Widen(ctype, narrow.data() + first, narrow.data() + last, wide.data() + start);
}

template <typename TChar, typename TGroupStarts>
void Group(std::basic_string<TChar>& wide, std::string& narrow, std::size_t first, std::size_t last, const LibcxxFacet* ctype,
    const LibcxxFacet* numpunct, const std::string& grouping, TGroupStarts groupStarts) {
    std::reverse(narrow.begin() + static_cast<std::ptrdiff_t>(first), narrow.begin() + static_cast<std::ptrdiff_t>(last));
    const TChar separator = ThousandsSeparator<TChar>(numpunct);
    unsigned count = 0;
    std::size_t group = 0;
    const auto start = wide.size();
    for (auto index = first; index < last; ++index) {
        if (groupStarts(grouping[group], count)) {
            wide += separator;
            count = 0;
            if (group < grouping.size() - 1) ++group;
        }
        wide += Widen<TChar>(ctype, narrow[index]);
        ++count;
    }
    std::reverse(wide.begin() + static_cast<std::ptrdiff_t>(start), wide.end());
}

template <typename TChar>
std::basic_string<TChar> WidenAndGroupInteger(std::string narrow, std::size_t& pad, const LibcxxLocale& locale) {
    const auto* ctype = Ctype<TChar>(locale);
    const auto* numpunct = Numpunct<TChar>(locale);
    const auto grouping = Grouping<TChar>(numpunct);
    std::basic_string<TChar> wide;
    if (grouping.empty()) {
        AppendWidened(wide, ctype, narrow, 0, narrow.size());
    } else {
        std::size_t first = 0;
        if (HasSign(narrow, first)) wide += Widen<TChar>(ctype, narrow[first++]);
        if (HasHexPrefix(narrow, first)) {
            wide += Widen<TChar>(ctype, narrow[first++]);
            wide += Widen<TChar>(ctype, narrow[first++]);
        }
        Group(wide, narrow, first, narrow.size(), ctype, numpunct, grouping,
            [](char size, unsigned count) { return static_cast<unsigned>(size) > 0 && count == static_cast<unsigned>(size); });
    }
    pad = pad == narrow.size() ? wide.size() : pad;
    return wide;
}

bool IsDigit(char value, bool hex) {
    return (value >= '0' && value <= '9') || (hex && ((value >= 'a' && value <= 'f') || (value >= 'A' && value <= 'F')));
}

template <typename TChar>
std::basic_string<TChar> WidenAndGroupFloating(std::string narrow, std::size_t& pad, const LibcxxLocale& locale) {
    const auto* ctype = Ctype<TChar>(locale);
    const auto* numpunct = Numpunct<TChar>(locale);
    const auto grouping = Grouping<TChar>(numpunct);
    std::basic_string<TChar> wide;
    std::size_t first = 0;
    if (HasSign(narrow, first)) wide += Widen<TChar>(ctype, narrow[first++]);
    const bool hex = HasHexPrefix(narrow, first);
    if (hex) {
        wide += Widen<TChar>(ctype, narrow[first++]);
        wide += Widen<TChar>(ctype, narrow[first++]);
    }
    auto digitsEnd = first;
    while (digitsEnd < narrow.size() && IsDigit(narrow[digitsEnd], hex)) ++digitsEnd;
    if (grouping.empty())
        AppendWidened(wide, ctype, narrow, first, digitsEnd);
    else
        Group(wide, narrow, first, digitsEnd, ctype, numpunct, grouping,
            [](char size, unsigned count) { return size > 0 && count == static_cast<unsigned>(size); });
    auto index = digitsEnd;
    for (; index < narrow.size(); ++index) {
        if (narrow[index] == '.') {
            wide += DecimalPoint<TChar>(numpunct);
            ++index;
            break;
        }
        wide += Widen<TChar>(ctype, narrow[index]);
    }
    AppendWidened(wide, ctype, narrow, index, narrow.size());
    pad = pad == narrow.size() ? wide.size() : pad;
    return wide;
}

template <typename TChar>
bool PutRange(LibcxxBasicStreambuf<TChar>* buffer, const TChar* data, std::int64_t count) {
    return count <= 0 || Virtual(buffer, &LibcxxBasicStreambufVtable<TChar>::xsputn)(buffer, data, count) == count;
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* PadAndOutput(LibcxxBasicStreambuf<TChar>* out, const std::basic_string<TChar>& wide, std::size_t pad, LibcxxIosBase* ios, TChar fill) {
    if (out == nullptr) return out;
    const auto size = static_cast<std::int64_t>(wide.size());
    const auto width = Read(&ios->width);
    const auto padding = width > size ? width - size : 0;
    const auto before = static_cast<std::int64_t>(pad);
    if (!PutRange(out, wide.data(), before)) return nullptr;
    if (padding > 0 && !PutRange(out, std::basic_string<TChar>(static_cast<std::size_t>(padding), fill).data(), padding)) return nullptr;
    if (!PutRange(out, wide.data() + before, size - before)) return nullptr;
    Write(&ios->width, std::int64_t{0});
    return out;
}

template <typename TChar, typename TWiden>
LibcxxBasicStreambuf<TChar>* PutNarrow(LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, const std::string& narrow, TWiden widen) {
    auto pad = IdentifyPadding(narrow, Read(&ios->flags));
    const auto wide = widen(narrow, pad, LocaleOf(ios));
    return PadAndOutput(out, wide, pad, ios, fill);
}

template <typename TChar, typename TValue>
LibcxxBasicStreambuf<TChar>* PutIntegral(LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, TValue value, const char* length) {
    const auto flags = Read(&ios->flags);
    const auto base = flags & BaseField;
    std::string format = "%";
    if ((flags & ShowPos) != 0 && base != Oct && base != Hex && std::is_signed_v<TValue>) format += '+';
    if ((flags & ShowBase) != 0) format += '#';
    format += length;
    if (base == Oct)
        format += 'o';
    else if (base == Hex)
        format += (flags & Uppercase) != 0 ? 'X' : 'x';
    else
        format += std::is_signed_v<TValue> ? 'd' : 'u';
    return PutNarrow(out, ios, fill, Format(format, value), WidenAndGroupInteger<TChar>);
}

char FloatConversion(std::uint32_t flags) {
    const bool uppercase = (flags & Uppercase) != 0;
    switch (flags & FloatField) {
    case Fixed:
        return uppercase ? 'F' : 'f';
    case Scientific:
        return uppercase ? 'E' : 'e';
    case FloatField:
        return uppercase ? 'A' : 'a';
    default:
        return uppercase ? 'G' : 'g';
    }
}

template <typename TChar, typename TValue>
LibcxxBasicStreambuf<TChar>* PutFloating(LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, TValue value, const char* length) {
    const auto flags = Read(&ios->flags);
    const bool precise = (flags & FloatField) != FloatField;
    std::string format = "%";
    if ((flags & ShowPos) != 0) format += '+';
    if ((flags & ShowPoint) != 0) format += '#';
    if (precise) format += ".*";
    format += length;
    format += FloatConversion(flags);
    const auto narrow = precise ? Format(format, static_cast<int>(Read(&ios->precision)), value) : Format(format, value);
    return PutNarrow(out, ios, fill, narrow, WidenAndGroupFloating<TChar>);
}

void APS5_VABI DestroyNumPut(LibcxxFacet* self) {
    _ZNSt3__16locale5facetD2Ev_nid_postfix(self);
}

void APS5_VABI DeleteNumPut(LibcxxFacet*) {
    throw std::invalid_argument("libc++ num_put: the libc facet is not heap allocated");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutBool(const LibcxxFacet* self, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, bool value) {
    if ((Read(&ios->flags) & BoolAlpha) == 0) return FacetVirtual(self, &LibcxxBasicNumPutVtable<TChar>::putUnsignedLong)(self, out, ios, fill, value);
    for (const TChar character : BoolName<TChar>(Numpunct<TChar>(LocaleOf(ios)), value))
        if (out != nullptr && PutCharacter(out, character) == Eof) out = nullptr;
    return out;
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutLong(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, std::int64_t value) {
    return PutIntegral(out, ios, fill, value, "l");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutLongLong(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, std::int64_t value) {
    return PutIntegral(out, ios, fill, value, "ll");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutUnsignedLong(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, std::uint64_t value) {
    return PutIntegral(out, ios, fill, value, "l");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutUnsignedLongLong(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, std::uint64_t value) {
    return PutIntegral(out, ios, fill, value, "ll");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutDouble(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, double value) {
    return PutFloating(out, ios, fill, value, "");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutLongDouble(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, long double value) {
    return PutFloating(out, ios, fill, value, "L");
}

template <typename TChar>
LibcxxBasicStreambuf<TChar>* APS5_VABI PutPointer(const LibcxxFacet*, LibcxxBasicStreambuf<TChar>* out, LibcxxIosBase* ios, TChar fill, const void* value) {
    return PutNarrow(out, ios, fill, Format("%p", value), [](const std::string& narrow, std::size_t& pad, const LibcxxLocale& locale) {
        std::basic_string<TChar> wide;
        AppendWidened(wide, Ctype<TChar>(locale), narrow, 0, narrow.size());
        pad = pad == narrow.size() ? wide.size() : pad;
        return wide;
    });
}

template <typename TChar>
LibcxxFacet& ClassicNumPut() {
    static const LibcException::TypeRecord type{
        _ZTINSt3__16locale5facetE_nid_postfix.vtable,
        std::is_same_v<TChar, char> ? "NSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEEE"
                                    : "NSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEEE",
        &_ZTINSt3__16locale5facetE_nid_postfix,
    };
    struct Vtable {
        std::ptrdiff_t offsetToTop;
        const LibcException::TypeRecord* type;
        LibcxxBasicNumPutVtable<TChar> methods;
    };
    static_assert(offsetof(Vtable, methods) == 2 * sizeof(void*));

    static const Vtable vtable{
        0, &type,
        {
            {DestroyNumPut, DeleteNumPut, _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix},
            PutBool<TChar>,
            PutLong<TChar>,
            PutLongLong<TChar>,
            PutUnsignedLong<TChar>,
            PutUnsignedLongLong<TChar>,
            PutDouble<TChar>,
            PutLongDouble<TChar>,
            PutPointer<TChar>,
        },
    };
    static LibcxxFacet facet{&vtable.methods.facet, 0};
    return facet;
}

void* Flush(void* stream) {
    auto* const ios = IosOf(stream);
    try {
        if (BufferOf(ios) != nullptr) {
            if (Prefix(ios)) {
                auto* const buffer = BufferOf(ios);
                if (Virtual(buffer, &LibcxxStreambufVtable::sync)(buffer) == Eof) SetState(ios, BadBit);
            }
            Suffix(ios);
        }
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        SetBadBitAndConsiderRethrow(ios);
    }
    return stream;
}

template <typename TChar>
const LibcxxFacet* NumPutOf(const LibcxxLocale& locale) {
    return _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(&locale, FacetId<TChar>(_ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix,
        _ZNSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEE2idE_nid_postfix));
}

template <typename TChar>
TChar Fill(BasicIos* ios, const LibcxxLocale& locale) {
    auto fill = Read(&ios->fill);
    if (fill == Eof) {
        fill = Widen<TChar>(Ctype<TChar>(locale), ' ');
        Write(&ios->fill, fill);
    }
    return static_cast<TChar>(fill);
}

template <typename TChar, typename TValue, typename TConvert>
void* Insert(void* stream, LibcxxBasicPutMethod<TChar, TValue> LibcxxBasicNumPutVtable<TChar>::*slot, TConvert convert) {
    auto* const ios = IosOf(stream);
    try {
        if (Prefix(ios)) {
            const TValue value = convert(Read(&ios->base.flags) & BaseField);
            const LocaleOf held(&ios->base);
            const auto* const facet = NumPutOf<TChar>(held);
            const auto put = FacetVirtual(facet, slot);
            const TChar fill = Fill<TChar>(ios, held);
            if (put(facet, BufferOf<TChar>(ios), &ios->base, fill, value) == nullptr) SetState(ios, BadBit | FailBit);
        }
        Suffix(ios);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        SetBadBitAndConsiderRethrow(ios);
    }
    return stream;
}

template <typename TValue>
auto Unchanged(TValue value) {
    return [value](std::uint32_t) { return value; };
}

template <typename TUnsigned, typename TValue>
auto UnsignedInOctOrHex(TValue value) {
    return [value](std::uint32_t base) -> std::int64_t {
        return base == Oct || base == Hex ? static_cast<std::int64_t>(static_cast<TUnsigned>(value)) : value;
    };
}

int CurrentCharacter(LibcxxStreambuf* buffer) {
    const auto* const current = Read(&buffer->getCurrent);
    if (current == Read(&buffer->getEnd)) return Virtual(buffer, &LibcxxStreambufVtable::underflow)(buffer);
    return static_cast<unsigned char>(Read(current));
}

void SkipCharacter(LibcxxStreambuf* buffer) {
    auto* const current = Read(&buffer->getCurrent);
    if (current == Read(&buffer->getEnd)) Virtual(buffer, &LibcxxStreambufVtable::uflow)(buffer);
    else Write(&buffer->getCurrent, current + 1);
}

bool TransferCharacters(LibcxxStreambuf* source, LibcxxStreambuf* destination) {
    bool transferred = false;
    while (CurrentCharacter(source) != Eof) {
        if (destination == nullptr || PutCharacter(destination, static_cast<char>(CurrentCharacter(source))) == Eof) break;
        SkipCharacter(source);
        transferred = true;
    }
    return transferred;
}

void InsertBuffer(BasicIos* ios, LibcxxStreambuf* source) {
    if (source == nullptr) {
        SetState(ios, BadBit);
        return;
    }
    try {
        if (!TransferCharacters(source, BufferOf(ios))) SetState(ios, FailBit);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        Write(&ios->base.state, Read(&ios->base.state) | FailBit);
        if ((Read(&ios->base.exceptions) & FailBit) != 0) throw;
    }
}

void OpenSentry(void* self, void* stream) {
    auto* const sentry = static_cast<Sentry*>(self);
    Write(sentry, Sentry{false, stream});
    if (Prefix(IosOf(stream))) Write(&sentry->ok, true);
}

void CloseSentry(void* self) {
    Suffix(IosOf(Read(&static_cast<const Sentry*>(self)->stream)));
}

template <typename TChar>
void* InsertCharacter(void* self, TChar value) {
    auto* const ios = IosOf(self);
    try {
        if (Prefix(ios)) {
            auto* const buffer = BufferOf<TChar>(ios);
            if (buffer == nullptr || PutCharacter(buffer, value) == Eof) SetState(ios, BadBit);
        }
        Suffix(ios);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        SetBadBitAndConsiderRethrow(ios);
    }
    return self;
}

void* WriteCharacters(void* self, const void* data, std::int64_t count) {
    auto* const ios = IosOf(self);
    try {
        if (Prefix(ios) && count != 0) {
            auto* const buffer = BufferOf(ios);
            if (Virtual(buffer, &LibcxxStreambufVtable::xsputn)(buffer, static_cast<const char*>(data), count) != count) SetState(ios, BadBit);
        }
        Suffix(ios);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        SetBadBitAndConsiderRethrow(ios);
    }
    return self;
}

}

extern "C" GuestLocale::LibcxxFacet* LibcxxNumPutFacet_nid_no_patch() {
    return &ClassicNumPut<char>();
}

extern "C" GuestLocale::LibcxxFacet* LibcxxWideNumPutFacet_nid_no_patch() {
    return &ClassicNumPut<char16_t>();
}

extern "C" {

void APS5_VABI _ZNSt3__18ios_base5clearEj_nid_postfix(void* self, std::uint32_t state) {
    Clear(static_cast<LibcxxIosBase*>(self), state);
}

void APS5_VABI _ZNSt3__114basic_ofstreamIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(void* self, const char* path, std::uint32_t mode) {
    constexpr std::uint32_t Out = 0x10;
    constexpr std::uint32_t FailBit = 0x4;
    constexpr std::ptrdiff_t FilebufOffset = 0x08;
    auto* const ios = IosOf(self);
    (void)Read(&ios->base.buffer);
    (void)Read(&ios->base.exceptions);
    Write(&ios->base.state, Read(&ios->base.state));
    auto* const filebuf = static_cast<std::byte*>(self) + FilebufOffset;
    const bool opened = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(filebuf, path, mode | Out) != nullptr;
    if (opened) Clear(&ios->base, 0);
    else SetState(ios, FailBit);
}

void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3__nid_postfix(void* self, void* stream) {
    OpenSentry(self, stream);
}

void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev_nid_postfix(void* self) {
    CloseSentry(self);
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE3putEc_nid_postfix(void* self, char value) {
    return InsertCharacter(self, value);
}

void APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryC1ERS3__nid_postfix(void* self, void* stream) {
    OpenSentry(self, stream);
}

void APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryD1Ev_nid_postfix(void* self) {
    CloseSentry(self);
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE3putEw_nid_postfix(void* self, char16_t value) {
    return InsertCharacter(self, value);
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5writeEPKcl_nid_postfix(void* self, const char* data, std::int64_t count) {
    return WriteCharacters(self, data, count);
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE5writeEPKwl_nid_postfix(void* self, const char16_t* data, std::int64_t count) {
    return WriteCharacters(self, data, count);
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5flushEv_nid_postfix(void* self) {
    return Flush(self);
}

void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(IosOf(self));
}

void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(void*, const void* const*) {}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEb_nid_postfix(void* self, bool value) {
    return Insert(self, &LibcxxNumPutVtable::putBool, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEPKv_nid_postfix(void* self, const void* value) {
    return Insert(self, &LibcxxNumPutVtable::putPointer, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEs_nid_postfix(void* self, short value) {
    return Insert(self, &LibcxxNumPutVtable::putLong, UnsignedInOctOrHex<unsigned short>(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEt_nid_postfix(void* self, unsigned short value) {
    return Insert(self, &LibcxxNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEi_nid_postfix(void* self, int value) {
    return Insert(self, &LibcxxNumPutVtable::putLong, UnsignedInOctOrHex<unsigned int>(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEj_nid_postfix(void* self, unsigned int value) {
    return Insert(self, &LibcxxNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEl_nid_postfix(void* self, std::int64_t value) {
    return Insert(self, &LibcxxNumPutVtable::putLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEm_nid_postfix(void* self, std::uint64_t value) {
    return Insert(self, &LibcxxNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEx_nid_postfix(void* self, std::int64_t value) {
    return Insert(self, &LibcxxNumPutVtable::putLongLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEy_nid_postfix(void* self, std::uint64_t value) {
    return Insert(self, &LibcxxNumPutVtable::putUnsignedLongLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEf_nid_postfix(void* self, float value) {
    return Insert(self, &LibcxxNumPutVtable::putDouble, Unchanged(static_cast<double>(value)));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEd_nid_postfix(void* self, double value) {
    return Insert(self, &LibcxxNumPutVtable::putDouble, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEb_nid_postfix(void* self, bool value) {
    return Insert(self, &LibcxxWideNumPutVtable::putBool, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEPKv_nid_postfix(void* self, const void* value) {
    return Insert(self, &LibcxxWideNumPutVtable::putPointer, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEs_nid_postfix(void* self, short value) {
    return Insert(self, &LibcxxWideNumPutVtable::putLong, UnsignedInOctOrHex<unsigned short>(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEt_nid_postfix(void* self, unsigned short value) {
    return Insert(self, &LibcxxWideNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEi_nid_postfix(void* self, int value) {
    return Insert(self, &LibcxxWideNumPutVtable::putLong, UnsignedInOctOrHex<unsigned int>(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEj_nid_postfix(void* self, unsigned int value) {
    return Insert(self, &LibcxxWideNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEl_nid_postfix(void* self, std::int64_t value) {
    return Insert(self, &LibcxxWideNumPutVtable::putLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEm_nid_postfix(void* self, std::uint64_t value) {
    return Insert(self, &LibcxxWideNumPutVtable::putUnsignedLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEx_nid_postfix(void* self, std::int64_t value) {
    return Insert(self, &LibcxxWideNumPutVtable::putLongLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEy_nid_postfix(void* self, std::uint64_t value) {
    return Insert(self, &LibcxxWideNumPutVtable::putUnsignedLongLong, Unchanged(value));
}

void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEPNS_15basic_streambufIcS2_EE_nid_postfix(void* self, void* source) {
    auto* const ios = IosOf(self);
    try {
        if (Prefix(ios)) InsertBuffer(ios, static_cast<LibcxxStreambuf*>(source));
        Suffix(ios);
    } catch (const InaccessibleObject&) {
        throw;
    } catch (...) {
        SetBadBitAndConsiderRethrow(ios);
    }
    return self;
}

void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(AdjustVirtualBase(self));
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(AdjustVirtualBase(self));
}

extern constinit const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix {
    0x08,
    {0, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -0x08,
    {-0x08, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

constinit const std::array<const void*, 2> _ZTTNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix {
    &_ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors,
    &_ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors,
};

extern const void* const _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix[];

extern const LibcException::TypeRecord _ZTINSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 2,
    "NSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix),
};

}

namespace {

constexpr std::ptrdiff_t OfstreamFilebufOffset = 0x08;
constexpr std::ptrdiff_t OfstreamIosOffset = 0x1a0;

void APS5_VABI OfstreamDestroy(void* self) {
    if (self == nullptr) Inaccessible("libc++ ofstream: null object");
    auto* const bytes = static_cast<std::byte*>(self);
    const void* const primaryVptr = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors;
    const void* const secondaryVptr = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors;
    Write(reinterpret_cast<const void**>(bytes), primaryVptr);
    Write(reinterpret_cast<const void**>(bytes + OfstreamIosOffset), secondaryVptr);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(bytes + OfstreamFilebufOffset);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(bytes + OfstreamIosOffset);
}

void APS5_VABI OfstreamDelete(void* self) {
    OfstreamDestroy(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI OfstreamVirtualDestroy(void* self) {
    OfstreamDestroy(AdjustVirtualBase(self));
}

void APS5_VABI OfstreamVirtualDelete(void* self) {
    OfstreamDelete(AdjustVirtualBase(self));
}

constinit const GuestLocale::VirtualIosStreamVtable OfstreamOstreamConstructionVtable {
    OfstreamIosOffset,
    {0, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -OfstreamIosOffset,
    {-OfstreamIosOffset, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

}

extern "C" {

constinit const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    OfstreamIosOffset,
    {0, &_ZTINSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix, {OfstreamDestroy, OfstreamDelete}},
    -OfstreamIosOffset,
    {-OfstreamIosOffset, &_ZTINSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix, {OfstreamVirtualDestroy, OfstreamVirtualDelete}},
};

constinit const std::array<const void*, 4> _ZTTNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors,
    &OfstreamOstreamConstructionVtable.primary.destructors,
    &OfstreamOstreamConstructionVtable.secondary.destructors,
    &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors,
};

}
