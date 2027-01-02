#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

std::unordered_map<void*, std::size_t> allocations;
int allocationsUntilFailure = -1;

void Require(bool condition, std::source_location location = std::source_location::current());

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return nullptr;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    void* result = std::malloc(size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, size);
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return nullptr;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    void* result = std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, count * size);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return nullptr;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    if (!pointer) return Allocate_nid_no_patch(size);
    Require(allocations.erase(pointer) == 1);
    void* result = std::realloc(pointer, size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, size);
    return result;
}

void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void Require(bool condition, std::source_location location) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509V3_EXT_conf_nid check failed at line %u\n", location.line());
    std::abort();
}

template <typename Callable>
void RequireNotImplemented(Callable call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
}

LibreSsl3X509Extension* Conf(int nid, const char* value, void* conf = nullptr) {
    return X509V3_EXT_conf_nid_nid_postfix(conf, nullptr, nid, value);
}

void CheckValue(LibreSsl3X509Extension* extension, int nid, int critical,
    const std::vector<unsigned char>& expected) {
    Require(extension != nullptr);
    Require(extension->object != nullptr);
    Require(OBJ_obj2nid_nid_postfix(extension->object) == nid);
    Require(extension->critical == critical);
    auto* value = static_cast<Asn1String*>(extension->value);
    Require(value != nullptr);
    Require(value->type == 4);
    Require(value->length == static_cast<std::int32_t>(expected.size()));
    if (!expected.empty()) Require(std::memcmp(value->data, expected.data(), expected.size()) == 0);
    X509_EXTENSION_free_nid_postfix(extension);
    Require(allocations.empty());
}

void TestDer() {
    CheckValue(Conf(83, "DER:03:02:05:A0"), 83, 0, {0x03, 0x02, 0x05, 0xa0});
    CheckValue(Conf(83, "DER:030205a0"), 83, 0, {0x03, 0x02, 0x05, 0xa0});
    CheckValue(Conf(83, "DER:"), 83, 0, {});
    CheckValue(Conf(103, "DER:3000"), 103, 0, {0x30, 0x00});
    CheckValue(Conf(83, "critical,DER:0500"), 83, 1, {0x05, 0x00});
    CheckValue(Conf(83, "critical,  DER:0A0B"), 83, 1, {0x0a, 0x0b});
}

void TestUnmappedValue() {
    Require(Conf(83, reinterpret_cast<const char*>(0x10)) == nullptr);
    Require(allocations.empty());
    CheckValue(Conf(83, "DER:0500"), 83, 0, {0x05, 0x00});
}

void TestAsn1() {
    CheckValue(Conf(83, "ASN1:INTEGER:5"), 83, 0, {0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:INT:0x10"), 83, 0, {0x02, 0x01, 0x10});
    CheckValue(Conf(83, "ASN1:INTEGER:-5"), 83, 0, {0x02, 0x01, 0xfb});
    CheckValue(Conf(83, "ASN1:ENUMERATED:5"), 83, 0, {0x0a, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:BOOLEAN:true"), 83, 0, {0x01, 0x01, 0xff});
    CheckValue(Conf(83, "ASN1:BOOL:FALSE"), 83, 0, {0x01, 0x01, 0x00});
    CheckValue(Conf(83, "ASN1:NULL"), 83, 0, {0x05, 0x00});
    CheckValue(Conf(83, "ASN1:OBJECT:1.2.3"), 83, 0, {0x06, 0x02, 0x2a, 0x03});
    CheckValue(Conf(83, "ASN1:OBJECT:serverAuth"), 83, 0,
        {0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01});
    CheckValue(Conf(83, "ASN1:IA5STRING:abc"), 83, 0, {0x16, 0x03, 'a', 'b', 'c'});
    CheckValue(Conf(83, "ASN1:UTF8String:abc"), 83, 0, {0x0c, 0x03, 'a', 'b', 'c'});
    CheckValue(Conf(83, "ASN1:OCTETSTRING:abc"), 83, 0, {0x04, 0x03, 'a', 'b', 'c'});
    CheckValue(Conf(83, "ASN1:FORMAT:HEX,OCTETSTRING:0102"), 83, 0, {0x04, 0x02, 0x01, 0x02});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:0"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(83, "critical,ASN1:INTEGER:5"), 83, 1, {0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:UTF8String:a,b"), 83, 0, {0x0c, 0x03, 'a', ',', 'b'});
    CheckValue(Conf(83, "ASN1:IA5STRING:a, b "), 83, 0, {0x16, 0x05, 'a', ',', ' ', 'b', ' '});
    CheckValue(Conf(83, "ASN1:OCTETSTRING:x,FORMAT:HEX"), 83, 0,
        {0x04, 0x0c, 'x', ',', 'F', 'O', 'R', 'M', 'A', 'T', ':', 'H', 'E', 'X'});
    CheckValue(Conf(83, "ASN1:FORMAT:UTF8,UTF8String:a,b"), 83, 0, {0x0c, 0x03, 'a', ',', 'b'});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,5"), 83, 0, {0x03, 0x02, 0x02, 0x44});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:9, 0 "), 83, 0, {0x03, 0x03, 0x06, 0x80, 0x40});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+3,3,-0"), 83, 0, {0x03, 0x02, 0x04, 0x90});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-0000"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+0001"), 83, 0, {0x03, 0x02, 0x06, 0x40});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551615"), 83, 0, {0x03, 0x02, 0x06, 0x40});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551609"), 83, 0, {0x03, 0x02, 0x00, 0x01});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551614,1"), 83, 0, {0x03, 0x02, 0x05, 0x60});
    CheckValue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-00018446744073709551608"), 83, 0, {0x03, 0x03, 0x07, 0x00, 0x80});
    CheckValue(Conf(83, "ASN1:FORMAT:HEX,BITSTRING:80"), 83, 0, {0x03, 0x02, 0x00, 0x80});
    CheckValue(Conf(83, "ASN1:FORMAT:HEX,BITSTRING:0100"), 83, 0, {0x03, 0x03, 0x00, 0x01, 0x00});
    CheckValue(Conf(83, "ASN1:BITSTRING:ab"), 83, 0, {0x03, 0x03, 0x00, 'a', 'b'});
    CheckValue(Conf(83, "ASN1:OBJECT:DES-EDE3"), 83, 0, {0x06, 0x00});
    CheckValue(Conf(83, "ASN1:OID:des-ede3"), 83, 0, {0x06, 0x00});
}

