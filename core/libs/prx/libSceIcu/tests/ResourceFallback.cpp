#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "resource.h"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "unicode/ures.h"
#include "unicode/unistr.h"
#include "uresdata.h"
#include "uresimp.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::int32_t Untouched = 0x5a5a5a5a;
constexpr std::int32_t UsingFallback = -128;
constexpr std::int32_t UsingDefault = -127;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t MemoryError = 7;
constexpr std::int32_t OutOfBounds = 8;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t TypeMismatch = 17;
constexpr std::size_t GuestBundleSize = 200;
constexpr std::size_t PageBytes = 65536;
constexpr const char* CollationPackage = U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "coll";

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("icu resource fallback: " + message);
}

void RequireFault(const std::function<void()>& body, const std::string& message) {
    try {
        body();
    } catch (const GuestFaultError&) {
        return;
    }
    Require(false, message + " did not fault");
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{16});
}

struct alignas(16) StackBundle {
    std::array<std::uint8_t, GuestBundleSize> bytes;

    StackBundle() {
        bytes.fill(0xa5);
        ures_initStackObject_nid_postfix(Get());
    }

    UResourceBundle* Get() {
        return reinterpret_cast<UResourceBundle*>(bytes.data());
    }
};

void* ReadOnlyCopy(const void* source, std::size_t size) {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(page != nullptr, "map a page");
    std::memcpy(page, source, size);
    DWORD previous = 0;
    Require(VirtualProtect(page, PageBytes, PAGE_READONLY, &previous) != 0, "protect a page");
#else
    void* page = mmap(nullptr, PageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "map a page");
    std::memcpy(page, source, size);
    Require(mprotect(page, PageBytes, PROT_READ) == 0, "protect a page");
#endif
    return page;
}

std::vector<char> LoadResource(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open(), "cannot open " + path);
    std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto length = static_cast<std::int32_t>(raw.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status), "open a swapper for " + path);
    ures_swap(swapper, raw.data(), length, raw.data(), &status);
    udata_closeSwapper(swapper);
    Require(U_SUCCESS(status), "swap " + path);
    return raw;
}

void RegisterData(const std::string& core, const std::string& collation) {
    struct Item {
        const char* name;
        const void* data;
    };
    constexpr std::size_t Count = 10;
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[Count];
    };
    static const std::array<std::string, Count> files{"coll/de.res", "coll/root.res", "de.res", "de_AT.res", "fr.res", "fr_CA.res",
        "numberingSystems.res", "pool.res", "root.res", "supplementalData.res"};
    static std::array<std::string, Count> names;
    static std::array<std::vector<char>, Count> resources;
    alignas(16) static Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        Count,
        0,
        {}};
    for (std::size_t index = 0; index < Count; ++index) {
        names[index] = std::string(U_ICUDATA_NAME "/") + files[index];
        resources[index] = LoadResource((files[index].starts_with("coll/") ? collation : core) + "/" + files[index]);
        package.items[index] = {names[index].c_str(), resources[index].data()};
    }
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0, "register the guest data");
    UErrorCode hostStatus = U_ZERO_ERROR;
    udata_setCommonData(&package, &hostStatus);
    Require(U_SUCCESS(hostStatus), "register the host data");
}

UResourceBundle* Open(const char* locale, const char* package = nullptr) {
    std::int32_t status = 0;
    auto* bundle = ures_openDirect_nid_postfix(package, locale, &status);
    Require(bundle && status == 0, std::string("open ") + (locale ? locale : "the default locale"));
    return bundle;
}

std::u16string Text(const UResourceBundle* bundle) {
    std::int32_t status = 0;
    std::int32_t length = 0;
    const char16_t* text = ures_getString_nid_postfix(bundle, &length, &status);
    Require(text && status == 0, "read a string resource");
    return {text, static_cast<std::size_t>(length)};
}

UResourceBundle* Find(const UResourceBundle* bundle, const char* path, std::int32_t expected, UResourceBundle* fillIn = nullptr) {
    std::int32_t status = 0;
    auto* found = ures_getByKeyWithFallback_nid_postfix(bundle, path, fillIn, &status);
    Require(status == expected, std::string(path) + " status " + std::to_string(status));
    return found;
}

void CheckOpenDirect() {
    std::int32_t status = MemoryError;
    Require(ures_openDirect_nid_postfix(Unmapped<char>(), Unmapped<char>(), &status) == nullptr && status == MemoryError,
        "openDirect ran after a failure");
    RequireFault([] { ures_openDirect_nid_postfix(nullptr, "de", nullptr); }, "openDirect with a null status");
    status = 0;
    RequireFault([&] { ures_openDirect_nid_postfix(nullptr, Unmapped<char>(), &status); }, "openDirect with an unreadable locale");
    RequireFault([&] { ures_openDirect_nid_postfix(Unmapped<char>(), "de", &status); }, "openDirect with an unreadable package");
    Require(status == 0, "a faulting openDirect changed the status");
    auto* const absent = ures_openDirect_nid_postfix(nullptr, "qq", &status);
    Require(!absent && status == MissingResource, "openDirect of a missing locale returned status " + std::to_string(status));
    status = 0;
    Require(ures_openDirect_nid_postfix("absent-package", "de", &status) == nullptr && status > 0, "openDirect found a missing package");

    for (const char* package : {"icudt68l-coll", "ICUDATA-coll", CollationPackage}) {
        Require(Text(Find(Open("root", package), "Version", 0)) == u"48", std::string("openDirect of ") + package);
    }
    status = 0;
    Require(!ures_openDirect_nid_postfix("icudt68l", "de", &status) && status == MissingResource, "openDirect of a package without a tree");
    uloc_setDefault_nid_postfix("de_AT", &(status = 0));
    RequireFault([&] { ures_openDirect_nid_postfix(nullptr, nullptr, &status); }, "openDirect of the default locale's bundle");
    Require(Text(Find(Open(""), "NumberElements/latn/symbols/decimal", 0)) == u".", "openDirect did not open the root bundle");
    uloc_setDefault_nid_postfix("qq_QQ", &status);
    Require(ures_openDirect_nid_postfix(nullptr, nullptr, &(status = 0)) == nullptr && status == MissingResource,
        "openDirect fell back from the default locale");
    uloc_setDefault_nid_postfix("en_US", &(status = 0));
}

