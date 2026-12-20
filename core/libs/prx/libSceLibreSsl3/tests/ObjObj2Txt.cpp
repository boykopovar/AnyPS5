#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>
namespace {
void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 OBJ_obj2txt check failed at line %u\n", location.line());
    std::abort();
}

const auto* const Unmapped = reinterpret_cast<const unsigned char*>(static_cast<std::uintptr_t>(0x10));

template<typename TAction> void RequireRejected(TAction action, const char* reason, std::source_location location = std::source_location::current()) {
    errno = 71;
    try {
        action();
    } catch (const std::invalid_argument& error) {
        Require(std::string(error.what()) == std::string("OBJ_obj2txt: ") + reason, location);
        Require(errno == 71, location);
        return;
    }
    Require(false, location);
}

void TestGuestPointers() {
    const std::array<unsigned char, 3> keyUsage{0x55, 0x1d, 0x0f};
    std::array<char, 32> buffer{};
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), reinterpret_cast<const Asn1Object_nid_no_patch*>(Unmapped), 1); }, "unreadable object");

    Asn1Object_nid_no_patch object{};
    object.length = 3;
    object.data = Unmapped;
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1); }, "unreadable encoded data");
    object.length = INT_MAX;
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1); }, "unreadable encoded data");

    GuardedBuffer tail;
    unsigned char* const edge = tail.At(2);
    edge[0] = 0x55;
    edge[1] = 0x1d;
    object.length = 3;
    object.data = edge;
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1); }, "unreadable encoded data");

    const std::array<unsigned char, 3> unknownOid{0x2a, 0x03, 0x07};
    object.data = unknownOid.data();
    object.longName = reinterpret_cast<const char*>(Unmapped);
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0); }, "unreadable name");
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 7);
    Require(std::strcmp(buffer.data(), "1.2.3.7") == 0);

    GuardedBuffer nameTail;
    char* const name = nameTail.At<char>(4);
    std::memcpy(name, "own", 4);
    object.longName = name;
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 3);
    Require(std::strcmp(buffer.data(), "own") == 0);

    GuardedBuffer output;
    char* const exact = output.At<char>(8);
    object.longName = nullptr;
    Require(OBJ_obj2txt_nid_postfix(exact, 8, &object, 1) == 7);
    Require(std::strcmp(exact, "1.2.3.7") == 0);
    object.data = keyUsage.data();
    output.ReadOnly();
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(exact, 8, &object, 1); }, "unwritable buffer");
    RequireRejected([&] { OBJ_obj2txt_nid_postfix(exact, 8, nullptr, 1); }, "unwritable buffer");
    Require(std::strcmp(exact, "1.2.3.7") == 0);
}
}

int main() {
    const std::array<unsigned char, 3> keyUsage{0x55, 0x1d, 0x0f};
    Asn1Object_nid_no_patch object{};
    object.longName = "X509v3 Key Usage";
    object.length = 3;
    object.data = keyUsage.data();
    std::array<char, 32> buffer{};
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 9);
    Require(std::strcmp(buffer.data(), "2.5.29.15") == 0);
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 16);
    Require(std::strcmp(buffer.data(), "X509v3 Key Usage") == 0);
    std::memset(buffer.data(), 'x', buffer.size());
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), 5, &object, 1) == 9);
    Require(std::strcmp(buffer.data(), "2.5.") == 0);
    Require(OBJ_obj2txt_nid_postfix(nullptr, 0, &object, 1) == 9);

    const std::array<unsigned char, 1> zero{0x00};
    object.longName = nullptr;
    object.length = 1;
    object.data = zero.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 3);
    Require(std::strcmp(buffer.data(), "0.0") == 0);
    object.length = 0;
    object.data = nullptr;
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 0);

    const std::array<unsigned char, 2> truncatedArc{0x55, 0x81};
    object.length = 2;
    object.data = truncatedArc.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 0);

    object.shortName = "named";
    object.longName = "named";
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 0);
    const std::array<unsigned char, 3> nonMinimalArc{0x2a, 0x80, 0x01};
    object.length = 3;
    object.data = nonMinimalArc.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 0);
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 0);
    const std::array<unsigned char, 2> nonMinimalFirstArc{0x80, 0x01};
    object.length = 2;
    object.data = nonMinimalFirstArc.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 0);

    object.shortName = "rsaEncryption";
    object.longName = nullptr;
    object.length = 9;
    const std::array<unsigned char, 9> rsaOid{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
    object.data = rsaOid.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 13);
    Require(std::strcmp(buffer.data(), "rsaEncryption") == 0);

    const std::array<unsigned char, 3> commonNameOid{0x55, 0x04, 0x03};
    object.shortName = "own short";
    object.longName = "own long";
    object.length = 3;
    object.data = commonNameOid.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 10);
    Require(std::strcmp(buffer.data(), "commonName") == 0);
    object.length = 9;
    object.data = rsaOid.data();

    object.shortName = nullptr;
    object.longName = nullptr;
    object.length = 9;
    object.data = rsaOid.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 13);
    Require(std::strcmp(buffer.data(), "rsaEncryption") == 0);

    const std::array<unsigned char, 2> leadingTwo{0x81, 0x34};
    object.length = 2;
    object.data = leadingTwo.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 5);
    Require(std::strcmp(buffer.data(), "2.100") == 0);

    const std::array<unsigned char, 11> wideArc{0x2a, 0x82, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00};
    object.length = 11;
    object.data = wideArc.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 24);
    Require(std::strcmp(buffer.data(), "1.2.18446744073709551616") == 0);

    object.length = 3;
    object.data = keyUsage.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), 1, &object, 1) == 9);
    Require(buffer[0] == '\0');

    std::memset(buffer.data(), 'x', buffer.size());
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), nullptr, 1) == 0);
    Require(buffer[0] == '\0');
    object.longName = "rsaEncryption";
    object.length = 9;
    object.data = nullptr;
    std::memset(buffer.data(), 'x', buffer.size());
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 0);
    Require(buffer[0] == '\0');
    object.length = -1;
    object.data = zero.data();
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 1) == 0);
    object.shortName = "negative";
    object.longName = "negative";
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), buffer.size(), &object, 0) == 0);
    Require(buffer[0] == '\0');
    TestGuestPointers();
    std::puts("libSceLibreSsl3 OBJ_obj2txt tests passed");
}