void TestMalformed() {
    Require(Conf(83, nullptr) == nullptr);
    Require(Conf(83, "DER:0") == nullptr);
    Require(Conf(83, "DER:0G") == nullptr);
    Require(Conf(83, "DER:0:0") == nullptr);
    Require(Conf(83, "ASN1:") == nullptr);
    Require(Conf(83, "ASN1:INTEGER:xx") == nullptr);
    Require(Conf(83, "ASN1:INTEGER:") == nullptr);
    Require(Conf(83, "ASN1:NOPE:1") == nullptr);
    Require(Conf(83, "ASN1:NULL:x") == nullptr);
    Require(Conf(83, "ASN1:BOOLEAN:maybe") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:HEX,INTEGER:5") == nullptr);
    Require(Conf(83, "ASN1:NULL,INTEGER:5") == nullptr);
    Require(Conf(83, "ASN1:NULL ") == nullptr);
    Require(Conf(83, "ASN1:INTEGER:1,2") == nullptr);
    Require(Conf(83, "ASN1:INTEGER:5 ") == nullptr);
    Require(Conf(83, "ASN1:BOOLEAN:TRUE,x") == nullptr);
    Require(Conf(83, "ASN1:BOOLEAN:true ") == nullptr);
    Require(Conf(83, "ASN1:NULL:,") == nullptr);
    Require(Conf(83, "ASN1:NULL: ") == nullptr);
    Require(Conf(83, "ASN1:OBJECT:1.2.3,4") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,,2") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,x") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1 2") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-1") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+") == nullptr);
    Require(Conf(83, "ASN1:FORMAT:BITLIST,OCTETSTRING:1") == nullptr);
    Require(allocations.empty());
}