void CheckGetByKey() {
    std::int32_t status = 0;
    auto* austria = Open("de_AT");
    StackBundle stack;
    auto* const slot = stack.Get();
    Require(ures_getByKeyWithFallback_nid_postfix(austria, "NumberElements", slot, nullptr) == slot, "a null status did not return fillIn");
    status = MemoryError;
    Require(ures_getByKeyWithFallback_nid_postfix(austria, "NumberElements", slot, &status) == slot && status == MemoryError,
        "getByKeyWithFallback ran after a failure");
    status = 0;
    Require(ures_getByKeyWithFallback_nid_postfix(nullptr, "NumberElements", slot, &status) == slot && status == IllegalArgument,
        "getByKeyWithFallback accepted a null bundle");

    constexpr const char* Group = "NumberElements/latn/symbols/group";
    Require(Find(austria, Group, 0, slot) == slot && Text(slot) == u"\u00a0", "direct hit");
    Require(ures_getKey_nid_postfix(slot) == Group, "key of a direct hit");
    Require(Find(austria, "NumberElements/latn/symbols/decimal", UsingFallback, slot) == slot && Text(slot) == u",", "parent locale");
    Require(Find(austria, "NumberElements/latn/symbols/exponential", UsingDefault, slot) == slot && Text(slot) == u"E", "root locale");
    uloc_setDefault_nid_postfix("de", &(status = 0));
    Find(austria, "NumberElements/latn/symbols/decimal", UsingDefault, slot);
    uloc_setDefault_nid_postfix("en_US", &(status = 0));
    Find(austria, "NumberElements/latn/symbols/decimal", UsingFallback, slot);

    auto* const allocated = Find(austria, "NumberElements/latn/symbols/decimal", UsingFallback);
    Require(allocated && allocated != slot && Text(allocated) == u",", "null fillIn did not allocate a bundle");
    Require(Find(austria, "NumberElements/latn/missing", MissingResource, slot) == slot && Text(slot) == u",",
        "a missing resource changed fillIn");
    Require(Find(austria, "NumberElements/latn/missing", MissingResource) == nullptr, "a missing resource allocated a bundle");
    Require(Find(allocated, "any", TypeMismatch, slot) == slot, "a string resource was searched");
    status = 0;
    Require(ures_getByKeyWithFallback_nid_postfix(allocated, Unmapped<char>(), slot, &status) == slot && status == TypeMismatch,
        "a string resource read the key");
    status = 0;
    auto* const same = ures_getByKeyWithFallback_nid_postfix(austria, nullptr, nullptr, &status);
    Require(same && status == 0 && ures_getSize_nid_postfix(same) == ures_getSize_nid_postfix(austria), "null key");

    RequireFault([&] { ures_getByKeyWithFallback_nid_postfix(austria, Unmapped<char>(), slot, &status); }, "unreadable key");
    RequireFault([&] { ures_getByKeyWithFallback_nid_postfix(Unmapped<UResourceBundle>(), "a", slot, &status); }, "unreadable bundle");
    RequireFault([&] { ures_getByKeyWithFallback_nid_postfix(austria, "a", slot, Unmapped<std::int32_t>()); }, "unreadable status");
    RequireFault([&] { ures_getByKeyWithFallback_nid_postfix(austria, "NumberElements", Unmapped<UResourceBundle>(), &status); },
        "unwritable fillIn");
    Require(status == 0, "a faulting getByKeyWithFallback changed the status");
    Require(Find(austria, "missing", MissingResource, Unmapped<UResourceBundle>()) == Unmapped<UResourceBundle>(),
        "a missing resource touched fillIn");
}

void CheckDirectKeys() {
    auto* const german = Open("de");
    std::int32_t status = UsingFallback;
    auto* const numbers = ures_getByKey_nid_postfix(german, "NumberElements", nullptr, &status);
    Require(numbers && numbers != german && status == UsingFallback && numbers->fIndex == -1 &&
        ures_getType_nid_postfix(numbers) == URES_TABLE && ures_hasNext_nid_postfix(numbers), "allocated table child");
    const char* locale = ures_getLocaleByType_nid_postfix(numbers, 0, &status);
    Require(locale && std::strcmp(locale, "de") == 0 && status == UsingFallback, "the child lost its actual locale");
    StackBundle stack;
    auto* const slot = stack.Get();
    Require(ures_getByKey_nid_postfix(numbers, "latn", slot, &status) == slot && status == UsingFallback, "table fillIn");
    StackBundle symbols;
    Require(ures_getByKey_nid_postfix(slot, "symbols", symbols.Get(), &status) == symbols.Get() && status == UsingFallback,
        "nested table lookup");
    char key[] = "decimal";
    Require(ures_getByKey_nid_postfix(symbols.Get(), key, slot, &status) == slot && status == UsingFallback &&
        Text(slot) == u",", "reused fillIn");
    key[0] = 'x';
    const char* actualKey = ures_getKey_nid_postfix(slot);
    Require(actualKey && std::strcmp(actualKey, "decimal") == 0, "the resource retained the caller's key");
    std::int32_t length = Untouched;
    errno = 77;
    const auto* text = ures_getStringByKey_nid_postfix(symbols.Get(), "decimal", &length, &status);
    Require(errno == 77 && text && length == 1 && text[0] == u',' && status == UsingFallback, "string lookup with a warning");
    Require(ures_getStringByKey_nid_postfix(symbols.Get(), "decimal", nullptr, &status) == text && status == UsingFallback,
        "string lookup without a length");

    length = Untouched;
    Require(!ures_getStringByKey_nid_postfix(german, "NumberElements", &length, &status) &&
        status == TypeMismatch && length == Untouched, "a table was returned as text");
    status = 0;
    Require(ures_getByKey_nid_postfix(german, "NumberElements/latn", slot, &status) == slot &&
        status == MissingResource && Text(slot) == u",", "direct lookup treated a key as a path or changed fillIn");
    status = 0;
    Require(!ures_getStringByKey_nid_postfix(symbols.Get(), "missing", &length, &status) &&
        status == MissingResource && length == Untouched, "a missing key wrote the length");
    status = 0;
    Require(ures_getByKey_nid_postfix(slot, Unmapped<char>(), slot, &status) == slot && status == TypeMismatch,
        "a string resource read a table key");
    status = 0;
    Require(!ures_getStringByKey_nid_postfix(slot, Unmapped<char>(), &length, &status) &&
        status == TypeMismatch && length == Untouched, "string lookup read a key on a non-table");
    status = 0;
    Require(ures_getByKey_nid_postfix(german, nullptr, slot, &status) == slot && status == IllegalArgument &&
        Text(slot) == u",", "a null key changed the child or had the wrong status");
    status = 0;
    Require(!ures_getStringByKey_nid_postfix(german, nullptr, &length, &status) &&
        status == IllegalArgument && length == Untouched, "a null string key wrote the length or had the wrong status");
    status = 0;
    Require(!ures_getStringByKey_nid_postfix(nullptr, Unmapped<char>(), &length, &status) && status == IllegalArgument,
        "a null bundle read a key");
    Require(ures_getByKey_nid_postfix(Unmapped<UResourceBundle>(), nullptr, slot, &status) == slot && status == IllegalArgument &&
        !ures_getStringByKey_nid_postfix(Unmapped<UResourceBundle>(), nullptr, &length, &status) && length == Untouched,
        "direct lookup ran after failure");
    Require(ures_getByKey_nid_postfix(german, Unmapped<char>(), slot, nullptr) == slot &&
        !ures_getStringByKey_nid_postfix(german, Unmapped<char>(), &length, nullptr), "direct lookup ran without a status");
    status = 0;
    RequireFault([&] { ures_getByKey_nid_postfix(german, Unmapped<char>(), slot, &status); }, "unreadable direct key");
    RequireFault([&] { ures_getByKey_nid_postfix(german, "NumberElements", Unmapped<UResourceBundle>(), &status); },
        "unwritable direct fillIn");
    RequireFault([&] { ures_getStringByKey_nid_postfix(symbols.Get(), "decimal", Unmapped<std::int32_t>(), &status); },
        "unwritable direct length");
    Require(status == 0, "a faulting direct lookup changed the status");
}

