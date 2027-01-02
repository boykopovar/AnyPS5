#include "prx/libSceJson/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <clocale>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace SceJson;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "SceJson check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

constexpr int ErrorParse = static_cast<int>(0x80848101);
constexpr int ErrorNoMemory = static_cast<int>(0x80848102);
constexpr int ErrorFileOpen = static_cast<int>(0x80848103);
constexpr int ErrorNotRoot = static_cast<int>(0x80848104);
constexpr int ErrorFileBufferSize = static_cast<int>(0x80848105);
constexpr int ErrorNotInitialized = static_cast<int>(0x80848110);
constexpr int ErrorAlreadyInitialized = static_cast<int>(0x80848111);

static long liveAllocations = 0;
static int failAllocation = 0;
static bool throwOnFailAllocation = false;
static std::function<void()> onAllocate;
static std::function<void()> onDeallocate;

static void RunOnce(std::function<void()>& callback) {
    if (callback) std::exchange(callback, nullptr)();
}

static void* APS5_VABI TestAllocate(MemAllocator*, std::size_t size, void* userData) {
    RunOnce(onAllocate);
    Require(userData == &liveAllocations);
    if (failAllocation != 0 && --failAllocation == 0) {
        if (throwOnFailAllocation) throw std::runtime_error("allocator failed");
        return nullptr;
    }
    ++liveAllocations;
    return std::malloc(size);
}

static void APS5_VABI TestDeallocate(MemAllocator*, void* pointer, void* userData) {
    RunOnce(onDeallocate);
    Require(userData == &liveAllocations);
    if (pointer != nullptr) --liveAllocations;
    std::free(pointer);
}

static void* const allocatorVtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestDeallocate)};
static MemAllocator allocator {allocatorVtable};

static const char* Text(const String* text) {
    return text->capacity > 15 ? text->storage.pointer : text->storage.buffer;
}

static String MakeString(const char* source) {
    String text {};
    const std::size_t size = std::strlen(source);
    text.size = size;
    if (size <= 15) {
        text.capacity = 15;
        std::memcpy(text.storage.buffer, source, size + 1);
    } else {
        text.capacity = size;
        text.storage.pointer = static_cast<char*>(_ZN3sce4Json6MallocEm_nid_no_patch(size + 1));
        std::memcpy(text.storage.pointer, source, size + 1);
    }
    return text;
}

static void FreeString(String& text) {
    if (text.capacity > 15) _ZN3sce4Json4FreeEPv_nid_no_patch(text.storage.pointer);
}

static String EmptyString() {
    return MakeString("");
}

static int Parse(Value& value, const std::string& text) {
    return _ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&value, text.data(), text.size());
}

static std::string Serialize(Value& value) {
    String out = EmptyString();
    Require(_ZN3sce4Json5Value9serializeERSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&value, &out) == 0);
    std::string result(Text(&out), out.size);
    FreeString(out);
    return result;
}

static const Value& Member(const Value& value, const char* key) {
    return *_ZNK3sce4Json5ValueixEPKc_nid_no_patch(&value, key);
}

static const Value& Element(const Value& value, std::size_t index) {
    return *_ZNK3sce4Json5ValueixEm_nid_no_patch(&value, index);
}

static void Uninitialized() {
    Require(_ZN3sce4Json6MallocEm_nid_no_patch(16) == nullptr);
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    Require(Parse(value, "1") == ErrorNotInitialized);
    String out = EmptyString();
    Require(_ZN3sce4Json5Value9serializeERSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&value, &out) == ErrorNotInitialized);
    Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKc_nid_no_patch(&value, "missing.json") == ErrorNotInitialized);
    Value dirty {};
    std::memset(&dirty, 0x5a, sizeof(dirty));
    _ZN3sce4Json5ValueC1ENS0_9ValueTypeE_nid_no_patch(&dirty, TypeArray);
    Require(dirty.type == TypeArray && dirty.payload.array == nullptr);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&dirty);
    Value scalar {};
    _ZN3sce4Json5ValueC1El_nid_no_patch(&scalar, 5);
    _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(&scalar, TypeString);
    Require(scalar.type == TypeString && scalar.payload.string == nullptr);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&scalar);
}