void RequireQueue(LibreSsl3X509Extension* extension, std::initializer_list<std::uint64_t> expected,
    std::source_location location = std::source_location::current()) {
    Require(extension == nullptr, location);
    for (const std::uint64_t code : expected) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void TestErrorQueue() {
    ERR_clear_error_nid_postfix();
    RequireQueue(Conf(83, "ASN1:INTEGER:NO"), {0x22fff064, 0x0dfff0b4, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:INT:0x"), {0x22fff064, 0x0dfff0b4, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:NOPE:1"), {0x0dfff0c2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:"), {0x0dfff0c2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:INTEGER,x"), {0x0dfff0bd, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:UTCTIME,x"), {0x0dfff0bd, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT,INTEGER:5"), {0x0dfff0b1, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:XYZ,INTEGER:5"), {0x0dfff0c3, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX"), {0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQUENCE:section"), {0x0dfff0c0, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SET:section", reinterpret_cast<void*>(1)), {0x0dfff0c0, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,INTEGER:5"), {0x0dfff0b9, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,BOOLEAN:TRUE"), {0x0dfff0be, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,OBJECT:1.2"), {0x0dfff0bf, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,IA5:ab"), {0x0dfff0b1, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,OCTETSTRING:1"), {0x0dfff0af, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:NULL:x"), {0x0dfff0b6, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:BOOLEAN:maybe"), {0x22fff068, 0x0dfff0b0, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,OCTETSTRING:0"), {0x22fff070, 0x0dfff0b2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,OCTETSTRING:0g"), {0x22fff071, 0x0dfff0b2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:IA5:\xc3\xa9"), {0x0dfff07c, 0x0dfff041, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:UTF8,IA5:\xc3"), {0x0dfff086, 0x0dfff041, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:UTF8,UTF8:\xed\xa0\x80"), {0x0dfff086, 0x0dfff041, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1x"), {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:"), {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-1"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,-9223372036854775808"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:18446744073709551616"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551616"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-9223372036854775808"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:9223372036854775808"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:99999999999999999999x"), {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551617"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-00018446744073709551617"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744073709551617,1"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-1000000000000000000000000000000"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1000000000000000000000000000000"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:18446744073709551617"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+18446744073709551616"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:18446744073709551615"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+0009223372036854775808"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-9223372036854775807"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-4294967296"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-2147483648"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-0001"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:0,-1"), {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:123456789012345678901234567890"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-123456789012345678901234567890"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:+123456789012345678901234567890"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:99999999999999999999999999999999999999999999999999"
                      "99999999999999999999999999999999999999999999999999"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-99999999999999999999999999999999999999999999999999"
                      "99999999999999999999999999999999999999999999999999"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:123456789012345678901234567890x"),
        {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-123456789012345678901234567890x"),
        {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:99999999999999999999999999999999999999999999999999"
                      "99999999999999999999999999999999999999999999999999x"),
        {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-99999999999999999999999999999999999999999999999999"
                      "999999999999999999999999999999999999999999999999997x"),
        {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:123456789012345678901234567890x,1"),
        {0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:1,99999999999999999999999999999999999999999999999999"
                      "99999999999999999999999999999999999999999999999999"),
        {0x0dfff0bb, 0x0dfff0bc, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:FORMAT:HEX,UTF8:x"), {0x0dfff0b1, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:OID:bogus"), {0x0dfff0b7, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:OBJECT:undefined"), {0x0dfff0b7, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:  OID:UNDEF"), {0x0dfff0b7, 0x22fff074});
    RequireQueue(Conf(748, "bogus"), {0x22fff064});
    RequireQueue(Conf(126, "undefined"), {0x22fff06e});
    RequireQueue(Conf(126, "serverAuth,UNDEF"), {0x22fff06e});
    RequireQueue(Conf(126, "serverAuth:undefined"), {0x22fff06e});
    RequireQueue(Conf(126, "serverAuth,C "), {0x22fff06e});
    RequireQueue(Conf(126, "C\n"), {0x22fff06e});
    RequireQueue(Conf(126, "serverAuth:C\t"), {0x22fff06e});
    RequireQueue(Conf(126, " L \r\n"), {0x22fff06e});
    RequireQueue(Conf(126, "O:C ,serverAuth"), {0x22fff06e});
    RequireQueue(Conf(126, "serverAuth, "), {0x22fff06c, 0x22fff069});
    RequireQueue(Conf(83, ""), {0x22fff06c, 0x22fff069});
    RequireQueue(Conf(83, "digitalSignature,"), {0x22fff06c, 0x22fff069});
    RequireQueue(Conf(83, "digitalSignature:"), {0x22fff06d, 0x22fff069});
    RequireQueue(Conf(126, "serverAuth,,clientAuth"), {0x22fff06c, 0x22fff069});
    RequireQueue(Conf(126, "serverAuth:x,"), {0x22fff06c, 0x22fff069});
    RequireQueue(Conf(126, "serverAuth:,"), {0x22fff06d, 0x22fff069});
    RequireNotImplemented([] { Conf(83, "ASN1:INT:--"); });
    RequireNotImplemented([] { Conf(83, "ASN1:INT:-0x-"); });
    RequireNotImplemented([] { Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-9223372036854775809"); });
    RequireNotImplemented([] { Conf(83, "ASN1:FORMAT:BITLIST,BITSTRING:-18446744071562067968"); });
    ERR_clear_error_nid_postfix();
    Require(allocations.empty());
}

void TestSequenceContext() {
    LibreSsl3X509V3Context context{};
    X509V3_set_ctx_nid_postfix(&context, nullptr, nullptr, nullptr, nullptr, 0);
    const auto conf = [&context](const char* value) {
        return X509V3_EXT_conf_nid_nid_postfix(nullptr, &context, 83, value);
    };
    ERR_clear_error_nid_postfix();
    RequireQueue(conf("ASN1:SEQUENCE:sect"), {0x22fff094, 0x22fff074});
    RequireQueue(conf("ASN1:SEQ:"), {0x22fff094, 0x22fff074});
    RequireQueue(conf("ASN1:FORMAT:HEX,SET:x"), {0x22fff094, 0x22fff074});
    RequireQueue(conf("ASN1:SEQUENCE,x"), {0x0dfff0bd, 0x22fff074});
    CheckValue(conf("ASN1:SEQUENCE"), 83, 0, {0x30, 0x00});
    CheckValue(conf("ASN1:SEQ"), 83, 0, {0x30, 0x00});
    CheckValue(conf("ASN1:SET"), 83, 0, {0x31, 0x00});
    CheckValue(conf("ASN1:FORMAT:HEX,SEQUENCE"), 83, 0, {0x30, 0x00});
    CheckValue(conf("critical,ASN1:SET"), 83, 1, {0x31, 0x00});
    Require(ERR_get_error_nid_postfix() == 0);
    int database = 0;
    context.database = &database;
    RequireNotImplemented([&conf] { conf("ASN1:SEQUENCE:sect"); });
    ERR_clear_error_nid_postfix();
    CheckValue(conf("ASN1:SET"), 83, 0, {0x31, 0x00});
    Require(allocations.empty());
}

void TestWraps() {
    CheckValue(Conf(83, "ASN1:SEQWRAP,UTF8:x"), 83, 0, {0x30, 0x03, 0x0c, 0x01, 'x'});
    CheckValue(Conf(83, "ASN1:SETWRAP,INT:5"), 83, 0, {0x31, 0x03, 0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:BITWRAP,INT:5"), 83, 0, {0x03, 0x04, 0x00, 0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:OCTWRAP,INT:5"), 83, 0, {0x04, 0x03, 0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:SEQWRAP:x,UTF8:x"), 83, 0, {0x30, 0x03, 0x0c, 0x01, 'x'});
    CheckValue(Conf(83, "ASN1:OCTWRAP:,INT:5"), 83, 0, {0x04, 0x03, 0x02, 0x01, 0x05});
    CheckValue(Conf(83, "critical,ASN1: SEQWRAP , INT:5"), 83, 1, {0x30, 0x03, 0x02, 0x01, 0x05});
    CheckValue(Conf(83, "ASN1:OCTWRAP,SEQWRAP,BITWRAP,SETWRAP,NULL"), 83, 0,
        {0x04, 0x09, 0x30, 0x07, 0x03, 0x05, 0x00, 0x31, 0x02, 0x05, 0x00});
    CheckValue(Conf(83, "ASN1:FORMAT:HEX,SEQWRAP,OCT:0102"), 83, 0, {0x30, 0x04, 0x04, 0x02, 0x01, 0x02});
    CheckValue(Conf(83, "ASN1:BITWRAP,FORMAT:BITLIST,BITSTRING:1"), 83, 0,
        {0x03, 0x05, 0x00, 0x03, 0x02, 0x06, 0x40});
    CheckValue(Conf(83, "ASN1:SEQWRAP,UTF8:a,b"), 83, 0, {0x30, 0x05, 0x0c, 0x03, 'a', ',', 'b'});
    std::vector<unsigned char> octets{0x04, 0x81, 0xcb, 0x04, 0x81, 0xc8};
    octets.insert(octets.end(), 200, 'x');
    CheckValue(Conf(83, ("ASN1:OCTWRAP,OCT:" + std::string(200, 'x')).c_str()), 83, 0, octets);
    std::string nested = "ASN1:";
    std::vector<unsigned char> sequences{0x02, 0x01, 0x01};
    for (int depth = 0; depth < 20; ++depth) {
        nested += "SEQWRAP,";
        sequences.insert(sequences.begin(), {0x30, static_cast<unsigned char>(sequences.size())});
    }
    CheckValue(Conf(83, (nested + "INT:1").c_str()), 83, 0, sequences);
    ERR_clear_error_nid_postfix();
    RequireQueue(Conf(83, (nested + "SEQWRAP,INT:1").c_str()), {0x0dfff0ae, 0x22fff074});
    RequireQueue(Conf(83, (nested + "OCTWRAP,NOPE:1").c_str()), {0x0dfff0ae, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQWRAP"), {0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQWRAP:x"), {0x22fff074});
    RequireQueue(Conf(83, "ASN1:seqwrap,INT:5"), {0x0dfff0c2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQWRAP,"), {0x0dfff0c2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SETWRAP,NOPE:1"), {0x0dfff0c2, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:BITWRAP,INT,x"), {0x0dfff0bd, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:OCTWRAP,INT:x"), {0x22fff064, 0x0dfff0b4, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQWRAP,SEQUENCE"), {0x0dfff0c0, 0x22fff074});
    RequireQueue(Conf(83, "ASN1:SEQWRAP,IMP,INT:5"), {0x22fff074});
    RequireQueue(Conf(83, "ASN1:IMP,SEQWRAP,INT:5"), {0x22fff074});
    RequireNotImplemented([] { Conf(83, "ASN1:SEQWRAP,IMP:1,INT:5"); });
    RequireNotImplemented([] { Conf(83, "ASN1:SEQWRAP,EXP:1,INT:5"); });
    ERR_clear_error_nid_postfix();
    LibreSsl3X509V3Context context{};
    X509V3_set_ctx_nid_postfix(&context, nullptr, nullptr, nullptr, nullptr, 0);
    CheckValue(X509V3_EXT_conf_nid_nid_postfix(nullptr, &context, 83, "ASN1:SEQWRAP,SET"), 83, 0,
        {0x30, 0x02, 0x31, 0x00});
    CheckValue(X509V3_EXT_conf_nid_nid_postfix(nullptr, &context, 83, "ASN1:BITWRAP,SEQ"), 83, 0,
        {0x03, 0x03, 0x00, 0x30, 0x00});
    RequireQueue(X509V3_EXT_conf_nid_nid_postfix(nullptr, &context, 83, "ASN1:SEQWRAP,SEQ:sect"),
        {0x22fff094, 0x22fff074});
    Require(allocations.empty());
}

void TestUnknownNid() {
    Require(Conf(0, "DER:0102") == nullptr);
    Require(Conf(0, "ASN1:INTEGER:5") == nullptr);
    Require(Conf(123456, "DER:0102") == nullptr);
    Require(Conf(123456, "ASN1:INTEGER:5") == nullptr);
    Require(Conf(-1, "DER:0102") == nullptr);
    Require(allocations.empty());
}

void TestPlain() {
    CheckValue(Conf(83, "digitalSignature"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(83, "Digital Signature"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(83, "keyCertSign,cRLSign"), 83, 0, {0x03, 0x02, 0x01, 0x06});
    CheckValue(Conf(83, "decipherOnly"), 83, 0, {0x03, 0x03, 0x07, 0x00, 0x80});
    CheckValue(Conf(71, "client,server"), 71, 0, {0x03, 0x02, 0x06, 0xc0});
    CheckValue(Conf(71, "SSL Client"), 71, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(126, "serverAuth"), 126, 0,
        {0x30, 0x0a, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01});
    CheckValue(Conf(126, "serverAuth,clientAuth"), 126, 0,
        {0x30, 0x14, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01,
            0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x02});
    CheckValue(Conf(83, "critical,digitalSignature"), 83, 1, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(126, "serverAuth,idea-cfb"), 126, 0,
        {0x30, 0x0c, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01, 0x06, 0x00});
    CheckValue(Conf(126, "UNDEF:serverAuth"), 126, 0,
        {0x30, 0x0a, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01});
    CheckValue(Conf(126, " O"), 126, 0, {0x30, 0x05, 0x06, 0x03, 0x55, 0x04, 0x0a});
    CheckValue(Conf(126, "CN \t"), 126, 0, {0x30, 0x05, 0x06, 0x03, 0x55, 0x04, 0x03});
    CheckValue(Conf(126, "serverAuth, L"), 126, 0,
        {0x30, 0x0f, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01, 0x06, 0x03, 0x55, 0x04, 0x07});
    CheckValue(Conf(71, " client "), 71, 0, {0x03, 0x02, 0x07, 0x80});
    const char* const ia5 = "example.test";
    std::vector<unsigned char> ia5Expected{0x16, 12};
    ia5Expected.insert(ia5Expected.end(), ia5, ia5 + 12);
    for (const int nid : {72, 73, 74, 75, 76, 77, 78})
        CheckValue(Conf(nid, ia5), nid, 0, ia5Expected);
    CheckValue(Conf(72, "critical,example"), 72, 1, {0x16, 0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e'});
    CheckValue(Conf(82, "0102"), 82, 0, {0x04, 0x02, 0x01, 0x02});
    CheckValue(Conf(82, "01:02:ff"), 82, 0, {0x04, 0x03, 0x01, 0x02, 0xff});
    CheckValue(Conf(82, "critical,00"), 82, 1, {0x04, 0x01, 0x00});
    CheckValue(Conf(748, "3"), 748, 0, {0x02, 0x01, 0x03});
    CheckValue(Conf(748, "-5"), 748, 0, {0x02, 0x01, 0xfb});
    CheckValue(Conf(748, "0x10"), 748, 0, {0x02, 0x01, 0x10});
    CheckValue(Conf(748, "0"), 748, 0, {0x02, 0x01, 0x00});
}

void TestPlainLineBreaks() {
    CheckValue(Conf(83, "digitalSignature,\ncRLSign"), 83, 0, {0x03, 0x02, 0x01, 0x82});
    CheckValue(Conf(83, "digitalSignature,\n cRLSign \r\n"), 83, 0, {0x03, 0x02, 0x01, 0x82});
    CheckValue(Conf(83, "\ndigitalSignature"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    CheckValue(Conf(83, "keyCertSign:\nx"), 83, 0, {0x03, 0x02, 0x02, 0x04});
    CheckValue(Conf(71, "client,\r\nserver"), 71, 0, {0x03, 0x02, 0x06, 0xc0});
    CheckValue(Conf(126, "serverAuth,\nclientAuth"), 126, 0,
        {0x30, 0x14, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01,
            0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x02});
    Require(Conf(83, "digitalSignature\r\nbogus") == nullptr);
    Require(Conf(83, "digitalSignature,\ncRLSign:x") == nullptr);
    Require(Conf(83, "digitalSignature,\n") == nullptr);
    Require(Conf(126, "serverAuth\nclientAuth") == nullptr);
    Require(Conf(126, "serverAuth,\nclientAuth,codeSigning") == nullptr);
    Require(allocations.empty());
}

void TestPlainFailures() {
    Require(Conf(83, "") == nullptr);
    Require(Conf(83, "bogus") == nullptr);
    Require(Conf(83, "digitalSignature,") == nullptr);
    Require(Conf(126, "serverAuth,,clientAuth") == nullptr);
    Require(Conf(13, "commonName") == nullptr);
    Require(Conf(83, "@section") == nullptr);
    RequireNotImplemented([] { Conf(83, "@section", reinterpret_cast<void*>(1)); });
    Require(Conf(82, "0") == nullptr);
    Require(Conf(82, "0G") == nullptr);
    RequireNotImplemented([] { Conf(82, "hash"); });
    RequireNotImplemented([] { Conf(82, "critical,hash"); });
    Require(allocations.empty());
}

void TestBasicConstraints() {
    CheckValue(Conf(87, "CA:TRUE"), 87, 0, {0x30, 0x03, 0x01, 0x01, 0xff});
    CheckValue(Conf(87, "critical, CA:yes, pathlen:0"), 87, 1, {0x30, 0x06, 0x01, 0x01, 0xff, 0x02, 0x01, 0x00});
    CheckValue(Conf(87, "CA:FALSE"), 87, 0, {0x30, 0x00});
    CheckValue(Conf(87, "pathlen:0x80"), 87, 0, {0x30, 0x04, 0x02, 0x02, 0x00, 0x80});
    CheckValue(Conf(87, "CA:TRUE,CA:n"), 87, 0, {0x30, 0x00});
    ERR_clear_error_nid_postfix();
    RequireQueue(Conf(87, "CA:maybe"), {0x22fff068});
    RequireQueue(Conf(87, "CA"), {0x22fff068});
    RequireQueue(Conf(87, "ca:TRUE"), {0x22fff06a});
    RequireQueue(Conf(87, "pathlen"), {0x22fff06d});
    for (const char* value : {"pathlen:x", "pathlen:-", "pathlen:0x", "pathlen:---"})
        RequireQueue(Conf(87, value), {0x22fff064});
    RequireNotImplemented([] { Conf(87, "pathlen:--"); });
    RequireNotImplemented([] { Conf(87, "pathlen:0x-"); });
    RequireQueue(Conf(87, ""), {0x22fff06c, 0x22fff069});
    Require(allocations.empty());
}

void TestAlternativeNames() {
    CheckValue(Conf(85, "DNS:a.example"), 85, 0,
        {0x30, 0x0b, 0x82, 0x09, 'a', '.', 'e', 'x', 'a', 'm', 'p', 'l', 'e'});
    CheckValue(Conf(85, "DNS.1:*.ex.de, DNS.2:localhost"), 85, 0,
        {0x30, 0x14, 0x82, 0x07, '*', '.', 'e', 'x', '.', 'd', 'e', 0x82, 0x09, 'l', 'o', 'c', 'a', 'l', 'h', 'o', 's', 't'});
    CheckValue(Conf(86, "email:a@ex.de"), 86, 0, {0x30, 0x09, 0x81, 0x07, 'a', '@', 'e', 'x', '.', 'd', 'e'});
    CheckValue(Conf(85, "URI:https://u@ex.de:1/p"), 85, 0,
        {0x30, 0x15, 0x86, 0x13, 'h', 't', 't', 'p', 's', ':', '/', '/', 'u', '@', 'e', 'x', '.', 'd', 'e', ':', '1', '/', 'p'});
    CheckValue(Conf(85, "IP:192.168.0.1"), 85, 0, {0x30, 0x06, 0x87, 0x04, 0xc0, 0xa8, 0x00, 0x01});
    CheckValue(Conf(85, "IP:::1"), 85, 0,
        {0x30, 0x12, 0x87, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1});
    CheckValue(Conf(85, "IP:2001:db8::"), 85, 0,
        {0x30, 0x12, 0x87, 0x10, 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    CheckValue(Conf(85, "IP:::ffff:10.0.0.2"), 85, 0,
        {0x30, 0x12, 0x87, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 10, 0, 0, 2});
    CheckValue(Conf(85, "critical,RID:1.2.3"), 85, 1, {0x30, 0x04, 0x88, 0x02, 0x2a, 0x03});
    ERR_clear_error_nid_postfix();
    RequireQueue(Conf(85, "DNS"), {0x22fff07c});
    RequireQueue(Conf(85, "dns:ex.de"), {0x22fff075});
    RequireQueue(Conf(85, "DNSX:ex.de"), {0x22fff075});
    for (const char* value : {"DNS:.ex.de", "DNS:ex.de.", "DNS:a..de", "DNS:-a.de", "DNS:a-.de", "DNS:*.a b",
             "DNS:a*b.de", "email:ex.de", "email:@ex.de", "email:.a@ex.de", "email:a@10.0.0.1", "email:a@",
             "URI:ab", "URI:http://", "URI:http://a@b@c/"}) {
        RequireQueue(Conf(85, value), {0x22fff077});
    }
    RequireQueue(Conf(85, "RID:bogus"), {0x0dfff083, 0x22fff077});
    RequireQueue(Conf(85, "RID:1..2"), {0x0dfff0bb, 0x22fff077});
    RequireQueue(Conf(85, "RID:1.2."), {0x0dfff0bb, 0x22fff077});
    RequireQueue(Conf(85, "RID:1.2.003"), {0x0dfff0bb, 0x22fff077});
    RequireQueue(Conf(85, "RID:1"), {0x0dfff08a, 0x22fff077});
    for (const char* value : {"IP:1.2.3", "IP:256.0.0.1", "IP:1::2::3", "IP:1:2:3", "IP:12345::", "IP:g::1"}) {
        RequireQueue(Conf(85, value), {0x22fff076});
    }
    RequireNotImplemented([] { Conf(85, "email:copy"); });
    RequireNotImplemented([] { Conf(86, "issuer:copy"); });
    RequireNotImplemented([] { Conf(85, "dirName:section"); });
    RequireNotImplemented([] { Conf(85, "otherName:1.2.3;UTF8:x"); });
    Require(allocations.empty());
}

void TestLocations() {
    const std::vector<unsigned char> points{0x30, 0x11, 0x30, 0x0f, 0xa0, 0x0d, 0xa0, 0x0b,
        0x86, 0x09, 'h', 't', 't', 'p', ':', '/', '/', 'c', 'a'};
    CheckValue(Conf(103, "URI:http://ca"), 103, 0, points);
    CheckValue(Conf(857, "URI:http://ca"), 857, 0, points);
    const std::vector<unsigned char> access{0x30, 0x17, 0x30, 0x15, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07,
        0x30, 0x01, 0x86, 0x09, 'h', 't', 't', 'p', ':', '/', '/', 'c', 'a'};
    CheckValue(Conf(177, "OCSP;URI:http://ca"), 177, 0, access);
    CheckValue(Conf(398, "1.3.6.1.5.5.7.48.1;URI:http://ca"), 398, 0, access);
    ERR_clear_error_nid_postfix();
    RequireQueue(Conf(177, "URI:http://ca"), {0x22fff08f});
    RequireQueue(Conf(177, "bogus;URI:http://ca"), {0x0dfff083, 0x22fff077});
    RequireQueue(Conf(177, "1..2;URI:http://ca"), {0x0dfff0bb, 0x22fff077});
    RequireQueue(Conf(177, "OCSP;URI"), {0x22fff07c});
    RequireQueue(Conf(103, "URI:ab"), {0x22fff077});
    RequireNotImplemented([] { Conf(103, "section"); });
    Require(allocations.empty());
}

void TestMethodTable() {
    ERR_clear_error_nid_postfix();
    for (const int nid : {143, 369, 663}) {
        RequireQueue(Conf(nid, "NULL"), {0x22fff081});
        RequireQueue(Conf(nid, ""), {0x22fff081});
        RequireQueue(Conf(nid, "critical,x"), {0x22fff081});
        LibreSsl3X509Extension* generic = Conf(nid, "DER:0500");
        Require(generic != nullptr);
        Require(X509V3_EXT_d2i_nid_postfix(generic) == nullptr);
        Require(ERR_get_error_nid_postfix() == 0);
        CheckValue(generic, nid, 0, {0x05, 0x00});
    }
    for (const int nid : {1018, 1021}) {
        RequireQueue(Conf(nid, "NULL"), {0x22fff067});
        RequireQueue(Conf(nid, ""), {0x22fff067});
        RequireQueue(Conf(nid, "critical,"), {0x22fff067});
        LibreSsl3X509Extension* generic = Conf(nid, "DER:0400");
        Require(generic != nullptr);
        Require(X509V3_EXT_d2i_nid_postfix(generic) == nullptr);
        Require(ERR_get_error_nid_postfix() == 0x33fff069);
        Require(ERR_get_error_nid_postfix() == 0);
        CheckValue(generic, nid, 0, {0x04, 0x00});
    }
    void* const present = reinterpret_cast<void*>(std::uintptr_t{1});
    for (const char* value : {"NULL", "", "anything", "@section", "1,2"}) {
        LibreSsl3X509Extension* poison = Conf(1019, value);
        Require(poison != nullptr);
        Require(X509V3_EXT_d2i_nid_postfix(poison) == present);
        Require(ERR_get_error_nid_postfix() == 0);
        CheckValue(poison, 1019, 0, {0x05, 0x00});
    }
    CheckValue(Conf(1019, "critical,NULL"), 1019, 1, {0x05, 0x00});
    CheckValue(Conf(1019, "critical,"), 1019, 1, {0x05, 0x00});
    CheckValue(Conf(1019, "DER:0101ff"), 1019, 0, {0x01, 0x01, 0xff});
    RequireQueue(Conf(13, "NULL"), {0x22fff081});
    RequireQueue(Conf(1020, "NULL"), {0x22fff081});
    RequireQueue(Conf(0, "NULL"), {0x22fff082});
    CheckValue(Conf(83, "digitalSignature"), 83, 0, {0x03, 0x02, 0x07, 0x80});
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());
}

void TestAllocationFailures() {
    allocationsUntilFailure = 0;
    Require(Conf(83, "DER:0102") == nullptr);
    Require(allocations.empty());
    allocationsUntilFailure = 1;
    Require(Conf(83, "DER:0102") == nullptr);
    Require(allocations.empty());
    allocationsUntilFailure = 2;
    Require(Conf(83, "DER:0102") == nullptr);
    Require(allocations.empty());
    allocationsUntilFailure = -1;
    CheckValue(Conf(83, "DER:0102"), 83, 0, {0x01, 0x02});
}

void TestAddedObjectNames() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();
    const int added = OBJ_create_nid_disambig1_nid_postfix("1.2.3.4", "aps5-conf-sn", "AnyPS5 Conf Name");
    Require(added >= 1056);
    CheckValue(Conf(83, "ASN1:OID:aps5-conf-sn"), 83, 0, {0x06, 0x03, 0x2a, 0x03, 0x04});
    CheckValue(Conf(83, "ASN1:OBJECT:AnyPS5 Conf Name"), 83, 0, {0x06, 0x03, 0x2a, 0x03, 0x04});
    CheckValue(Conf(126, "aps5-conf-sn,AnyPS5 Conf Name"), 126, 0, {
        0x30, 0x0a, 0x06, 0x03, 0x2a, 0x03, 0x04, 0x06, 0x03, 0x2a, 0x03, 0x04,
    });
    const int cnLongCollision = OBJ_create_nid_disambig1_nid_postfix("1.2.3.6", nullptr, "CN");
    Require(cnLongCollision == added + 1);
    CheckValue(Conf(83, "ASN1:OID:CN"), 83, 0, {0x06, 0x03, 0x55, 0x04, 0x03});
    CheckValue(Conf(126, "CN"), 126, 0, {0x30, 0x05, 0x06, 0x03, 0x55, 0x04, 0x03});
    const int cnShortShadow = OBJ_create_nid_disambig1_nid_postfix("1.2.3.7", "CN", nullptr);
    Require(cnShortShadow == cnLongCollision + 1);
    CheckValue(Conf(83, "ASN1:OID:CN"), 83, 0, {0x06, 0x03, 0x2a, 0x03, 0x07});
    const int shadowed = OBJ_create_nid_disambig1_nid_postfix("1.2.3.5", nullptr, "commonName");
    Require(shadowed == cnShortShadow + 1);
    CheckValue(Conf(83, "ASN1:OID:commonName"), 83, 0, {0x06, 0x03, 0x2a, 0x03, 0x05});
    LibreSsl3X509Extension* persisted = Conf(126, "aps5-conf-sn,AnyPS5 Conf Name,1.2.3.8");
    OBJ_cleanup_nid_disambig1_nid_postfix();
    CheckValue(persisted, 126, 0, {
        0x30, 0x0f,
        0x06, 0x03, 0x2a, 0x03, 0x04,
        0x06, 0x03, 0x2a, 0x03, 0x04,
        0x06, 0x03, 0x2a, 0x03, 0x08,
    });
    CheckValue(Conf(83, "ASN1:OID:commonName"), 83, 0, {0x06, 0x03, 0x55, 0x04, 0x03});
    CheckValue(Conf(83, "ASN1:OID:CN"), 83, 0, {0x06, 0x03, 0x55, 0x04, 0x03});
    Require(Conf(83, "ASN1:OID:aps5-conf-sn") == nullptr);
    Require(Conf(83, "ASN1:OBJECT:AnyPS5 Conf Name") == nullptr);
    ERR_clear_error_nid_postfix();
}

void TestDynamicExtensionOwnership() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const int dynamicNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.21", "aps5-ext-sn", "AnyPS5 Ext Long");
    Require(dynamicNid >= 1056);
    const auto* registryObj = reinterpret_cast<const LibreSslAsn1Object*>(OBJ_txt2obj_nid_postfix("aps5-ext-sn", 0));
    Require(registryObj != nullptr && registryObj->nid == dynamicNid && registryObj->flags == 0);

    LibreSsl3X509Extension* ext = Conf(dynamicNid, "critical,DER:01:02:03");
    Require(ext != nullptr && ext->object != nullptr);
    Require(ext->object != registryObj);
    Require(ext->object->data != nullptr && ext->object->data != registryObj->data);
    Require(ext->object->shortName != nullptr && ext->object->shortName != registryObj->shortName);
    Require(ext->object->longName != nullptr && ext->object->longName != registryObj->longName);
    Require(ext->object->nid == dynamicNid);
    Require(ext->object->length == registryObj->length);
    Require(std::memcmp(ext->object->data, registryObj->data, static_cast<std::size_t>(registryObj->length)) == 0);
    Require(std::strcmp(ext->object->shortName, "aps5-ext-sn") == 0);
    Require(std::strcmp(ext->object->longName, "AnyPS5 Ext Long") == 0);
    Require(ext->object->flags == (0x01 | 0x04 | 0x08));
    Require(ext->critical == 1);
    auto* extValue = static_cast<Asn1String*>(ext->value);
    Require(extValue != nullptr && extValue->type == 4 && extValue->length == 3);
    constexpr std::array<unsigned char, 3> expectedPayload{0x01, 0x02, 0x03};
    Require(std::memcmp(extValue->data, expectedPayload.data(), expectedPayload.size()) == 0);
    Require(!allocations.empty());

    X509_EXTENSION_free_nid_postfix(ext);
    Require(allocations.empty());
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-ext-sn") == dynamicNid);
    OBJ_cleanup_nid_disambig1_nid_postfix();

    const int namelessNid = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.22", nullptr, nullptr);
    Require(namelessNid == dynamicNid + 1);
    LibreSsl3X509Extension* namelessExt = Conf(namelessNid, "DER:0405");
    Require(namelessExt != nullptr && namelessExt->object != nullptr);
    Require(namelessExt->object->nid == namelessNid);
    Require(namelessExt->object->shortName == nullptr && namelessExt->object->longName == nullptr);
    Require(namelessExt->object->length == 9 && namelessExt->object->data != nullptr);
    Require(namelessExt->object->flags == (0x01 | 0x04 | 0x08));
    constexpr std::array<unsigned char, 9> expectedNamelessOid{
        0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x16};
    Require(std::memcmp(namelessExt->object->data, expectedNamelessOid.data(), expectedNamelessOid.size()) == 0);
    X509_EXTENSION_free_nid_postfix(namelessExt);
    Require(allocations.empty());
    OBJ_cleanup_nid_disambig1_nid_postfix();

    const auto* staticObj = reinterpret_cast<const LibreSslAsn1Object*>(OBJ_txt2obj_nid_postfix("keyUsage", 0));
    LibreSsl3X509Extension* staticExt = Conf(83, "DER:0102");
    Require(staticExt != nullptr && staticExt->object == staticObj && staticExt->object->flags == 0);
    X509_EXTENSION_free_nid_postfix(staticExt);
    Require(allocations.empty());

    const int failNid = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.23", "aps5-fail", "AnyPS5 Fail");
    Require(failNid == namelessNid + 1);
    for (int step = 0; step < 7; ++step) {
        allocationsUntilFailure = step;
        Require(Conf(failNid, "DER:0102") == nullptr);
        Require(allocations.empty());
    }
    allocationsUntilFailure = -1;
    CheckValue(Conf(failNid, "DER:0102"), failNid, 0, {0x01, 0x02});
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestDer();
    TestUnmappedValue();
    TestAsn1();
    TestMalformed();
    TestErrorQueue();
    TestSequenceContext();
    TestWraps();
    TestUnknownNid();
    TestPlain();
    TestPlainLineBreaks();
    TestPlainFailures();
    TestBasicConstraints();
    TestAlternativeNames();
    TestLocations();
    TestMethodTable();
    TestAllocationFailures();
    TestAddedObjectNames();
    TestDynamicExtensionOwnership();
    Require(allocations.empty());
    std::puts("libSceLibreSsl3 X509V3_EXT_conf_nid tests passed");
}