void CheckReusedSource() {
    std::int32_t status = 0;
    constexpr const char* Container = "NumberElements/latn/patternsLong/decimalFormat";
    constexpr const char* Item = "100000000000000";
    const std::string path = std::string(Container) + "/" + Item + "/";
    auto* const separate = Find(Find(Open("fr_CA"), Container, 0), Item, UsingFallback);
    Require(separate->fResPath == path, "path of a separate fillIn is " + std::string(separate->fResPath));
    auto* const reused = Find(Open("fr_CA"), Container, 0);
    Require(Find(reused, Item, UsingFallback, reused) == reused, "the source as fillIn");
    Require(reused->fResPath == path && reused->fResPathLen == static_cast<std::int32_t>(path.size()), "path of the source as fillIn");
    Find(reused, "missing", MissingResource);
    Require(ures_getNextString_nid_postfix(reused, nullptr, nullptr, &status) && status == 0, "iterate the source as fillIn");
}

void BreakAlias(const char* locale, const char* path) {
    UErrorCode status = U_ZERO_ERROR;
    icu::LocalUResourceBundlePointer bundle(ures_openDirect(nullptr, locale, &status));
    Require(U_SUCCESS(status), "open the bundle of an alias");
    std::string text = path;
    char* cursor = text.data();
    const char* key = nullptr;
    const ResourceData& data = bundle->getResData();
    const Resource alias = res_findResource(&data, data.rootRes, &cursor, &key);
    std::int32_t length = 0;
    const char16_t* target = res_getAlias(&data, alias, &length);
    constexpr std::size_t Prefix = 8;
    Require(target && std::u16string_view(target, length).starts_with(u"/LOCALE/"), "an alias resource");
    const_cast<char16_t*>(target)[Prefix] = u'?';
}

void CheckBrokenAlias() {
    constexpr const char* Path = "calendar/buddhist/dayNames";
    auto* const german = Open("de");
    StackBundle stack;
    Find(german, Path, UsingDefault, stack.Get());
    BreakAlias("root", Path);
    Find(german, "NumberElements/latn/symbols/decimal", 0, stack.Get());
    Require(Find(german, Path, MissingResource) == nullptr, "a broken alias allocated a bundle");
    Require(Find(german, Path, MissingResource, stack.Get()) == stack.Get() && Text(stack.Get()) == u"," &&
        std::strcmp(stack.Get()->fResPath, "NumberElements/latn/symbols/decimal/") == 0, "a broken alias changed fillIn");
}