static void Document() {
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    const std::string text = " {\"b\": [1, -2, 0.5, 1e2, true, false, null, \"s\\u00e9\\ud83d\\ude00\\/\"],"
                             " \"a\": {\"k\": 18446744073709551615, \"n\": -9223372036854775808, \"m\": -9223372036854775807},"
                             " \"c\": \"x\"} ";
    Require(Parse(root, text) == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&root) == TypeObject);
    Require(_ZNK3sce4Json5Value5countEv_nid_no_patch(&root) == 3);
    const Value& a = Element(root, 0);
    Require(&a == &Member(root, "a"));
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Member(a, "k")) == TypeUInteger);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&Member(a, "k")) == 18446744073709551615ull);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Member(a, "n")) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&Member(a, "n")) == -9223372036854775808.0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Member(a, "m")) == TypeInteger);
    Require(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&Member(a, "m")) == -9223372036854775807ll);
    const Value& b = Member(root, "b");
    Require(_ZNK3sce4Json5Value5countEv_nid_no_patch(&b) == 8);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Element(b, 0)) == TypeUInteger);
    Require(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&Element(b, 0)) == 1);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Element(b, 1)) == TypeInteger);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&Element(b, 1)) == static_cast<std::uint64_t>(-2));
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&Element(b, 2)) == 0.5);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&Element(b, 3)) == 100.0);
    Require(_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&Element(b, 0)) == &_ZN3sce4Json5Value10s_nullrealE_nid_no_patch);
    Require(*_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(&Element(b, 4)));
    Require(!_ZNK3sce4Json5ValuecvbEv_nid_no_patch(&Element(b, 5)));
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&Element(b, 6)) == TypeNull);
    Require(std::strcmp(Text(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&Element(b, 7))), "s\xc3\xa9\xf0\x9f\x98\x80/") == 0);
    Require(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&Element(b, 0)) == _ZN3sce4Json5Value12s_nullstringE_nid_no_patch);
    Require(_ZNK3sce4Json5Value7getRootEv_nid_no_patch(&Element(b, 7)) == &root);
    Require(Serialize(root) ==
        "{\"a\":{\"k\":18446744073709551615,\"m\":-9223372036854775807,\"n\":-9223372036854775807.999900},"
        "\"b\":[1,-2,0.500000,100,true,false,null,\"s\xc3\xa9\xf0\x9f\x98\x80\\/\"],\"c\":\"x\"}");
    String out = EmptyString();
    _ZNK3sce4Json5Value8toStringERSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&Element(b, 7), &out);
    _ZNK3sce4Json5Value8toStringERSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&root, &out);
    Require(std::string(Text(&out), out.size) == "s\xc3\xa9\xf0\x9f\x98\x80/object");
    FreeString(out);

    Value copy {};
    _ZN3sce4Json5ValueC1ERKS1__nid_no_patch(&copy, &root);
    Require(copy.parent == nullptr && copy.root == nullptr);
    Require(Serialize(copy) == Serialize(root));
    String key = MakeString("c");
    Value* c = _ZN3sce4Json5Value10referValueERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&copy, &key);
    Require(c != nullptr);
    _ZN3sce4Json5Value3setEd_nid_no_patch(c, -1.25);
    _ZN3sce4Json5Value4swapERS1__nid_no_patch(c, _ZN3sce4Json5Value10referValueEm_nid_no_patch(_ZN3sce4Json5Value10referValueEm_nid_no_patch(&copy, 1), 6));
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(c) == TypeNull);
    Require(Serialize(copy).find("null,\"s") == std::string::npos && Serialize(copy).find("-1.250000") != std::string::npos);
    FreeString(key);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&copy);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
}

static void RealFormatting() {
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    Require(Parse(root, "[0.0078125,-0.0078125,-0.0,1e23]") == 0);
    Require(Serialize(root) == "[0.007813,-0.007813,-0,99999999999999991611391]");

    String out = MakeString("value=");
    _ZNK3sce4Json5Value8toStringERSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&Element(root, 3), &out);
    Require(std::string(Text(&out), out.size) == "value=99999999999999991611391");
    FreeString(out);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
}

static Value fallback {};
static int callbackCalls = 0;
static const Value* callbackParent = nullptr;
static ValueType callbackType = TypeNull;

static const Value& APS5_VABI OnNullAccess(ValueType type, const Value* parent, void* context) {
    Require(context == &callbackCalls);
    ++callbackCalls;
    callbackType = type;
    callbackParent = parent;
    return fallback;
}

