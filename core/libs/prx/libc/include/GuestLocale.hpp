#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTLOCALE_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTLOCALE_HPP

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include "general/VabiMacros.hpp"

struct GuestTm;

namespace GuestLocale {

struct LocinfoStorage {
    alignas(std::uint64_t) unsigned char bytes[64];
};

struct SceV2Locinfo {
    std::uint64_t reserved;
    const char* name;
    const char* classicName;
};

struct Facet;

struct FacetVtable {
    void (APS5_VABI *destroy)(Facet* self);
    void (APS5_VABI *deleteObject)(Facet* self);
    void (APS5_VABI *retain)(Facet* self);
    Facet* (APS5_VABI *release)(Facet* self);
};

struct Facet {
    const FacetVtable* vtable;
    std::uint32_t references;
    std::uint32_t reserved;
};

struct LibcxxFacet;

struct LibcxxFacetVtable {
    void (APS5_VABI *destroy)(LibcxxFacet* self);
    void (APS5_VABI *deleteObject)(LibcxxFacet* self);
    void (APS5_VABI *onZeroShared)(LibcxxFacet* self);
};

struct LibcxxFacet {
    const LibcxxFacetVtable* vtable;
    std::int64_t sharedOwners;
};

struct LibcxxLocaleId {
    std::uint64_t flag;
    std::int32_t id;
};

static_assert(sizeof(LibcxxFacet) == 0x10);
static_assert(offsetof(LibcxxLocaleId, id) == 0x8);
static_assert(sizeof(LibcxxLocaleId) == 0x10);

struct LibcxxLocaleImp;

struct LibcxxLocale {
    LibcxxLocaleImp* imp;
};

static_assert(sizeof(LibcxxLocale) == 0x8);

using LibcxxIosCallback = void (APS5_VABI*)(int event, void* stream, int index);

struct LibcxxIosBase {
    const void* vtable;
    std::uint32_t flags;
    std::int64_t precision;
    std::int64_t width;
    std::uint32_t state;
    std::uint32_t exceptions;
    void* buffer;
    LibcxxLocale locale;
    const LibcxxIosCallback* callbacks;
    const int* callbackIndexes;
    std::uint64_t callbackCount;
    std::uint64_t callbackCapacity;
    void* integers;
    std::uint64_t integerCount;
    std::uint64_t integerCapacity;
    void* pointers;
    std::uint64_t pointerCount;
    std::uint64_t pointerCapacity;
};

static_assert(offsetof(LibcxxIosBase, precision) == 0x10);
static_assert(offsetof(LibcxxIosBase, state) == 0x20);
static_assert(offsetof(LibcxxIosBase, buffer) == 0x28);
static_assert(offsetof(LibcxxIosBase, locale) == 0x30);
static_assert(offsetof(LibcxxIosBase, callbackCount) == 0x48);
static_assert(offsetof(LibcxxIosBase, integers) == 0x58);
static_assert(offsetof(LibcxxIosBase, pointers) == 0x70);
static_assert(sizeof(LibcxxIosBase) == 0x88);

struct CtypeFacet {
    Facet base;
    const std::int16_t* classification;
    const std::int16_t* lower;
    const std::int16_t* upper;
    std::int32_t deleteTable;
    std::uint32_t reserved;
};

static_assert(offsetof(CtypeFacet, lower) == 0x18);
static_assert(offsetof(CtypeFacet, upper) == 0x20);
static_assert(sizeof(CtypeFacet) == 0x30);

struct TimeInfo {
    const char* amPm;
    const char* days;
    const char* abbreviatedDays;
    const char* fullDays;
    const char* months;
    const char* abbreviatedMonths;
    const char* fullMonths;
    const char* formats;
    const char* dateTimeFormat;
    const char* dateFormat;
    const char* timeFormat;
    const char* timeFormatAmPm;
    const char* eraFormats;
    const char* eraDateTimeFormat;
    const char* eraDateFormat;
    const char* eraTimeFormat;
    const char* eraTimeFormatAmPm;
    const char* era;
    const char* alternativeDigits;
    const char* daylightSaving;
    const char* timeZone;
};

struct Implementation {
    Facet base;
    Facet** facets;
    std::uint64_t facetCount;
    std::uint32_t category;
    bool transparent;
    const char* name;
};

struct String {
    std::uint64_t reserved;
    union {
        char buffer[16];
        char* pointer;
    };
    std::uint64_t size;
    std::uint64_t capacity;
};

constexpr std::size_t StringInlineCapacity = 15;
constexpr std::size_t StringCapacityMask = 15;

void* AllocateStringStorage(std::size_t bytes);
void ReleaseStringStorage(String& string);

struct CollateFacet {
    Facet base;
    const void* collation;
    const void* wideCollation;
};

struct CollateVtable {
    FacetVtable facet;
    int (APS5_VABI *compare)(const CollateFacet* self, const char* first1, const char* last1, const char* first2, const char* last2);
    String* (APS5_VABI *transform)(String* result, const CollateFacet* self, const char* first, const char* last);
    std::int64_t (APS5_VABI *hash)(const CollateFacet* self, const char* first, const char* last);
};

struct CodecvtVtable {
    FacetVtable facet;
    bool (APS5_VABI *alwaysNoconv)(const Facet* self);
    int (APS5_VABI *maxLength)(const Facet* self);
    int (APS5_VABI *encoding)(const Facet* self);
    int (APS5_VABI *in)(Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first3, char* last3, char** next3);
    int (APS5_VABI *out)(Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first3, char* last3, char** next3);
    int (APS5_VABI *unshift)(Facet* self, std::uint64_t* state, char* first3, char* last3, char** next3);
    std::size_t (APS5_VABI *length)(Facet* self, std::uint64_t* state, const char* first1, const char* last1, std::size_t count);
};

struct NumpunctFacet {
    Facet base;
    const char* grouping;
    char decimalPoint;
    char thousandsSep;
    const char* falsename;
    const char* truename;
};

struct NumpunctVtable {
    FacetVtable facet;
    char (APS5_VABI *decimalPoint)(const NumpunctFacet* self);
    char (APS5_VABI *thousandsSep)(const NumpunctFacet* self);
    String* (APS5_VABI *grouping)(String* result, const NumpunctFacet* self);
    String* (APS5_VABI *falsename)(String* result, const NumpunctFacet* self);
    String* (APS5_VABI *truename)(String* result, const NumpunctFacet* self);
};

struct WideNumpunctFacet {
    Facet base;
    const char* grouping;
    std::uint16_t decimalPoint;
    std::uint16_t thousandsSep;
    const std::uint16_t* falsename;
    const std::uint16_t* truename;
};

struct WideNumpunctVtable {
    FacetVtable facet;
    std::uint16_t (APS5_VABI *decimalPoint)(const WideNumpunctFacet* self);
    std::uint16_t (APS5_VABI *thousandsSep)(const WideNumpunctFacet* self);
    String* (APS5_VABI *grouping)(String* result, const WideNumpunctFacet* self);
    String* (APS5_VABI *falsename)(String* result, const WideNumpunctFacet* self);
    String* (APS5_VABI *truename)(String* result, const WideNumpunctFacet* self);
};

struct MoneyPattern {
    char field[4];
};

template<typename Text> struct MpunctFacet {
    Facet base;
    const char* grouping;
    Text decimalPoint;
    Text thousandsSep;
    const Text* currency;
    const Text* positiveSign;
    const Text* negativeSign;
    std::int32_t fractionDigits;
    MoneyPattern positivePattern;
    MoneyPattern negativePattern;
    bool international;
};

struct IosBase {
    const void* vtable;
    std::int64_t standardStream;
    std::int32_t state;
    std::int32_t exceptions;
    std::int32_t flags;
    std::int32_t precision;
    std::int32_t width;
    std::uint32_t reserved;
    void* storage;
    void* callbacks;
    Implementation** locale;
};

struct SceV2IosBase {
    const void* vtable;
    std::int64_t standardStream;
    std::int32_t state;
    std::int32_t exceptions;
    std::int32_t flags;
    std::uint32_t reserved;
    std::int64_t precision;
    std::int64_t width;
    void* streamNodes;
    void* callbackNodes;
    Implementation** locale;
};

static_assert(offsetof(SceV2IosBase, flags) == 0x18);
static_assert(offsetof(SceV2IosBase, precision) == 0x20);
static_assert(offsetof(SceV2IosBase, width) == 0x28);
static_assert(offsetof(SceV2IosBase, streamNodes) == 0x30);
static_assert(offsetof(SceV2IosBase, callbackNodes) == 0x38);
static_assert(offsetof(SceV2IosBase, locale) == 0x40);
static_assert(sizeof(SceV2IosBase) == 0x48);

struct Streambuf;

struct StreambufVtable {
    const void* reserved[4];
    int (APS5_VABI *overflow)(Streambuf* self, int character);
};

struct Streambuf {
    const StreambufVtable* vtable;
    const void* reserved[7];
    char** putNext;
    const void* reservedCounts[3];
    char** putEnd;
};

struct OutputIterator {
    bool failed;
    Streambuf* buffer;
};

struct InputIterator {
    std::uint64_t words[2];
};

static_assert(sizeof(InputIterator) == 0x10);
static_assert(std::is_trivially_copyable_v<InputIterator>);

struct TimePutVtable {
    FacetVtable facet;
    OutputIterator (APS5_VABI *put)(const Facet* self, OutputIterator out, IosBase* stream, char fill, const GuestTm* time, char format, char modifier);
};

struct WideTimePutVtable {
    FacetVtable facet;
    OutputIterator (APS5_VABI *put)(const Facet* self, OutputIterator out, IosBase* stream, std::uint16_t fill, const GuestTm* time, char format, char modifier);
};

static_assert(offsetof(WideTimePutVtable, put) == 0x20);
static_assert(sizeof(WideTimePutVtable) == 0x28);

struct TimeGetVtable {
    FacetVtable facet;
    std::int32_t (APS5_VABI *dateOrder)(const Facet* self);
    InputIterator (APS5_VABI *getTime)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time);
    InputIterator (APS5_VABI *getDate)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time);
    InputIterator (APS5_VABI *getWeekday)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time);
    InputIterator (APS5_VABI *getMonthname)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time);
    InputIterator (APS5_VABI *getYear)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time);
    InputIterator (APS5_VABI *get)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, GuestTm* time, char format, char modifier);
};