void CheckIteration() {
    std::int32_t status = 0;
    auto* const german = Open("de");
    auto* const markers = Find(german, "calendar/gregorian/dayNames/format/wide", 0);
    const std::vector<std::u16string> days{u"Sonntag", u"Montag", u"Dienstag", u"Mittwoch", u"Donnerstag", u"Freitag", u"Samstag"};
    Require(ures_getSize_nid_postfix(markers) == 7, "size of the day names");
    StackBundle stack;
    std::vector<const char16_t*> kept;
    for (std::size_t round = 0; round < 2; ++round) {
        for (const auto& day : days) {
            Require(ures_hasNext_nid_postfix(markers) == 1, "hasNext ended early");
            std::int32_t length = Untouched;
            const char* key = "untouched";
            const char16_t* text = ures_getNextString_nid_postfix(markers, &length, &key, &status);
            Require(status == 0 && text && std::u16string(text, length) == day && text[length] == 0, "next string");
            Require(std::strcmp(key, "untouched") == 0, "an array item wrote a key");
            kept.push_back(text);
        }
        std::int32_t length = Untouched;
        Require(ures_hasNext_nid_postfix(markers) == 0, "hasNext after the last item");
        Require(ures_getNextString_nid_postfix(markers, &length, nullptr, &status) == nullptr && status == OutOfBounds && length == Untouched,
            "getNextString after the last item");
        status = 0;
        Require(ures_getNextResource_nid_postfix(markers, stack.Get(), &status) == stack.Get() && status == OutOfBounds,
            "getNextResource after the last item");
        status = 0;
        ures_resetIterator_nid_postfix(markers);
    }
    for (std::size_t index = 0; index < kept.size(); ++index) Require(kept[index] == days[index % 7], "a returned string did not survive");
    for (const auto& day : days) {
        Require(ures_getNextResource_nid_postfix(markers, stack.Get(), &status) == stack.Get() && status == 0, "next resource");
        Require(Text(stack.Get()) == day && !ures_getKey_nid_postfix(stack.Get()), "next resource contents");
    }
    ures_resetIterator_nid_postfix(markers);
    Require(ures_getNextString_nid_postfix(markers, nullptr, nullptr, &status) == kept[0] && status == 0, "null length and key");
    auto* const allocated = ures_getNextResource_nid_postfix(markers, nullptr, &status);
    Require(allocated && allocated != stack.Get() && Text(allocated) == days[1], "null fillIn did not allocate a bundle");

    auto* const symbols = Find(german, "NumberElements/latn/symbols", 0);
    std::int32_t items = 0;
    bool decimal = false;
    while (ures_hasNext_nid_postfix(symbols)) {
        std::int32_t length = Untouched;
        const char* key = nullptr;
        const char16_t* text = ures_getNextString_nid_postfix(symbols, &length, &key, &status);
        Require(status == 0 && text && key, "next table string");
        decimal |= std::strcmp(key, "decimal") == 0 && std::u16string(text, length) == u",";
        ++items;
    }
    Require(decimal && items == ures_getSize_nid_postfix(symbols), "table iteration");
    ures_resetIterator_nid_postfix(symbols);
    Require(ures_getNextResource_nid_postfix(symbols, stack.Get(), &status) && status == 0 && ures_getKey_nid_postfix(stack.Get()),
        "a table item has no key");

    auto* const elements = Find(german, "calendar/gregorian", 0);
    std::int32_t length = Untouched;
    Require(ures_getNextString_nid_postfix(elements, &length, nullptr, &status) == nullptr && status == 0 && length == 0,
        "a table item was read as a string");
    status = 0;
    auto* const radix = Find(Open("numberingSystems"), "numberingSystems/latn/radix", 0);
    length = Untouched;
    Require(ures_getNextString_nid_postfix(radix, &length, nullptr, &status) == nullptr && status == TypeMismatch && length == Untouched,
        "an integer was read as a string");
    Require(ures_hasNext_nid_postfix(radix) == 0, "a failed read did not advance");
    status = 0;

    ures_resetIterator_nid_postfix(nullptr);
    RequireFault([] { ures_resetIterator_nid_postfix(Unmapped<UResourceBundle>()); }, "resetIterator on an unwritable bundle");
    Require(ures_getNextString_nid_postfix(markers, &length, nullptr, nullptr) == nullptr, "getNextString with a null status");
    Require(ures_getNextResource_nid_postfix(markers, stack.Get(), nullptr) == stack.Get(), "getNextResource with a null status");
    status = MemoryError;
    ures_resetIterator_nid_postfix(markers);
    Require(ures_getNextString_nid_postfix(markers, &length, nullptr, &status) == nullptr && status == MemoryError &&
        ures_getNextResource_nid_postfix(markers, stack.Get(), &status) == stack.Get() && status == MemoryError, "ran after a failure");
    status = 0;
    Require(ures_getNextString_nid_postfix(markers, nullptr, nullptr, &status) == kept[0], "a failed call moved the iterator");
    Require(ures_getNextString_nid_postfix(nullptr, &length, nullptr, &status) == nullptr && status == IllegalArgument,
        "getNextString accepted a null bundle");
    status = 0;
    Require(ures_getNextResource_nid_postfix(nullptr, stack.Get(), &status) == stack.Get() && status == IllegalArgument,
        "getNextResource accepted a null bundle");
    status = 0;
    RequireFault([&] { ures_getNextString_nid_postfix(markers, Unmapped<std::int32_t>(), nullptr, &status); }, "unwritable length");
    RequireFault([&] { ures_getNextResource_nid_postfix(markers, Unmapped<UResourceBundle>(), &status); }, "unwritable fillIn");

    ures_resetIterator_nid_postfix(markers);
    auto* const fixed = static_cast<UResourceBundle*>(ReadOnlyCopy(markers, sizeof(UResourceBundle)));
    RequireFault([&] { ures_getNextString_nid_postfix(fixed, nullptr, nullptr, &status); }, "read-only iterator");
    RequireFault([&] { ures_getNextResource_nid_postfix(fixed, stack.Get(), &status); }, "read-only iterator");
    RequireFault([&] { ures_resetIterator_nid_postfix(fixed); }, "read-only iterator");
    Require(status == 0, "a faulting call changed the status");

    StackBundle empty;
    length = Untouched;
    const char16_t* text = ures_getNextString_nid_postfix(empty.Get(), &length, nullptr, &status);
    Require(text && *text == 0 && length == 0 && status == 0, "an initialized stack bundle is an empty string");
}

void CheckVersion() {
    std::array<std::uint8_t, 5> version;
    version.fill(0xa5);
    ures_getVersion_nid_postfix(nullptr, version.data());
    Require(version[0] == 0xa5, "getVersion wrote without a bundle");
    Require(ures_getVersionNumber_nid_postfix(nullptr) == nullptr, "a null bundle has a version");

    auto* const collation = Open("root", CollationPackage);
    const char* const number = ures_getVersionNumber_nid_postfix(collation);
    Require(number && std::strcmp(number, "48") == 0 && ures_getVersionNumber_nid_postfix(collation) == number, "version number");
    ures_getVersion_nid_postfix(collation, nullptr);
    ures_getVersion_nid_postfix(collation, version.data());
    Require(version == std::array<std::uint8_t, 5>{48, 0, 0, 0, 0xa5}, "version bytes");
    RequireFault([&] { ures_getVersion_nid_postfix(collation, Unmapped<std::uint8_t>()); }, "unwritable version");

    auto* const absent = Find(Open("de"), "NumberElements", 0);
    Require(std::strcmp(ures_getVersionNumber_nid_postfix(absent), "0") == 0, "a missing version is not 0");
    version.fill(0xa5);
    ures_getVersion_nid_postfix(absent, version.data());
    Require(version == std::array<std::uint8_t, 5>{0, 0, 0, 0, 0xa5}, "a missing version is not zero");
    StackBundle empty;
    Require(std::strcmp(ures_getVersionNumber_nid_postfix(empty.Get()), "0") == 0, "version of an initialized stack bundle");
    auto* const fixed = static_cast<UResourceBundle*>(ReadOnlyCopy(Open("de"), sizeof(UResourceBundle)));
    RequireFault([&] { ures_getVersionNumber_nid_postfix(fixed); }, "read-only bundle without a cached version");
    RequireFault([] { ures_getVersionNumber_nid_postfix(Unmapped<UResourceBundle>()); }, "unreadable bundle");
}

struct GuestText {
    const void* vtable;
    std::int16_t flags;
    std::uint16_t inlineUnit;
    std::int32_t length;
    std::int32_t capacity;
    std::uint32_t gap;
    const char16_t* array;
    std::uint8_t rest[32];
};

static_assert(sizeof(GuestText) == 64);