static void NullAccess() {
    _ZN3sce4Json5ValueC1El_nid_no_patch(&fallback, 7);
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    Require(_ZN3sce4Json5Value21setNullAccessCallBackEPFRKS1_NS0_9ValueTypeEPS2_PvES6__nid_no_patch(&root, OnNullAccess, &callbackCalls) == ErrorNotRoot);
    Require(Parse(root, "{\"x\": [1]}") == 0);
    const Value& missing = Member(root, "zz");
    Require(&missing == root.root->nullValue);
    Require(_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&missing) == &_ZN3sce4Json5Value13s_nullintegerE_nid_no_patch);
    Value* x = _ZN3sce4Json5Value10referValueEm_nid_no_patch(&root, 0);
    Require(_ZN3sce4Json5Value21setNullAccessCallBackEPFRKS1_NS0_9ValueTypeEPS2_PvES6__nid_no_patch(x, OnNullAccess, &callbackCalls) == ErrorNotRoot);
    Require(_ZN3sce4Json5Value21setNullAccessCallBackEPFRKS1_NS0_9ValueTypeEPS2_PvES6__nid_no_patch(&root, OnNullAccess, &callbackCalls) == 0);
    Require(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&missing) == 7);
    Require(callbackCalls == 1 && callbackType == TypeInteger && callbackParent == &root);
    Require(&Element(*x, 5) == root.root->nullValue);
    Require(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&Member(*x, "a")) == _ZN3sce4Json5Value12s_nullstringE_nid_no_patch);
    Require(Serialize(root) == "{\"x\":[1]}");
    Require(_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&missing) == &_ZN3sce4Json5Value13s_nullintegerE_nid_no_patch);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&fallback);
}

static int APS5_VABI FailingRead(char& character, void* context) {
    auto* remaining = static_cast<int*>(context);
    if (*remaining == 0) return -5;
    --*remaining;
    character = ' ';
    return 0;
}

static int serializeChunks = 0;

static int APS5_VABI CountChunks(String& out, void* context) {
    ++serializeChunks;
    out.size = 0;
    Require(context == &serializeChunks);
    return serializeChunks == 3 ? -9 : 0;
}

static void Errors() {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    Require(Parse(value, "[1,]") == ErrorParse);
    Require(Parse(value, "tru") == ErrorParse);
    Require(Parse(value, "{\"a\" 1}") == ErrorParse);
    Require(Parse(value, "\"a\\x\"") == ErrorParse);
    Require(Parse(value, "\"\\ud800x\"") == ErrorParse);
    Require(Parse(value, "[\"open") == ErrorNoMemory);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeNull);
    Require(Parse(value, "\"abc\"") == 0);
    Require(std::strcmp(Text(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&value)), "abc") == 0);
    Require(Parse(value, "\"de\"") == 0);
    Require(std::strcmp(Text(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&value)), "abcde") == 0);
    _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(&value, TypeNull);
    Require(Parse(value, "\"a\\\"\"") == 0);
    Require(std::strcmp(Text(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&value)), "a\"") == 0);
    _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(&value, TypeNull);
    Require(Parse(value, "\"\\u0041\"") == 0);
    Require(std::strcmp(Text(_ZNK3sce4Json5Value9getStringEv_nid_no_patch(&value)), "A") == 0);
    Require(Parse(value, "\"abc") == ErrorNoMemory);
    Require(Parse(value, "1 garbage") == 0);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == 1);
    Require(Parse(value, "true false") == 0);
    Require(*_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(&value));
    Require(Parse(value, "1e") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 1.0);
    Require(Parse(value, "1e+") == 0);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 1.0);
    Require(Parse(value, "1.2.3") == 0);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 1.2);
    Require(Parse(value, "1-2") == 0);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 1.0);
    Require(Parse(value, "-") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeInteger);
    Require(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&value) == 0);
    Require(Parse(value, "18446744073709551615") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeUInteger);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == 18446744073709551615ull);
    Require(Parse(value, "18446744073709551616") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 18446744073709551616.0);
    Require(Parse(value, "30000000000000000000") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeUInteger);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == 11553255926290448384ull);
    Require(Parse(value, "-30000000000000000000") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == -30000000000000000000.0);
    Require(Parse(value, "-.") == 0);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 0.0);
    Require(Parse(value, "1e400") == 0);
    Require(std::isinf(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)) && !std::signbit(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)));
    Require(Parse(value, "-1e400") == 0);
    Require(std::isinf(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)) && std::signbit(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)));
    Require(Parse(value, "1e-400") == 0);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 0.0 && !std::signbit(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)));
    Require(Parse(value, "-1e-400") == 0);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 0.0 && std::signbit(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value)));
    const char* previousLocale = std::setlocale(LC_NUMERIC, nullptr);
    const std::string savedLocale = previousLocale != nullptr ? previousLocale : "C";
    for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de-DE", "German_Germany.1252", "fr_FR.UTF-8"}) {
        if (std::setlocale(LC_NUMERIC, name) != nullptr && std::strcmp(std::localeconv()->decimal_point, ",") == 0) {
            Require(Parse(value, "0.5") == 0 && *_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 0.5);
            Require(Parse(value, "1.2.3") == 0 && *_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == 1.2);
            break;
        }
    }
    std::setlocale(LC_NUMERIC, savedLocale.c_str());
    int remaining = 3;
    Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPFiRcPvES5__nid_no_patch(&value, FailingRead, &remaining) == -5);
    Require(Parse(value, "[1, [2, 3], 4]") == 0);
    String out = EmptyString();
    serializeChunks = 0;
    Require(_ZN3sce4Json5Value9serializeERSbIcSt11char_traitsIcENS0_8StlAllocIcEEEPFiS7_PvES8__nid_no_patch(&value, &out, CountChunks, &serializeChunks) == -9);
    Require(serializeChunks == 3);
    FreeString(out);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
}