static_assert(offsetof(TimeGetVtable, dateOrder) == 0x20);
static_assert(offsetof(TimeGetVtable, getTime) == 0x28);
static_assert(offsetof(TimeGetVtable, getDate) == 0x30);
static_assert(offsetof(TimeGetVtable, getWeekday) == 0x38);
static_assert(offsetof(TimeGetVtable, getMonthname) == 0x40);
static_assert(offsetof(TimeGetVtable, getYear) == 0x48);
static_assert(offsetof(TimeGetVtable, get) == 0x50);
static_assert(sizeof(TimeGetVtable) == 0x58);

struct MessagesVtable {
    FacetVtable facet;
    std::int32_t (APS5_VABI *open)(const Facet* self, const String* name, const void* locale);
    String* (APS5_VABI *get)(String* result, const Facet* self, std::int32_t catalog, std::int32_t set, std::int32_t message, const String* fallback);
    void (APS5_VABI *close)(const Facet* self, std::int32_t catalog);
};

static_assert(offsetof(MessagesVtable, open) == 0x20);
static_assert(offsetof(MessagesVtable, get) == 0x28);
static_assert(offsetof(MessagesVtable, close) == 0x30);
static_assert(sizeof(MessagesVtable) == 0x38);

struct NumPutVtable {
    FacetVtable facet;
    OutputIterator (APS5_VABI *putBool)(const Facet* self, OutputIterator out, IosBase* stream, char fill, bool value);
    OutputIterator (APS5_VABI *putLong)(const Facet* self, OutputIterator out, IosBase* stream, char fill, std::int64_t value);
    OutputIterator (APS5_VABI *putUnsignedLong)(const Facet* self, OutputIterator out, IosBase* stream, char fill, std::uint64_t value);
    OutputIterator (APS5_VABI *putLongLong)(const Facet* self, OutputIterator out, IosBase* stream, char fill, std::int64_t value);
    OutputIterator (APS5_VABI *putUnsignedLongLong)(const Facet* self, OutputIterator out, IosBase* stream, char fill, std::uint64_t value);
    OutputIterator (APS5_VABI *putDouble)(const Facet* self, OutputIterator out, IosBase* stream, char fill, double value);
    OutputIterator (APS5_VABI *putLongDouble)(const Facet* self, OutputIterator out, IosBase* stream, char fill, long double value);
    OutputIterator (APS5_VABI *putPointer)(const Facet* self, OutputIterator out, IosBase* stream, char fill, const void* value);
};