std::u16string Units(const GuestText& text) {
    if (text.flags & 1) return u"<bogus>";
    const std::int32_t length = text.flags >= 0 ? text.flags >> 5 : text.length;
    if (length == 0) return {};
    Require((text.flags & 0x1f) == 8 && text.capacity == length + 1 && text.array[length] == 0, "a value string is not a read-only alias");
    return {text.array, static_cast<std::size_t>(length)};
}

std::u16string Units(const icu::UnicodeString& text) {
    if (text.isBogus()) return u"<bogus>";
    return {text.getBuffer(), static_cast<std::size_t>(text.length())};
}

constexpr std::size_t ArrayFields = 20;
constexpr std::size_t TableFields = 36;

struct Dump {
    std::string key;
    std::int8_t noFallback = 0;
    std::vector<std::int64_t> numbers;
    std::vector<const void*> pointers;
    std::vector<std::u16string> strings;
    std::array<std::uint8_t, ArrayFields + TableFields> containers{};
    std::vector<std::string> childKeys;
    std::vector<std::int64_t> children;

    bool operator==(const Dump&) const = default;
};

constexpr std::size_t MaxStrings = 16;
const std::array<const char*, 6> MissingKeys{"", "\x01", "decimaL", "decimal ", "missing", "\x7f"};

struct GuestValue {
    std::uint64_t vtable;
    ResourceData data;
    std::uint32_t resource;
    std::uint32_t tail;
};

struct GuestArray {
    const std::uint16_t* items16;
    const std::uint32_t* items32;
    std::int32_t length;
};

struct GuestTable {
    const std::uint16_t* keys16;
    const std::int32_t* keys32;
    const std::uint16_t* items16;
    const std::uint32_t* items32;
    std::int32_t length;
};

void Note(Dump& dump, UErrorCode& status) {
    dump.numbers.push_back(status);
    status = U_ZERO_ERROR;
}

void WalkHost(Dump& dump, const icu::ResourceArray& array, const icu::ResourceTable& table, const icu::ResourceValue& value) {
    icu::ResourceDataValue child;
    child.setData(static_cast<const icu::ResourceDataValue&>(value).getData());
    const auto note = [&](UBool found) {
        dump.children.push_back(found);
        dump.children.push_back(child.getResource());
    };
    for (std::int32_t index = -1; index <= array.getSize(); ++index) note(array.getValue(index, child));
    for (std::int32_t index = -1; index <= table.getSize(); ++index) {
        const char* key = "<untouched>";
        note(table.getKeyAndValue(index, key, child));
        dump.childKeys.push_back(key);
        note(table.findValue(key, child));
    }
    for (const char* const key : MissingKeys) note(table.findValue(key, child));
}

Dump HostDump(const char* key, const icu::ResourceValue& value, UBool noFallback) {
    Dump dump;
    dump.key = key ? key : "<null>";
    dump.noFallback = noFallback;
    UErrorCode status = U_ZERO_ERROR;
    std::int32_t length = 0;
    dump.numbers.push_back(value.getType());
    dump.pointers.push_back(value.getString(length, status));
    dump.numbers.push_back(length);
    Note(dump, status);
    dump.pointers.push_back(value.getIntVector(length, status));
    dump.numbers.push_back(length);
    Note(dump, status);
    dump.pointers.push_back(value.getBinary(length, status));
    dump.numbers.push_back(length);
    Note(dump, status);
    dump.pointers.push_back(value.getAliasString(length, status));
    dump.numbers.push_back(length);
    Note(dump, status);
    dump.numbers.push_back(value.getInt(status));
    Note(dump, status);
    dump.numbers.push_back(value.getUInt(status));
    Note(dump, status);
    const auto array = value.getArray(status);
    std::memcpy(dump.containers.data(), static_cast<const void*>(&array), ArrayFields);
    Note(dump, status);
    const auto table = value.getTable(status);
    std::memcpy(dump.containers.data() + ArrayFields, static_cast<const void*>(&table), TableFields);
    Note(dump, status);
    WalkHost(dump, array, table, value);
    dump.numbers.push_back(value.isNoInheritanceMarker());
    for (const std::int32_t capacity : {static_cast<std::int32_t>(MaxStrings), 1, 0, -1}) {
        std::array<icu::UnicodeString, MaxStrings> strings;
        dump.numbers.push_back(value.getStringArray(strings.data(), capacity, status));
        Note(dump, status);
        for (const auto& string : strings) dump.strings.push_back(Units(string));
        std::array<icu::UnicodeString, MaxStrings> others;
        dump.numbers.push_back(value.getStringArrayOrStringAsArray(others.data(), capacity, status));
        Note(dump, status);
        for (const auto& string : others) dump.strings.push_back(Units(string));
    }
    dump.strings.push_back(Units(value.getStringOrFirstOfArray(status)));
    Note(dump, status);
    return dump;
}

template<class TFunction>
TFunction* Method(const void* object, std::size_t slot) {
    return reinterpret_cast<TFunction*>(const_cast<void*>((*static_cast<const void* const* const*>(object))[slot]));
}

std::array<GuestText, MaxStrings> EmptyTexts() {
    std::array<GuestText, MaxStrings> texts{};
    for (auto& text : texts) text.flags = 2;
    return texts;
}

void WalkGuest(Dump& dump, const void* array, const void* table, const void* value) {
    GuestValue child;
    std::memcpy(&child, value, sizeof(child));
    child.resource = static_cast<std::uint32_t>(RES_BOGUS);
    const auto note = [&](std::int8_t found) {
        dump.children.push_back(found);
        dump.children.push_back(child.resource);
    };
    const std::int32_t arrayLength = static_cast<const GuestArray*>(array)->length;
    for (std::int32_t index = -1; index <= arrayLength; ++index) note(_ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(array, index, &child));
    const std::int32_t tableLength = static_cast<const GuestTable*>(table)->length;
    for (std::int32_t index = -1; index <= tableLength; ++index) {
        const char* key = "<untouched>";
        note(_ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(table, index, &key, &child));
        dump.childKeys.push_back(key);
        note(_ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(table, key, &child));
    }
    for (const char* const key : MissingKeys) note(_ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(table, key, &child));
}