static int CheckTree(const TreeNode* node, const TreeNode* parent) {
    if (node->isNil) return 1;
    Require(node->parent == parent);
    if (node->color == 0) Require(node->left->color == 1 && node->right->color == 1);
    const int left = CheckTree(node->left, node);
    Require(left == CheckTree(node->right, node));
    return left + (node->color == 1 ? 1 : 0);
}

static void Tree() {
    std::string text = "{";
    std::vector<std::string> keys;
    std::uint32_t seed = 12345;
    for (int index = 0; index < 300; ++index) {
        seed = seed * 1103515245u + 12345u;
        keys.push_back("key" + std::to_string(seed % 100000));
        text += (index ? "," : "") + std::string("\"") + keys.back() + "\":" + std::to_string(index);
    }
    text += "}";
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    Require(Parse(root, text) == 0);
    const Object* object = _ZNK3sce4Json5Value9getObjectEv_nid_no_patch(&root);
    const TreeNode* head = object->head;
    Require(head->isNil == 1 && head->color == 1 && head->parent->color == 1);
    CheckTree(head->parent, head);
    std::size_t count = 0;
    std::string previous;
    for (const TreeNode* node = head->left; node != head; ++count) {
        const std::string key(Text(&node->key), node->key.size);
        Require(count == 0 || previous < key);
        previous = key;
        if (!node->right->isNil) {
            node = node->right;
            while (!node->left->isNil) node = node->left;
        } else {
            const TreeNode* parent = node->parent;
            while (!parent->isNil && node == parent->right) {
                node = parent;
                parent = node->parent;
            }
            node = parent;
        }
    }
    Require(count == object->size && static_cast<int>(count) == _ZNK3sce4Json5Value5countEv_nid_no_patch(&root));
    Value copy {};
    _ZN3sce4Json5ValueC1ERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(&copy, object);
    CheckTree(copy.payload.object->head->parent, copy.payload.object->head);
    Require(Serialize(copy) == Serialize(root));
    Value list {};
    _ZN3sce4Json5ValueC1ENS0_9ValueTypeE_nid_no_patch(&list, TypeArray);
    Require(Parse(list, "[1, 2, 3]") == 0);
    Value shorter {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&shorter);
    Require(Parse(shorter, "[\"x\"]") == 0);
    _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(&list, _ZNK3sce4Json5Value8getArrayEv_nid_no_patch(&shorter));
    Require(Serialize(list) == "[\"x\"]");
    _ZN3sce4Json5Value3setERKS1__nid_no_patch(&shorter, &copy);
    Require(_ZNK3sce4Json5Value5countEv_nid_no_patch(&shorter) == static_cast<int>(count));
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&shorter);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&list);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&copy);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
}

static void Reparse(Value& value, const char* text) {
    _ZN3sce4Json5Value5clearEv_nid_no_patch(&value);
    Require(Parse(value, text) == 0);
}