struct NumGetVtable {
    FacetVtable facet;
    InputIterator (APS5_VABI *getBool)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, bool* value);
    InputIterator (APS5_VABI *getUnsignedShort)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::uint16_t* value);
    InputIterator (APS5_VABI *getUnsignedInt)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::uint32_t* value);
    InputIterator (APS5_VABI *getLong)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::int64_t* value);
    InputIterator (APS5_VABI *getUnsignedLong)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::uint64_t* value);
    InputIterator (APS5_VABI *getLongLong)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::int64_t* value);
    InputIterator (APS5_VABI *getUnsignedLongLong)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, std::uint64_t* value);
    InputIterator (APS5_VABI *getFloat)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, float* value);
    InputIterator (APS5_VABI *getDouble)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, double* value);
    InputIterator (APS5_VABI *getLongDouble)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, long double* value);
    InputIterator (APS5_VABI *getPointer)(const Facet* self, InputIterator first, InputIterator last, IosBase* stream, std::int32_t* state, void** value);
};

static_assert(offsetof(NumGetVtable, getBool) == 0x20);
static_assert(offsetof(NumGetVtable, getUnsignedShort) == 0x28);
static_assert(offsetof(NumGetVtable, getUnsignedInt) == 0x30);
static_assert(offsetof(NumGetVtable, getLong) == 0x38);
static_assert(offsetof(NumGetVtable, getUnsignedLong) == 0x40);
static_assert(offsetof(NumGetVtable, getLongLong) == 0x48);
static_assert(offsetof(NumGetVtable, getUnsignedLongLong) == 0x50);
static_assert(offsetof(NumGetVtable, getFloat) == 0x58);
static_assert(offsetof(NumGetVtable, getDouble) == 0x60);
static_assert(offsetof(NumGetVtable, getLongDouble) == 0x68);
static_assert(offsetof(NumGetVtable, getPointer) == 0x70);
static_assert(sizeof(NumGetVtable) == 0x78);