Dump GuestDump(const char* key, void* value, std::int8_t noFallback) {
    using Sized = const void* APS5_VABI(const void*, std::int32_t*, std::int32_t*);
    using Integer = std::int32_t APS5_VABI(const void*, std::int32_t*);
    using Unsigned = std::uint32_t APS5_VABI(const void*, std::int32_t*);
    using Structure = void* APS5_VABI(void*, const void*, std::int32_t*);
    using Strings = std::int32_t APS5_VABI(const void*, GuestText*, std::int32_t, std::int32_t*);
    Dump dump;
    dump.key = key ? key : "<null>";
    dump.noFallback = noFallback;
    std::int32_t status = 0;
    const auto note = [&] {
        dump.numbers.push_back(status);
        status = 0;
    };
    std::int32_t length = 0;
    dump.numbers.push_back(Method<std::int32_t APS5_VABI(const void*)>(value, 3)(value));
    for (const std::size_t slot : {4, 8, 9, 5}) {
        dump.pointers.push_back(Method<Sized>(value, slot)(value, &length, &status));
        dump.numbers.push_back(length);
        note();
    }
    dump.numbers.push_back(Method<Integer>(value, 6)(value, &status));
    note();
    dump.numbers.push_back(Method<Unsigned>(value, 7)(value, &status));
    note();
    alignas(8) std::array<std::uint8_t, sizeof(icu::ResourceArray)> array;
    Require(Method<Structure>(value, 10)(array.data(), value, &status) == array.data(), "getArray result pointer");
    std::memcpy(dump.containers.data(), array.data(), ArrayFields);
    note();
    alignas(8) std::array<std::uint8_t, sizeof(icu::ResourceTable)> table;
    Require(Method<Structure>(value, 11)(table.data(), value, &status) == table.data(), "getTable result pointer");
    std::memcpy(dump.containers.data() + ArrayFields, table.data(), TableFields);
    note();
    WalkGuest(dump, array.data(), table.data(), value);
    dump.numbers.push_back(Method<std::int8_t APS5_VABI(const void*)>(value, 12)(value));
    for (const std::int32_t capacity : {static_cast<std::int32_t>(MaxStrings), 1, 0, -1}) {
        for (const std::size_t slot : {13, 14}) {
            auto texts = EmptyTexts();
            dump.numbers.push_back(Method<Strings>(value, slot)(value, texts.data(), capacity, &status));
            note();
            for (const auto& text : texts) dump.strings.push_back(Units(text));
        }
    }
    GuestText first;
    std::memset(&first, 0xa5, sizeof(first));
    Require(Method<Structure>(value, 15)(&first, value, &status) == &first && first.vtable, "getStringOrFirstOfArray result");
    dump.strings.push_back(Units(first));
    note();

    Require(Method<void* APS5_VABI(const void*)>(value, 2)(value) == nullptr, "class ID of a value");
    length = Untouched;
    status = MemoryError;
    Require(Method<Sized>(value, 4)(value, &length, &status) == nullptr && length == Untouched && status == MemoryError &&
        Method<Integer>(value, 6)(value, &status) == 0, "a value accessor ran after a failure");
    return dump;
}

struct GuestSink {
    const void* const* vtable;
    std::vector<Dump> dumps;
    std::vector<std::int32_t> statuses;
    std::int32_t* status = nullptr;
    std::int32_t failure = 0;
    bool mismatch = false;
};

void APS5_VABI Put(void* self, const char* key, void* value, std::int8_t noFallback, std::int32_t* status) {
    auto& sink = *static_cast<GuestSink*>(self);
    sink.mismatch |= status != sink.status;
    sink.statuses.push_back(*status);
    sink.dumps.push_back(GuestDump(key, value, noFallback));
    if (sink.failure) *status = sink.failure;
}

const std::array<const void*, 4> SinkSlots{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Put)};

struct HostSink : icu::ResourceSink {
    std::vector<Dump> dumps;

    void put(const char* key, icu::ResourceValue& value, UBool noFallback, UErrorCode&) override {
        dumps.push_back(HostDump(key, value, noFallback));
    }
};

std::size_t CompareItems(const char* package, const char* locale, const char* path) {
    const std::string label = std::string(locale) + " " + path;
    UErrorCode hostStatus = U_ZERO_ERROR;
    icu::LocalUResourceBundlePointer host(ures_openDirect(package, locale, &hostStatus));
    Require(U_SUCCESS(hostStatus), label + " host open");
    HostSink expected;
    ures_getAllItemsWithFallback(host.getAlias(), path, expected, hostStatus);
    GuestSink sink{SinkSlots.data(), {}, {}};
    std::int32_t status = 0;
    sink.status = &status;
    ures_getAllItemsWithFallback_nid_postfix(Open(locale, package), path, &sink, &status);
    Require(status == hostStatus, label + " status " + std::to_string(status));
    Require(!sink.mismatch, label + " passed another status pointer");
    Require(sink.dumps.size() == expected.dumps.size(), label + " item count");
    for (std::size_t index = 0; index < sink.dumps.size(); ++index) {
        Require(sink.dumps[index] == expected.dumps[index], label + " item " + std::to_string(index));
        Require(sink.statuses[index] == status, label + " status in put");
    }
    return sink.dumps.size();
}

void CheckAllItems() {
    Require(CompareItems(nullptr, "de_AT", "NumberElements/latn/symbols") == 3, "de_AT, de and root");
    Require(CompareItems(nullptr, "de_AT", "calendar/gregorian/dayNames/format/wide") == 2, "de and root");
    Require(CompareItems(nullptr, "de_AT", "") == 3, "empty path");
    CompareItems(nullptr, "de_AT", "NumberElements/latn/symbols/decimal");
    CompareItems(nullptr, "de", "calendar/buddhist/dayNames");
    CompareItems(nullptr, "supplementalData", "weekData/001");
    CompareItems(nullptr, "supplementalData", "weekData");
    CompareItems(nullptr, "numberingSystems", "numberingSystems/latn/radix");
    CompareItems(CollationPackage, "root", "UCARules");
    CompareItems(CollationPackage, "de", "collations/phonebook/%%CollationBin");
    CompareItems(CollationPackage, "de", "collations/phonebook/Sequence");

    auto* const austria = Open("de_AT");
    GuestSink sink{SinkSlots.data(), {}, {}};
    std::int32_t status = 0;
    sink.status = &status;
    sink.failure = MemoryError;
    ures_getAllItemsWithFallback_nid_postfix(austria, "NumberElements/latn/symbols", &sink, &status);
    Require(status == MemoryError && sink.dumps.size() == 1, "a failing sink did not end the enumeration");
    ures_getAllItemsWithFallback_nid_postfix(Unmapped<UResourceBundle>(), Unmapped<char>(), Unmapped<void>(), &status);
    Require(status == MemoryError && sink.dumps.size() == 1, "getAllItemsWithFallback ran after a failure");
    ures_getAllItemsWithFallback_nid_postfix(austria, nullptr, &sink, &(status = 0));
    Require(status == IllegalArgument, "getAllItemsWithFallback accepted a null path");
    ures_getAllItemsWithFallback_nid_postfix(nullptr, "a", &sink, &(status = 0));
    Require(status == IllegalArgument, "getAllItemsWithFallback accepted a null bundle");
    ures_getAllItemsWithFallback_nid_postfix(austria, "missing", nullptr, &(status = 0));
    Require(status == MissingResource && sink.dumps.size() == 1, "getAllItemsWithFallback found a missing resource");
    status = 0;
    RequireFault([&] { ures_getAllItemsWithFallback_nid_postfix(nullptr, "", &sink, &status); }, "null bundle with an empty path");
    RequireFault([&] { ures_getAllItemsWithFallback_nid_postfix(austria, "", nullptr, &status); }, "null sink");
    RequireFault([&] { ures_getAllItemsWithFallback_nid_postfix(austria, "a", &sink, nullptr); }, "null status");
    StackBundle empty;
    RequireFault([&] { ures_getAllItemsWithFallback_nid_postfix(empty.Get(), "", &sink, &status); }, "initialized stack bundle");
}