static void Descendants() {
    const long baseline = liveAllocations;
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    Reparse(root, "{\"inner\": {\"name\": \"a member text beyond sixteen bytes\", \"list\": [1, 2, 3]}, \"other\": 4}");
    _ZN3sce4Json5ValueaSERKS1__nid_no_patch(&root, &Member(root, "inner"));
    Require(Serialize(root) == "{\"list\":[1,2,3],\"name\":\"a member text beyond sixteen bytes\"}");
    Reparse(root, "[[\"an element text beyond sixteen bytes\", [5, 6]], 7]");
    _ZN3sce4Json5Value3setERKS1__nid_no_patch(&root, &Element(root, 0));
    Require(Serialize(root) == "[\"an element text beyond sixteen bytes\",[5,6]]");
    Reparse(root, "[\"a string element beyond sixteen bytes\", 8]");
    _ZN3sce4Json5ValueaSERKS1__nid_no_patch(&root, &Element(root, 0));
    Require(Serialize(root) == "\"a string element beyond sixteen bytes\"");
    Reparse(root, "[{\"text\": \"a nested string beyond sixteen bytes\"}]");
    _ZN3sce4Json5Value3setERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&root, _ZNK3sce4Json5Value9getStringEv_nid_no_patch(&Member(Element(root, 0), "text")));
    Require(Serialize(root) == "\"a nested string beyond sixteen bytes\"");
    Reparse(root, "{\"items\": [\"an item text beyond sixteen bytes\", {\"y\": [9]}]}");
    _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(&root, _ZNK3sce4Json5Value8getArrayEv_nid_no_patch(&Member(root, "items")));
    Require(Serialize(root) == "[\"an item text beyond sixteen bytes\",{\"y\":[9]}]");
    Reparse(root, "[0, {\"k\": \"a value text beyond sixteen bytes\"}]");
    _ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(&root, _ZNK3sce4Json5Value9getObjectEv_nid_no_patch(&Element(root, 1)));
    Require(Serialize(root) == "{\"k\":\"a value text beyond sixteen bytes\"}");
    Reparse(root, "{\"a member key beyond sixteen bytes\": 1}");
    const Object* object = _ZNK3sce4Json5Value9getObjectEv_nid_no_patch(&root);
    _ZN3sce4Json5Value3setERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&root, &object->head->left->key);
    Require(Serialize(root) == "\"a member key beyond sixteen bytes\"");
    Reparse(root, "[\"a self assigned text beyond sixteen\"]");
    const Array* array = _ZNK3sce4Json5Value8getArrayEv_nid_no_patch(&root);
    _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(&root, array);
    Require(_ZNK3sce4Json5Value8getArrayEv_nid_no_patch(&root) == array && Serialize(root) == "[\"a self assigned text beyond sixteen\"]");
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
    Require(liveAllocations == baseline);
}

static void Ancestors() {
    const long baseline = liveAllocations;
    Value root {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&root);
    Reparse(root, "[7,8]");
    Value* child = _ZN3sce4Json5Value10referValueEm_nid_no_patch(&root, 0);
    _ZN3sce4Json5ValueaSERKS1__nid_no_patch(child, &root);
    Require(Serialize(root) == "[[7,8],8]");

    Reparse(root, "{\"child\":7,\"second\":8}");
    child = _ZN3sce4Json5Value10referValueEm_nid_no_patch(&root, 0);
    _ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(child, _ZNK3sce4Json5Value9getObjectEv_nid_no_patch(&root));
    Require(Serialize(root) == "{\"child\":{\"child\":7,\"second\":8},\"second\":8}");

    Reparse(root, "[{\"n\":5}]");
    Value copy {};
    _ZN3sce4Json5ValueC1ERKS1__nid_no_patch(&copy, &root);
    Value* object = _ZN3sce4Json5Value10referValueEm_nid_no_patch(&copy, 0);
    child = _ZN3sce4Json5Value10referValueEm_nid_no_patch(object, 0);
    _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(child, _ZNK3sce4Json5Value8getArrayEv_nid_no_patch(&copy));
    Require(Serialize(copy) == "[{\"n\":[{\"n\":5}]}]");
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&copy);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&root);
    Require(liveAllocations == baseline);
}

static void Files() {
    const char* path = "guest_sce_json.tmp";
    std::FILE* file = std::fopen(path, "wb");
    Require(file != nullptr);
    std::fputs(" {\"name\": \"value with more than four bytes\", \"list\": [1, 2.5]} ", file);
    std::fclose(file);
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKc_nid_no_patch(&value, path) == 0);
    Require(Serialize(value) == "{\"list\":[1,2.500000],\"name\":\"value with more than four bytes\"}");
    Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKc_nid_no_patch(&value, "guest_sce_json_missing.tmp") == ErrorFileOpen);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    std::remove(path);
}