struct CtypeVtable {
    FacetVtable facet;
    const void* caseMethods[4];
    char (APS5_VABI *widen)(const Facet* self, char character);
    const char* (APS5_VABI *widenRange)(const Facet* self, const char* first, const char* last, char* destination);
    char (APS5_VABI *narrow)(const Facet* self, char character, char fallback);
    const char* (APS5_VABI *narrowRange)(const Facet* self, const char* first, const char* last, char fallback, char* destination);
};

struct WideCtypeVtable {
    FacetVtable facet;
    const void* classificationMethods[4];
    const void* caseMethods[4];
    const void* widenMethods[2];
    char (APS5_VABI *narrow)(const Facet* self, std::uint16_t character, char fallback);
    const void* narrowRange;
};

static_assert(offsetof(WideCtypeVtable, narrow) == 0x70);
static_assert(sizeof(WideCtypeVtable) == 0x80);

template<typename TString>
struct MoneyGetVtable {
    FacetVtable facet;
    InputIterator (APS5_VABI *getLongDouble)(const Facet* self, InputIterator first, InputIterator last, bool international, IosBase* stream, std::int32_t* state, long double* value);
    InputIterator (APS5_VABI *getString)(const Facet* self, InputIterator first, InputIterator last, bool international, IosBase* stream, std::int32_t* state, TString* value);
};

template<typename TCharacter, typename TString>
struct MoneyPutVtable {
    FacetVtable facet;
    OutputIterator (APS5_VABI *putLongDouble)(const Facet* self, OutputIterator out, bool international, IosBase* stream, TCharacter fill, long double units);
    OutputIterator (APS5_VABI *putString)(const Facet* self, OutputIterator out, bool international, IosBase* stream, TCharacter fill, const TString* digits);
};

using CharMoneyGetVtable = MoneyGetVtable<String>;
using WideMoneyGetVtable = MoneyGetVtable<void>;
using CharMoneyPutVtable = MoneyPutVtable<char, String>;
using WideMoneyPutVtable = MoneyPutVtable<std::uint16_t, void>;