void CheckValue() {
    constexpr std::uint64_t Marker = 0x1122334455667788ull;
    auto* const austria = Open("de_AT");
    UErrorCode hostStatus = U_ZERO_ERROR;
    icu::LocalUResourceBundlePointer host(ures_openDirect(nullptr, "de_AT", &hostStatus));
    const auto check = [&](const char* path, std::int32_t expected) {
        icu::StackUResourceBundle hostFillIn;
        icu::ResourceDataValue hostValue;
        hostStatus = U_ZERO_ERROR;
        ures_getValueWithFallback(host.getAlias(), path, hostFillIn.getAlias(), hostValue, hostStatus);
        StackBundle stack;
        GuestValue value{Marker, {}, 0, 0xa5a5a5a5u};
        std::int32_t status = 0;
        ures_getValueWithFallback_nid_postfix(austria, path, stack.Get(), &value, &status);
        Require(status == expected && status == hostStatus, std::string("getValueWithFallback status for ") + path);
        Require(value.vtable == Marker && value.tail == 0xa5a5a5a5u, "getValueWithFallback wrote outside the value's data");
        Require(value.resource == hostValue.getResource() && value.data.pRoot == hostValue.getData().pRoot &&
            value.data.p16BitUnits == hostValue.getData().p16BitUnits && value.data.localKeyLimit == hostValue.getData().localKeyLimit,
            std::string("getValueWithFallback value for ") + path);
        std::int32_t length = 0;
        const char16_t* text = res_getStringNoTrace(&value.data, value.resource, &length);
        return text ? std::u16string(text, length) : std::u16string();
    };
    Require(check("NumberElements/latn/symbols/group", 0) == u"\u00a0", "value of the locale");
    Require(check("NumberElements/latn/symbols/decimal", UsingFallback) == u",", "value of the parent");
    Require(check("NumberElements/latn/symbols/exponential", UsingDefault) == u"E", "value of the root");
    check("", 0);

    GuestValue value{Marker, {}, 7, 0};
    std::int32_t status = 0;
    StackBundle stack;
    ures_getValueWithFallback_nid_postfix(austria, "missing", stack.Get(), &value, &status);
    Require(status == MissingResource && value.resource == 7, "a missing resource changed the value");
    ures_getValueWithFallback_nid_postfix(Unmapped<UResourceBundle>(), Unmapped<char>(), stack.Get(), nullptr, &status);
    Require(status == MissingResource, "getValueWithFallback ran after a failure");
    ures_getValueWithFallback_nid_postfix(austria, nullptr, stack.Get(), &value, &(status = 0));
    Require(status == IllegalArgument && value.resource == 7, "getValueWithFallback accepted a null path");
    ures_getValueWithFallback_nid_postfix(nullptr, "a", stack.Get(), &value, &(status = 0));
    Require(status == IllegalArgument && value.resource == 7, "getValueWithFallback accepted a null bundle");
    status = 0;
    ures_getValueWithFallback_nid_postfix(stack.Get(), "", nullptr, &value, &status);
    Require(status == 0 && value.resource == 0 && !value.data.pRoot, "value of an initialized stack bundle");
    RequireFault([&] { ures_getValueWithFallback_nid_postfix(nullptr, "", stack.Get(), &value, &status); }, "null bundle with an empty path");
    RequireFault([&] { ures_getValueWithFallback_nid_postfix(austria, "", stack.Get(), nullptr, &status); }, "null value");
    RequireFault([&] { ures_getValueWithFallback_nid_postfix(austria, "", stack.Get(), &value, nullptr); }, "null status");
}