static void FailedInitialize(InitParameter& parameter) {
    for (const bool throwing : {false, true}) {
        throwOnFailAllocation = throwing;
        for (int failAt = 1; failAt <= 6; ++failAt) {
            Initializer initializer {};
            _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
            failAllocation = failAt;
            bool threw = false;
            try {
                _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter);
            } catch (...) {
                threw = true;
            }
            failAllocation = 0;
            Require(threw && !initializer.initialized && liveAllocations == 0);
            Require(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr && _ZN3sce4Json5Value12s_nullstringE_nid_no_patch == nullptr);
            Require(_ZN3sce4Json5Value11s_nullarrayE_nid_no_patch == nullptr && _ZN3sce4Json5Value12s_nullobjectE_nid_no_patch == nullptr);
        }
    }
    throwOnFailAllocation = false;
}

static void FailedCopy(const char* text, void (*assign)(Value&), const char* expected) {
    const long baseline = liveAllocations;
    for (int failAt = 1;; ++failAt) {
        Require(failAt <= 64);
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        Require(Parse(value, text) == 0);
        failAllocation = failAt;
        bool threw = false;
        try {
            assign(value);
        } catch (int code) {
            threw = code == -1;
        }
        failAllocation = 0;
        if (!threw) Require(Serialize(value) == expected);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        Require(liveAllocations == baseline);
        if (!threw) return;
    }
}

static void AllocationFailures() {
    const long baseline = liveAllocations;
    for (int failAt = 1; failAt <= 2; ++failAt) {
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        Require(Parse(value, "{\"a\":1}") == 0);
        failAllocation = failAt;
        bool threw = false;
        try {
            _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(&value, TypeArray);
        } catch (int code) {
            threw = (code == -1);
        }
        failAllocation = 0;
        Require(threw && value.type == TypeNull && value.payload.array == nullptr);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        Require(liveAllocations == baseline);
    }
    for (int failAt = 1; failAt <= 2; ++failAt) {
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        Require(Parse(value, "[1,2]") == 0);
        failAllocation = failAt;
        bool threw = false;
        try {
            _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(&value, TypeObject);
        } catch (int code) {
            threw = (code == -1);
        }
        failAllocation = 0;
        Require(threw && value.type == TypeNull && value.payload.object == nullptr);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        Require(liveAllocations == baseline);
    }
    for (int failAt = 1; failAt <= 2; ++failAt) {
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        failAllocation = failAt;
        bool threw = false;
        try {
            _ZN3sce4Json5Value9setParentEPKS1__nid_no_patch(&value, nullptr);
        } catch (int code) {
            threw = (code == -1);
        }
        failAllocation = 0;
        Require(threw && value.root == nullptr);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        Require(liveAllocations == baseline);
    }
    {
        Value parent {};
        Value child {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&parent);
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&child);
        _ZN3sce4Json5Value9setParentEPKS1__nid_no_patch(&child, &parent);
        _ZN3sce4Json5Value9setParentEPKS1__nid_no_patch(&child, nullptr);
        Require(child.root != nullptr && child.root->nullValue != nullptr);
        Require(_ZNK3sce4Json5Value7getRootEv_nid_no_patch(child.root->nullValue) == &child);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&child);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&parent);
        Require(liveAllocations == baseline);
    }
    for (int failAt = 1; failAt <= 8; ++failAt) {
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        Require(Parse(value, "\"populated string with heap storage\"") == 0);
        failAllocation = failAt;
        const int result = Parse(value, "{\"k\":[1,2,\"value\"],\"m\":{\"n\":true}}");
        failAllocation = 0;
        Require(result == ErrorNoMemory && value.type == TypeNull);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        Require(liveAllocations == baseline);
    }
    FailedCopy("[7,8]", [](Value& value) { _ZN3sce4Json5Value3setERKS1__nid_no_patch(_ZN3sce4Json5Value10referValueEm_nid_no_patch(&value, 0), &value); }, "[[7,8],8]");
    FailedCopy("[\"destination text with ample existing capacity\", [\"source text longer than sixteen bytes\"]]",
        [](Value& value) { _ZN3sce4Json5ValueaSERKS1__nid_no_patch(&value, &Element(value, 1)); }, "[\"source text longer than sixteen bytes\"]");
    FailedCopy("[{\"k\": \"a value text longer than sixteen bytes\"}]",
        [](Value& value) { _ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(&value, _ZNK3sce4Json5Value9getObjectEv_nid_no_patch(&Element(value, 0))); },
        "{\"k\":\"a value text longer than sixteen bytes\"}");
}