static_assert(offsetof(CharMoneyGetVtable, getLongDouble) == 0x20);
static_assert(offsetof(CharMoneyGetVtable, getString) == 0x28);
static_assert(sizeof(CharMoneyGetVtable) == 0x30);
static_assert(offsetof(WideMoneyGetVtable, getLongDouble) == 0x20);
static_assert(offsetof(WideMoneyGetVtable, getString) == 0x28);
static_assert(sizeof(WideMoneyGetVtable) == 0x30);
static_assert(offsetof(CharMoneyPutVtable, putLongDouble) == 0x20);
static_assert(offsetof(CharMoneyPutVtable, putString) == 0x28);
static_assert(sizeof(CharMoneyPutVtable) == 0x30);
static_assert(offsetof(WideMoneyPutVtable, putLongDouble) == 0x20);
static_assert(offsetof(WideMoneyPutVtable, putString) == 0x28);
static_assert(sizeof(WideMoneyPutVtable) == 0x30);

static_assert(offsetof(StreambufVtable, overflow) == 0x20);
static_assert(offsetof(Streambuf, putNext) == 0x40);
static_assert(offsetof(Streambuf, putEnd) == 0x60);
static_assert(sizeof(OutputIterator) == 0x10);
static_assert(offsetof(TimePutVtable, put) == 0x20);
static_assert(offsetof(NumPutVtable, putBool) == 0x20);
static_assert(offsetof(NumPutVtable, putPointer) == 0x58);
static_assert(offsetof(CtypeVtable, widen) == 0x40);
static_assert(offsetof(CtypeVtable, widenRange) == 0x48);
static_assert(offsetof(CtypeVtable, narrow) == 0x50);
static_assert(offsetof(CtypeVtable, narrowRange) == 0x58);
static_assert(sizeof(Facet) == 0x10);
static_assert(offsetof(Implementation, facets) == 0x10);
static_assert(offsetof(Implementation, facetCount) == 0x18);
static_assert(offsetof(Implementation, transparent) == 0x24);
static_assert(offsetof(Implementation, name) == 0x28);
static_assert(offsetof(IosBase, state) == 0x10);
static_assert(offsetof(IosBase, precision) == 0x1c);
static_assert(offsetof(IosBase, width) == 0x20);
static_assert(offsetof(IosBase, storage) == 0x28);
static_assert(offsetof(IosBase, callbacks) == 0x30);
static_assert(offsetof(IosBase, locale) == 0x38);
static_assert(sizeof(IosBase) == 0x40);
static_assert(offsetof(String, buffer) == 0x8);
static_assert(offsetof(String, size) == 0x18);
static_assert(sizeof(String) == 0x28);
static_assert(offsetof(CollateFacet, collation) == 0x10);
static_assert(sizeof(CollateFacet) == 0x20);
static_assert(offsetof(CollateVtable, compare) == 0x20);
static_assert(offsetof(CollateVtable, hash) == 0x30);
static_assert(offsetof(CodecvtVtable, alwaysNoconv) == 0x20);
static_assert(offsetof(CodecvtVtable, in) == 0x38);
static_assert(offsetof(CodecvtVtable, length) == 0x50);
static_assert(sizeof(NumpunctFacet) == 0x30);
static_assert(offsetof(NumpunctFacet, grouping) == 0x10);
static_assert(offsetof(NumpunctFacet, decimalPoint) == 0x18);
static_assert(offsetof(NumpunctFacet, falsename) == 0x20);
static_assert(offsetof(NumpunctFacet, truename) == 0x28);
static_assert(offsetof(NumpunctVtable, decimalPoint) == 0x20);
static_assert(offsetof(NumpunctVtable, truename) == 0x40);
static_assert(sizeof(WideNumpunctFacet) == 0x30);
static_assert(offsetof(WideNumpunctFacet, grouping) == 0x10);
static_assert(offsetof(WideNumpunctFacet, decimalPoint) == 0x18);
static_assert(offsetof(WideNumpunctFacet, thousandsSep) == 0x1a);
static_assert(offsetof(WideNumpunctFacet, falsename) == 0x20);
static_assert(offsetof(WideNumpunctFacet, truename) == 0x28);
static_assert(offsetof(WideNumpunctVtable, decimalPoint) == 0x20);
static_assert(offsetof(WideNumpunctVtable, truename) == 0x40);
static_assert(alignof(LocinfoStorage) == 8);
static_assert(sizeof(SceV2Locinfo) == 24);
static_assert(offsetof(SceV2Locinfo, name) == 8);
static_assert(offsetof(SceV2Locinfo, classicName) == 0x10);

}