void CheckLookups() {
    constexpr std::uint64_t Marker = 0x1122334455667788ull;
    alignas(4) const char keys[] = "alpha\0beta\0gamma";
    const std::array<std::int32_t, 3> keys32{0, 6, 11};
    const std::array<std::uint32_t, 3> items32{URES_MAKE_RESOURCE(URES_INT, 10), URES_MAKE_RESOURCE(URES_INT, 20), URES_MAKE_RESOURCE(URES_INT, 30)};
    GuestValue value{Marker, {}, 7, 0xa5a5a5a5u};
    value.data.pRoot = reinterpret_cast<const std::int32_t*>(keys);
    const GuestTable table{nullptr, keys32.data(), nullptr, items32.data(), 3};
    const GuestArray array{nullptr, items32.data(), 3};

    for (std::int32_t index = 0; index < 3; ++index) {
        const char* key = nullptr;
        value.resource = 7;
        Require(_ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, index, &key, &value) == 1 &&
            key == keys + keys32[index] && value.resource == items32[index], "getKeyAndValue with 32-bit keys");
        value.resource = 7;
        Require(_ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, std::string(key).c_str(), &value) == 1 &&
            value.resource == items32[index], "findValue with 32-bit keys");
        value.resource = 7;
        Require(_ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(&array, index, &value) == 1 && value.resource == items32[index],
            "getValue with 32-bit items");
    }
    value.resource = 7;
    for (const char* const key : {"", "alph", "alphabet", "delta", "zeta"}) {
        Require(_ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, key, &value) == 0 && value.resource == 7, "findValue found a missing key");
    }
    const char* const untouched = "untouched";
    for (const std::int32_t index : {INT32_MIN, -1, 3, INT32_MAX}) {
        const char* key = untouched;
        Require(_ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, index, &key, &value) == 0 && key == untouched &&
            _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(&array, index, &value) == 0 && value.resource == 7, "an index outside the container");
        Require(_ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, index, nullptr, nullptr) == 0 &&
            _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(&array, index, nullptr) == 0, "an index outside the container used the outputs");
    }
    const GuestTable empty{};
    Require(_ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&empty, Unmapped<char>(), Unmapped<void>()) == 0, "findValue in an empty table");
    Require(value.vtable == Marker && value.tail == 0xa5a5a5a5u, "a lookup wrote outside the value's resource");

    const char* key = untouched;
    RequireFault([&] { _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(Unmapped<void>(), "beta", &value); }, "findValue with an unmapped table");
    RequireFault([&] { _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, Unmapped<char>(), &value); }, "findValue with an unmapped key");
    RequireFault([&] { _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, nullptr, &value); }, "findValue with a null key");
    RequireFault([&] { _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, "beta", nullptr); }, "findValue with a null value");
    RequireFault([&] { _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(Unmapped<void>(), 0, &key, &value); }, "getKeyAndValue with an unmapped table");
    RequireFault([&] { _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, 0, nullptr, &value); }, "getKeyAndValue with a null key");
    RequireFault([&] { _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, 0, &key, nullptr); }, "getKeyAndValue with a null value");
    RequireFault([&] { _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(Unmapped<void>(), 0, &value); }, "getValue with an unmapped array");
    RequireFault([&] { _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(&array, 0, nullptr); }, "getValue with a null value");
    const GuestTable broken{nullptr, keys32.data(), nullptr, Unmapped<std::uint32_t>(), 3};
    RequireFault([&] { _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&broken, 0, &key, &value); }, "getKeyAndValue with unmapped items");
    RequireFault([&] { _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&broken, "beta", &value); }, "findValue with unmapped items");
    Require(key == untouched && value.resource == 7, "a faulting lookup changed its outputs");
    errno = 77;
    _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(&table, "beta", &value);
    _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(&table, 0, &key, &value);
    _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(&array, 0, &value);
    Require(errno == 77, "a lookup changed errno");
}

struct RefCountedSink {
    const void* const* vtable;
    GuestText texts[2];
    std::int32_t result = 0;
};

void APS5_VABI PutStrings(void* self, const char*, void* value, std::int8_t, std::int32_t* status) {
    using Strings = std::int32_t APS5_VABI(const void*, GuestText*, std::int32_t, std::int32_t*);
    auto& sink = *static_cast<RefCountedSink*>(self);
    sink.result = Method<Strings>(value, 14)(value, sink.texts, 2, status);
    *status = MemoryError;
}

void CheckStringTargets() {
    const std::array<const void*, 4> slots{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&PutStrings)};
    auto* const shared = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(32));
    *shared = 2;
    RefCountedSink sink{slots.data(), {}};
    sink.texts[0].vtable = &sink;
    sink.texts[0].flags = 4;
    sink.texts[0].array = reinterpret_cast<const char16_t*>(shared + 1);
    std::int32_t status = 0;
    auto* const german = Open("de");
    ures_getAllItemsWithFallback_nid_postfix(german, "NumberElements/latn/symbols/decimal", &sink, &status);
    Require(sink.result == 1 && *shared == 1 && Units(sink.texts[0]) == u"," && sink.texts[0].vtable == &sink,
        "a string target kept its shared buffer or lost its vtable");
    sink.texts[0].flags = 4;
    sink.texts[0].array = reinterpret_cast<const char16_t*>(shared + 1);
    ures_getAllItemsWithFallback_nid_postfix(german, "NumberElements/latn/symbols/decimal", &sink, &(status = 0));
    Require(Units(sink.texts[0]) == u",", "a string target with the last reference");
    sink.texts[0].flags = 16 | 2;
    ures_getAllItemsWithFallback_nid_postfix(german, "NumberElements/latn/symbols/decimal", &sink, &(status = 0));
    Require(sink.texts[0].flags == (16 | 2), "a string with an open buffer changed");
}

struct ErrnoSink {
    const void* const* vtable;
    int seen = 0;
    bool fail = false;
};

void APS5_VABI PutErrno(void* self, const char*, void*, std::int8_t, std::int32_t*) {
    auto& sink = *static_cast<ErrnoSink*>(self);
    sink.seen = errno;
    errno = 55;
    if (sink.fail) throw std::runtime_error("sink");
}

void CheckSinkErrno() {
    const std::array<const void*, 4> slots{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&PutErrno)};
    ErrnoSink sink{slots.data()};
    std::int32_t status = 0;
    auto* const root = Open("root");
    errno = 77;
    ures_getAllItemsWithFallback_nid_postfix(root, "NumberElements", &sink, &status);
    Require(status == 0 && sink.seen == 77 && errno == 55, "errno around a sink");
    sink.fail = true;
    bool thrown = false;
    errno = 77;
    try {
        ures_getAllItemsWithFallback_nid_postfix(root, "NumberElements", &sink, &status);
    } catch (const std::runtime_error& error) {
        thrown = std::strcmp(error.what(), "sink") == 0;
    }
    Require(thrown, "an exception from a sink was lost");
    Require(errno == 55, "errno of a throwing sink was lost");
    Find(root, "NumberElements/latn/symbols/decimal", 0);
}

void CheckErrno() {
    errno = 77;
    std::int32_t status = 0;
    auto* const german = Open("de");
    Find(german, "NumberElements/latn/symbols", 0);
    ures_getNextString_nid_postfix(german, nullptr, nullptr, &status);
    ures_getVersionNumber_nid_postfix(german);
    ures_resetIterator_nid_postfix(german);
    Require(errno == 77, "errno changed");
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 3, "expected the core and collation data directories");
        ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
        std::int32_t status = 0;
        uloc_setDefault_nid_postfix("en_US", &status);
        RegisterData(argv[1], argv[2]);
        CheckOpenDirect();
        CheckGetByKey();
        CheckDirectKeys();
        CheckReusedSource();
        CheckIteration();
        CheckVersion();
        CheckAllItems();
        CheckValue();
        CheckLookups();
        CheckStringTargets();
        CheckErrno();
        CheckSinkErrno();
        CheckBrokenAlias();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