static void AllocatorChangesValue() {
    Value other {};
    const auto check = [&](std::function<void()>& callback, const char* text, void (*change)(Value*), ValueType type) {
        Value value {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
        Require(Parse(value, text) == 0);
        value.parent = nullptr;
        callback = [&] { value.parent = &other; };
        change(&value);
        Require(!callback && value.parent == &other && value.type == type);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    };
    const char* text = "\"a string that is longer than fifteen\"";
    check(onDeallocate, text, [](Value* value) { _ZN3sce4Json5Value5clearEv_nid_no_patch(value); }, TypeNull);
    check(onDeallocate, text, [](Value* value) { _ZN3sce4Json5Value3setEb_nid_no_patch(value, true); }, TypeBoolean);
    check(onDeallocate, text, [](Value* value) { _ZN3sce4Json5Value3setEl_nid_no_patch(value, -9); }, TypeInteger);
    check(onDeallocate, text, [](Value* value) { _ZN3sce4Json5Value3setEm_nid_no_patch(value, 9); }, TypeUInteger);
    check(onDeallocate, text, [](Value* value) { _ZN3sce4Json5Value3setEd_nid_no_patch(value, 1.5); }, TypeReal);
    check(onAllocate, "null", [](Value* value) { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(value, TypeString); }, TypeString);
}

static InitParameter changingParameter {};
static std::vector<void*> changingUserData;

static void* APS5_VABI ChangingAllocate(MemAllocator*, std::size_t size, void* userData) {
    changingUserData.push_back(userData);
    changingParameter.userData = &changingUserData;
    return std::malloc(size);
}

static void APS5_VABI ChangingDeallocate(MemAllocator*, void* pointer, void*) {
    std::free(pointer);
}

static void AllocatorChangesParameter() {
    static void* const vtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&ChangingAllocate), reinterpret_cast<void*>(&ChangingDeallocate)};
    MemAllocator changing {vtable};
    changingParameter = {&changing, nullptr, 0};
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &changingParameter) == 0);
    Require(changingUserData.size() > 1 && changingUserData[0] == nullptr);
    for (std::size_t index = 1; index < changingUserData.size(); ++index) Require(changingUserData[index] == &changingUserData);
    Require(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
}

static void Dirty(Value& value) {
    std::memset(&value, 0x5a, sizeof(value));
}