extern "C" GuestLocale::OutputIterator LibcTimePutPattern_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const GuestTm* time, const char* first, const char* last);
extern "C" GuestLocale::OutputIterator LibcPutWideElements_nid_no_patch(GuestLocale::OutputIterator out, const std::uint16_t* elements, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcRepeatWideElement_nid_no_patch(GuestLocale::OutputIterator out, std::uint16_t element, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcPutCharacters_nid_no_patch(GuestLocale::OutputIterator out, const char* characters, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcRepeatCharacter_nid_no_patch(GuestLocale::OutputIterator out, char character, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcNumPutInteger_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const char* digits, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcNumPutFloat_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const char* digits, std::size_t count);
extern "C" GuestLocale::OutputIterator LibcTimePutDoPut_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const GuestTm* time, char format, char modifier);
extern "C" GuestLocale::LibcxxFacet* LibcxxNumPutFacet_nid_no_patch();
extern "C" GuestLocale::LibcxxFacet* LibcxxProvidedFacet_nid_no_patch(const GuestLocale::LibcxxLocale* locale, GuestLocale::LibcxxLocaleId* id);
extern "C" GuestLocale::String* LibcAssignCString_nid_no_patch(GuestLocale::String* result, const char* source);
extern "C" GuestLocale::String* LibcAssignWideCString_nid_no_patch(GuestLocale::String* result, const std::uint16_t* source);
extern "C" void LibcReleaseStringStorage_nid_no_patch(GuestLocale::String* value);

extern "C" GuestLocale::OutputIterator LibcNumPutBool_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, bool value);
extern "C" GuestLocale::OutputIterator LibcNumPutLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, std::int64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutUnsignedLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, std::uint64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutLongLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, std::int64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutUnsignedLongLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, std::uint64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutDouble_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, double value);
extern "C" GuestLocale::OutputIterator LibcNumPutLongDouble_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, long double value);
extern "C" GuestLocale::OutputIterator LibcNumPutPointer_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const void* value);

extern "C" GuestLocale::OutputIterator LibcNumPutWideBool_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, bool value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, std::int64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideUnsignedLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, std::uint64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideLongLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, std::int64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideUnsignedLongLong_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, std::uint64_t value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideDouble_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, double value);
extern "C" GuestLocale::OutputIterator LibcNumPutWideLongDouble_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, long double value);
extern "C" GuestLocale::OutputIterator LibcNumPutWidePointer_nid_no_patch(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const void* value);

