#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

constexpr std::int32_t OctetStringType = 4;
constexpr std::int32_t ObjectType = 6;
constexpr std::int64_t NdefFlag = 0x10;
constexpr std::int32_t DynamicObject = 0x01;
constexpr std::int32_t DynamicData = 0x08;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL 3 ASN1_TYPE_free check failed at line %u\n", location.line());
    std::abort();
}

void RequireFault(Asn1Type* value, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        ASN1_TYPE_free_nid_postfix(value);
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted, location);
}

void InitializeHeap() {
    void* const api[10] {};
    ApplicationHeapRegister_nid_no_patch(api);
}

template<typename T> T* Allocate() {
    auto* value = static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
    Require(value != nullptr);
    return value;
}

Asn1Type* Wrap(std::int32_t type, void* value) {
    auto* wrapper = Allocate<Asn1Type>();
    wrapper->type = type;
    wrapper->value.pointer = value;
    return wrapper;
}

void TestStrings() {
    auto* data = static_cast<unsigned char*>(malloc_nid_postfix(4));
    Require(data != nullptr);
    auto* string = Allocate<Asn1String>();
    *string = {-1, OctetStringType, data, 0};
    Asn1Type* value = Wrap(OctetStringType, string);
    RequireFault(value);
    free_nid_postfix(data);
    free_nid_postfix(string);
    free_nid_postfix(value);

    data = static_cast<unsigned char*>(malloc_nid_postfix(4));
    Require(data != nullptr);
    string = Allocate<Asn1String>();
    *string = {-1, OctetStringType, data, NdefFlag};
    ASN1_TYPE_free_nid_postfix(Wrap(OctetStringType, string));
    free_nid_postfix(data);

    string = Allocate<Asn1String>();
    *string = {-1, OctetStringType, nullptr, 0};
    ASN1_TYPE_free_nid_postfix(Wrap(OctetStringType, string));
}

void TestObjects() {
    auto* data = static_cast<unsigned char*>(malloc_nid_postfix(4));
    Require(data != nullptr);
    auto* object = Allocate<LibreSslAsn1Object>();
    object->length = -1;
    object->data = data;
    object->flags = DynamicObject | DynamicData;
    Asn1Type* value = Wrap(ObjectType, object);
    RequireFault(value);
    free_nid_postfix(data);
    free_nid_postfix(object);
    free_nid_postfix(value);

    static const unsigned char fixed[] {0x2a};
    object = Allocate<LibreSslAsn1Object>();
    object->length = -1;
    object->data = fixed;
    object->flags = DynamicObject;
    ASN1_TYPE_free_nid_postfix(Wrap(ObjectType, object));

    object = Allocate<LibreSslAsn1Object>();
    object->length = -1;
    object->flags = DynamicObject | DynamicData;
    ASN1_TYPE_free_nid_postfix(Wrap(ObjectType, object));
}

}

int main() {
    InitializeHeap();
    TestStrings();
    TestObjects();
    std::puts("libSceLibreSsl3 ASN1_TYPE_free tests passed");
}