static void ScalarConstructors() {
    const long allocations = liveAllocations;
    for (const bool complete : {true, false}) {
        for (const bool flag : {false, true}) {
            Value value {};
            Dirty(value);
            if (complete) _ZN3sce4Json5ValueC1Eb_nid_no_patch(&value, flag);
            else _ZN3sce4Json5ValueC2Eb_nid_no_patch(&value, flag);
            Require(value.parent == nullptr && value.root == nullptr && value.reserved == 0x5a5a5a5au);
            Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeBoolean);
            Require(value.payload.uinteger == (flag ? 1u : 0u));
            Require(_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(&value) == &value.payload.boolean);
            Require(*_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(&value) == flag);
            Require(_ZNK3sce4Json5ValuecvbEv_nid_no_patch(&value) == flag);
            Require(_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&value) == &_ZN3sce4Json5Value13s_nullintegerE_nid_no_patch);
            Require(_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == &_ZN3sce4Json5Value10s_nullrealE_nid_no_patch);
            Require(Serialize(value) == (flag ? "true" : "false"));
            _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        }
        for (const std::uint64_t number : {0ull, 1ull, 0x8000000000000000ull, 18446744073709551615ull}) {
            Value value {};
            Dirty(value);
            if (complete) _ZN3sce4Json5ValueC1Em_nid_no_patch(&value, number);
            else _ZN3sce4Json5ValueC2Em_nid_no_patch(&value, number);
            Require(value.parent == nullptr && value.root == nullptr && value.reserved == 0x5a5a5a5au);
            Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeUInteger);
            Require(_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == &value.payload.uinteger);
            Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == number);
            Require(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&value) == static_cast<std::int64_t>(number));
            Require(_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(&value) == &_ZN3sce4Json5Value10s_nullboolE_nid_no_patch);
            Require(_ZNK3sce4Json5ValuecvbEv_nid_no_patch(&value) == (number != 0));
            Require(Serialize(value) == std::to_string(number));
            _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        }
        struct RealCase { double number; const char* text; };
        for (const RealCase& real : {RealCase{0.0, "0"}, RealCase{3.0, "3"}, RealCase{-1.5, "-1.500000"}, RealCase{0.25, "0.250000"}}) {
            Value value {};
            Dirty(value);
            if (complete) _ZN3sce4Json5ValueC1Ed_nid_no_patch(&value, real.number);
            else _ZN3sce4Json5ValueC2Ed_nid_no_patch(&value, real.number);
            Require(value.parent == nullptr && value.root == nullptr && value.reserved == 0x5a5a5a5au);
            Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
            Require(_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == &value.payload.real);
            Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&value) == real.number);
            Require(_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(&value) == &_ZN3sce4Json5Value13s_nullintegerE_nid_no_patch);
            Require(_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&value) == &_ZN3sce4Json5Value14s_nulluintegerE_nid_no_patch);
            Require(_ZNK3sce4Json5ValuecvbEv_nid_no_patch(&value) == (real.number != 0.0));
            Require(Serialize(value) == real.text);
            _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
        }
    }
    Value integer {};
    Dirty(integer);
    _ZN3sce4Json5ValueC2El_nid_no_patch(&integer, -9223372036854775807ll - 1);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&integer) == TypeInteger);
    Require(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(&integer) == 0x8000000000000000ull);
    Require(Serialize(integer) == "-9223372036854775808");
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&integer);
    Value typed {};
    Dirty(typed);
    _ZN3sce4Json5ValueC2ENS0_9ValueTypeE_nid_no_patch(&typed, TypeReal);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&typed) == TypeReal);
    Require(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&typed) == 0.0 && !std::signbit(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(&typed)));
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&typed);
    Require(liveAllocations == allocations);
}

static void ScalarReferences() {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    _ZN3sce4Json5Value3setEb_nid_no_patch(&value, true);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeBoolean);
    auto* boolean = _ZN3sce4Json5Value12referBooleanEv_nid_no_patch(&value);
    Require(boolean && *boolean);
    *boolean = false;
    Require(Serialize(value) == "false");

    _ZN3sce4Json5Value3setEl_nid_no_patch(&value, -4294967297ll);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeInteger);
    auto* integer = _ZN3sce4Json5Value12referIntegerEv_nid_no_patch(&value);
    Require(integer && *integer == -4294967297ll);
    *integer = -9223372036854775807ll - 1;
    Require(Serialize(value) == "-9223372036854775808");

    _ZN3sce4Json5Value3setEm_nid_no_patch(&value, 0x8000000000000001ull);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeUInteger);
    auto* uinteger = _ZN3sce4Json5Value13referUIntegerEv_nid_no_patch(&value);
    Require(uinteger && *uinteger == 0x8000000000000001ull);
    *uinteger = 18446744073709551615ull;
    Require(Serialize(value) == "18446744073709551615");

    _ZN3sce4Json5Value3setEd_nid_no_patch(&value, 0.25);
    Require(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(&value) == TypeReal);
    auto* real = _ZN3sce4Json5Value9referRealEv_nid_no_patch(&value);
    Require(real && *real == 0.25);
    *real = -1.5;
    Require(Serialize(value) == "-1.500000");
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
}

int main() {
    Uninitialized();
    AllocatorChangesParameter();
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    InitParameter parameter {&allocator, &liveAllocations, 0};
    FailedInitialize(parameter);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter) == 0);
    Initializer second {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&second);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&second, &parameter) == ErrorAlreadyInitialized);
    Require(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&second) == ErrorNotInitialized);
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKc_nid_no_patch(&value, "missing.json") == ErrorFileBufferSize);
    Document();
    RealFormatting();
    ScalarConstructors();
    ScalarReferences();
    NullAccess();
    Errors();
    Tree();
    Descendants();
    Ancestors();
    AllocationFailures();
    AllocatorChangesValue();
    Require(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
    Require(liveAllocations == 0);
    parameter.fileBufferSize = 4;
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter) == 0);
    Files();
    _ZN3sce4Json11InitializerD1Ev_nid_no_patch(&initializer);
    Require(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr && liveAllocations == 0);
    return 0;
}