inline constexpr std::size_t kNumPutCharVtableSlots = 14;
static_assert(kNumPutCharVtableSlots * sizeof(std::uintptr_t) == 112);
extern "C" std::uintptr_t _ZTVSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[kNumPutCharVtableSlots];
extern "C" const GuestLocale::CollateVtable* GuestWideCollateVtable_nid_no_patch();
inline constexpr std::size_t kCodecvtCharVtableSlots = 13;
static_assert(kCodecvtCharVtableSlots * sizeof(std::uintptr_t) == 104);
extern "C" std::uintptr_t _ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[kCodecvtCharVtableSlots];
inline constexpr std::size_t kTimePutCharVtableSlots = 7;
static_assert(kTimePutCharVtableSlots * sizeof(std::uintptr_t) == 56);
extern "C" std::uintptr_t _ZTVSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[kTimePutCharVtableSlots];
inline constexpr std::size_t kMoneyGetCharVtableSlots = 8;
static_assert(kMoneyGetCharVtableSlots * sizeof(std::uintptr_t) == 64);
extern "C" std::uintptr_t _ZTVSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[kMoneyGetCharVtableSlots];
inline constexpr std::size_t kTimePutWideVtableSlots = 7;
static_assert(kTimePutWideVtableSlots * sizeof(std::uintptr_t) == 56);
extern "C" std::uintptr_t _ZTVSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix[kTimePutWideVtableSlots];
extern "C" GuestLocale::OutputIterator LibcWideTimePutPattern_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const GuestTm* time, const std::uint16_t* first, const std::uint16_t* last);
extern "C" GuestLocale::OutputIterator LibcWideTimePutDoPut_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const GuestTm* time, char format, char modifier);
extern "C" std::size_t APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
extern "C" std::size_t LibcWideTimePutGetcat_nid_no_patch(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
inline constexpr std::size_t kMoneyPutCharVtableSlots = 8;
static_assert(kMoneyPutCharVtableSlots * sizeof(std::uintptr_t) == 64);
extern "C" std::uintptr_t _ZTVSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[kMoneyPutCharVtableSlots];
extern "C" GuestLocale::String* LibcCopyString_nid_no_patch(GuestLocale::String* result, const GuestLocale::String* source);
extern "C" GuestLocale::String* LibcCopyWideString_nid_no_patch(GuestLocale::String* result, const GuestLocale::String* source);

extern "C" char APS5_VABI NumpunctDoDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctDoThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" void APS5_VABI LocaleSetGlobal_nid_no_patch(GuestLocale::Implementation* locale);
extern "C" void APS5_VABI NumpunctInit_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault);
extern "C" void APS5_VABI NumpunctTidy_nid_no_patch(GuestLocale::NumpunctFacet* self);
extern "C" void APS5_VABI NumpunctConstruct_nid_no_patch(GuestLocale::NumpunctFacet* self, std::size_t references);
extern "C" void APS5_VABI NumpunctConstructFromLocinfo_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault);
extern "C" void APS5_VABI NumpunctConstructNamed_nid_no_patch(GuestLocale::NumpunctFacet* self, const char* name, std::size_t references, bool isDefault);
extern "C" void APS5_VABI NumpunctDestroy_nid_no_patch(GuestLocale::NumpunctFacet* self);
extern "C" void APS5_VABI NumpunctDelete_nid_no_patch(GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI CtypeDoTolower_nid_no_patch(const GuestLocale::CtypeFacet* self, char character);
extern "C" const char* APS5_VABI CtypeDoTolowerRange_nid_no_patch(const GuestLocale::CtypeFacet* self, char* first, const char* last);
extern "C" char APS5_VABI CtypeDoToupper_nid_no_patch(const GuestLocale::CtypeFacet* self, char character);
extern "C" const char* APS5_VABI CtypeDoToupperRange_nid_no_patch(const GuestLocale::CtypeFacet* self, char* first, const char* last);
extern "C" void APS5_VABI CtypeDestroy_nid_no_patch(GuestLocale::CtypeFacet* self);
extern "C" void APS5_VABI CtypeDelete_nid_no_patch(GuestLocale::CtypeFacet* self);
extern "C" const GuestLocale::FacetVtable* LibcLocimpVtable_nid_no_patch();
extern "C" GuestLocale::Implementation* LibcSwapGlobalLocale_nid_no_patch(GuestLocale::Implementation* next);
extern "C" GuestLocale::Implementation* LibcAcquireGlobalLocale_nid_no_patch();
extern "C" void LibcReleaseLocale_nid_no_patch(GuestLocale::Implementation* locale);

namespace GuestLocale {

class GlobalLocaleHold {
public:
    GlobalLocaleHold() = default;

    GlobalLocaleHold(const GlobalLocaleHold&) = delete;
    GlobalLocaleHold& operator=(const GlobalLocaleHold&) = delete;

    GlobalLocaleHold(GlobalLocaleHold&& other) noexcept : locale(other.locale) {
        other.locale = nullptr;
    }

    GlobalLocaleHold& operator=(GlobalLocaleHold&& other) noexcept {
        if (this != &other) {
            LibcReleaseLocale_nid_no_patch(locale);
            locale = other.locale;
            other.locale = nullptr;
        }
        return *this;
    }

    ~GlobalLocaleHold() {
        LibcReleaseLocale_nid_no_patch(locale);
    }

    const Facet* Find(std::uint64_t index) {
        if (locale == nullptr) locale = LibcAcquireGlobalLocale_nid_no_patch();
        return locale != nullptr && locale->facets != nullptr && index < locale->facetCount ? locale->facets[index] : nullptr;
    }

    Implementation* locale = nullptr;
};

}

extern "C" char APS5_VABI NumpunctDoDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctDoThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctDoTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" char APS5_VABI NumpunctThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
extern "C" GuestLocale::String* APS5_VABI NumpunctTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);

#endif
