#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using Print = int (APS5_VABI*)(LibreSsl::Bio*, void*, std::uint64_t, int);
static_assert(std::is_same_v<decltype(&X509V3_EXT_print_nid_postfix), Print>);

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL X509V3_EXT_print check failed at line %u\n", location.line());
    std::abort();
}

std::unordered_map<void*, std::size_t> live;
int allocations = 0;
int failAt = -1;

bool Refuse() {
    return allocations++ == failAt;
}

void* APS5_VABI Allocate(std::size_t bytes) {
    if (Refuse()) return nullptr;
    void* pointer = std::malloc(bytes ? bytes : 1);
    live.emplace(pointer, bytes);
    return pointer;
}

void APS5_VABI Free(void* pointer) {
    if (!pointer) return;
    Require(live.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc(std::size_t count, std::size_t bytes) {
    if (Refuse()) return nullptr;
    void* pointer = std::calloc(count ? count : 1, bytes ? bytes : 1);
    live.emplace(pointer, count * bytes);
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t bytes) {
    if (Refuse()) return nullptr;
    if (pointer) Require(live.erase(pointer) == 1);
    void* grown = std::realloc(pointer, bytes ? bytes : 1);
    live.emplace(grown, bytes);
    return grown;
}

void* APS5_VABI NoAlign(std::size_t, std::size_t) { throw std::runtime_error("unexpected align"); }
void* APS5_VABI NoRealign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected realign"); }
int APS5_VABI NoPosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void InitializeHeap() {
    void* const api[10] {reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free),
        reinterpret_cast<void*>(Calloc), reinterpret_cast<void*>(Reallocate),
        reinterpret_cast<void*>(NoAlign), reinterpret_cast<void*>(NoRealign),
        reinterpret_cast<void*>(NoPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api);
}

struct Extension {
    LibreSslAsn1Object* object;
    int critical;
    Asn1String* value;
};

static_assert(sizeof(Extension) == 24);

constexpr unsigned char Response[] {
    0x30, 0x82, 0x02, 0x7a, 0x0a, 0x01, 0x00, 0xa0, 0x82, 0x02, 0x73, 0x30, 0x82, 0x02, 0x6f, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01, 0x04, 0x82, 0x02, 0x60, 0x30, 0x82,
    0x02, 0x5c, 0x30, 0x82, 0x02, 0x09, 0xa2, 0x16, 0x04, 0x14, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
    0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x18, 0x0f,
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x32, 0x30, 0x30, 0x30, 0x5a, 0x30,
    0x82, 0x01, 0x3c, 0x30, 0x82, 0x01, 0x38, 0x30, 0x3b, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03,
    0x02, 0x1a, 0x05, 0x00, 0x04, 0x14, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42, 0x43, 0x04, 0x14, 0x50, 0x51, 0x52, 0x53,
    0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f, 0x60, 0x61, 0x62, 0x63,
    0x02, 0x02, 0x12, 0x34, 0x80, 0x00, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34,
    0x30, 0x39, 0x30, 0x30, 0x30, 0x30, 0x5a, 0xa1, 0x81, 0xe5, 0x30, 0x81, 0xe2, 0x30, 0x1e, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x06, 0x04, 0x11, 0x18, 0x0f, 0x32, 0x30,
    0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a, 0x30, 0x45, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x03, 0x04, 0x38, 0x30, 0x36, 0xa0, 0x1b,
    0x16, 0x19, 0x68, 0x74, 0x74, 0x70, 0x3a, 0x2f, 0x2f, 0x63, 0x72, 0x6c, 0x2e, 0x65, 0x78, 0x61,
    0x6d, 0x70, 0x6c, 0x65, 0x2f, 0x63, 0x61, 0x2e, 0x63, 0x72, 0x6c, 0xa1, 0x04, 0x02, 0x02, 0xfe,
    0xdc, 0xa2, 0x11, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x33, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x5a, 0x30, 0x1b, 0x06, 0x03, 0x55, 0x1d, 0x18, 0x04, 0x14, 0x18, 0x12, 0x32,
    0x30, 0x32, 0x36, 0x31, 0x31, 0x30, 0x31, 0x31, 0x32, 0x30, 0x30, 0x30, 0x30, 0x2e, 0x32, 0x35,
    0x5a, 0x30, 0x0f, 0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x05, 0x04, 0x02,
    0x05, 0x00, 0x30, 0x10, 0x06, 0x03, 0x55, 0x1d, 0x17, 0x04, 0x09, 0x06, 0x07, 0x2a, 0x86, 0x48,
    0xce, 0x38, 0x02, 0x02, 0x30, 0x12, 0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01,
    0x06, 0x04, 0x05, 0x18, 0x03, 0x61, 0x62, 0x63, 0x30, 0x13, 0x06, 0x09, 0x2b, 0x06, 0x01, 0x05,
    0x05, 0x07, 0x30, 0x01, 0x03, 0x04, 0x06, 0x30, 0x04, 0xa1, 0x02, 0x02, 0x00, 0x30, 0x10, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x05, 0x04, 0x03, 0x05, 0x01, 0x00, 0xa1,
    0x81, 0x9d, 0x30, 0x81, 0x9a, 0x30, 0x17, 0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30,
    0x01, 0x02, 0x04, 0x0a, 0x04, 0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x30, 0x35,
    0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x02, 0x04, 0x28, 0xa0, 0xa1, 0xa2,
    0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf, 0xb0, 0xb1, 0xb2,
    0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe, 0xbf, 0xc0, 0xc1, 0xc2,
    0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0x30, 0x27, 0x06, 0x04, 0x2a, 0x03, 0x04, 0x05, 0x01, 0x01, 0xff,
    0x04, 0x1c, 0x75, 0x6e, 0x6b, 0x6e, 0x6f, 0x77, 0x6e, 0x20, 0x65, 0x78, 0x74, 0x65, 0x6e, 0x73,
    0x69, 0x6f, 0x6e, 0x20, 0x76, 0x61, 0x6c, 0x75, 0x65, 0x20, 0x20, 0x00, 0x20, 0x00, 0x30, 0x10,
    0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x06, 0x04, 0x03, 0x02, 0x01, 0x05,
    0x30, 0x0d, 0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x02, 0x04, 0x00, 0x30,
    0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x41, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11,
    0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21,
    0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31,
    0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
};

constexpr std::uint64_t Asn1(int reason) {
    return (std::uint64_t{13} << 24) | (std::uint64_t{0xfff} << 12) | static_cast<std::uint64_t>(reason);
}

constexpr std::uint64_t Ocsp(int reason) {
    return (std::uint64_t{39} << 24) | (std::uint64_t{0xfff} << 12) | static_cast<std::uint64_t>(reason);
}

std::vector<std::uint64_t> Errors() {
    std::vector<std::uint64_t> errors;
    while (const auto error = ERR_get_error_nid_postfix()) errors.push_back(error);
    return errors;
}

enum Stack { Responses, Singles };

struct Case {
    Stack stack;
    int index;
    bool bio;
    std::uint64_t flag;
    int indent;
    int result;
    const char* output;
    std::vector<std::uint64_t> errors;
};

const Case Cases[] {
    {Responses, 0, true, 0, 0, 0, "", {}},
    {Responses, 0, true, 0, 2, 1, "  04080102030405060708", {}},
    {Responses, 0, true, 1, -3, 1, "   04080102030405060708", {}},
    {Responses, 0, true, 3, 2, 1, "  04080102030405060708", {}},
    {Responses, 0, true, 4, 0, 0, "", {}},
    {Responses, 0, false, 0, 4, 0, "", {}},
    {Responses, 0, false, 1, 4, 0, "", {}},
    {Responses, 1, true, 0, 0, 0, "", {}},
    {Responses, 1, true, 0, 2, 1, "  A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3B4B5B6B7B8B9BABBBCBDBEBFC0C1C2\\\nC3C4C5C6C7", {}},
    {Responses, 1, true, 1, -3, 1, "   A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3B4B5B6B7B8B9BABBBCBDBEBFC0C1C2\\\nC3C4C5C6C7", {}},
    {Responses, 1, true, 3, 2, 1, "  A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3B4B5B6B7B8B9BABBBCBDBEBFC0C1C2\\\nC3C4C5C6C7", {}},
    {Responses, 1, true, 4, 0, 0, "", {}},
    {Responses, 1, false, 0, 4, 0, "", {}},
    {Responses, 1, false, 1, 4, 0, "", {}},
    {Responses, 2, true, 0, 0, 0, "", {}},
    {Responses, 2, true, 0, 2, 0, "", {}},
    {Responses, 2, true, 1, 2, 1, "  <Not Supported>", {}},
    {Responses, 2, true, 1, -3, 1, "   <Not Supported>", {}},
    {Responses, 2, true, 3, 2, 166, "  0000 - 75 6e 6b 6e 6f 77 6e 20-65 78 74 65 6e 73 69 6f   unknown extensio\n  0010 - 6e 20 76 61 6c 75 65                              n value\n  001c - <SPACES/NULS>\n", {}},
    {Responses, 2, true, 3, 40, 368, "                                        0000 - 75 6e 6b 6e 6f 77 6e   unknown\n                                        0007 - 20 65 78 74 65 6e 73    extens\n                                        000e - 69 6f 6e 20 76 61 6c   ion val\n                                        0015 - 75 65                  ue\n                                        001c - <SPACES/NULS>\n", {}},
    {Responses, 2, true, 3, 71, 92, "                                                                       001c - <SPACES/NULS>\n", {}},
    {Responses, 2, true, 3, 200, 149, "                                                                                                                                001c - <SPACES/NULS>\n", {}},
    {Responses, 2, true, 4, 0, 1, "", {}},
    {Responses, 2, false, 0, 4, 0, "", {}},
    {Responses, 2, false, 1, 4, 1, "", {}},
    {Responses, 3, true, 0, 0, 0, "", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 0, 2, 0, "", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 1, 2, 1, "  <Parse Error>", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 1, -3, 1, "   <Parse Error>", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 3, 2, 63, "  0000 - 02 01 05                                          ...\n", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 3, 40, 74, "                                        0000 - 02 01 05               ...\n", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 3, 71, 0, "", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 3, 200, 138, "                                                                                                                                0000 -   \n", {Asn1(168), Asn1(58)}},
    {Responses, 3, true, 4, 0, 1, "", {Asn1(168), Asn1(58)}},
    {Responses, 3, false, 0, 4, 0, "", {Asn1(168), Asn1(58)}},
    {Responses, 3, false, 1, 4, 1, "", {Asn1(168), Asn1(58)}},
    {Responses, 4, true, 0, 0, 0, "", {}},
    {Responses, 4, true, 0, 2, 1, "  0", {}},
    {Responses, 4, true, 1, -3, 1, "   0", {}},
    {Responses, 4, true, 3, 2, 1, "  0", {}},
    {Responses, 4, true, 4, 0, 0, "", {}},
    {Responses, 4, false, 0, 4, 0, "", {}},
    {Responses, 4, false, 1, 4, 0, "", {}},
    {Singles, 0, true, 0, 0, 0, "", {}},
    {Singles, 0, true, 0, 2, 1, "  Nov 14 09:30:00 2026 GMT", {}},
    {Singles, 0, true, 1, -3, 1, "   Nov 14 09:30:00 2026 GMT", {}},
    {Singles, 0, true, 3, 2, 1, "  Nov 14 09:30:00 2026 GMT", {}},
    {Singles, 0, true, 4, 0, 0, "", {}},
    {Singles, 0, false, 0, 4, 1, "", {}},
    {Singles, 0, false, 1, 4, 1, "", {}},
    {Singles, 1, true, 0, 0, 1, "crlUrl: http://crl.example/ca.crl\ncrlNum: -0124\ncrlTime: Nov 13 00:00:00 2026 GMT\n", {}},
    {Singles, 1, true, 0, 2, 1, "  crlUrl: http://crl.example/ca.crl\n  crlNum: -0124\n  crlTime: Nov 13 00:00:00 2026 GMT\n", {}},
    {Singles, 1, true, 1, -3, 1, "   crlUrl: http://crl.example/ca.crl\n   crlNum: -0124\n   crlTime: Nov 13 00:00:00 2026 GMT\n", {}},
    {Singles, 1, true, 3, 2, 1, "  crlUrl: http://crl.example/ca.crl\n  crlNum: -0124\n  crlTime: Nov 13 00:00:00 2026 GMT\n", {}},
    {Singles, 1, true, 4, 0, 1, "crlUrl: http://crl.example/ca.crl\ncrlNum: -0124\ncrlTime: Nov 13 00:00:00 2026 GMT\n", {}},
    {Singles, 1, false, 0, 4, 0, "", {}},
    {Singles, 1, false, 1, 4, 0, "", {}},
    {Singles, 2, true, 0, 0, 0, "", {}},
    {Singles, 2, true, 0, 2, 1, "  Nov  1 12:00:00.25 2026 GMT", {}},
    {Singles, 2, true, 1, -3, 1, "   Nov  1 12:00:00.25 2026 GMT", {}},
    {Singles, 2, true, 3, 2, 1, "  Nov  1 12:00:00.25 2026 GMT", {}},
    {Singles, 2, true, 4, 0, 0, "", {}},
    {Singles, 2, false, 0, 4, 1, "", {}},
    {Singles, 2, false, 1, 4, 1, "", {}},
    {Singles, 3, true, 0, 0, 1, "", {}},
    {Singles, 3, true, 0, 2, 1, "", {}},
    {Singles, 3, true, 1, -3, 1, "", {}},
    {Singles, 3, true, 3, 2, 1, "", {}},
    {Singles, 3, true, 4, 0, 1, "", {}},
    {Singles, 3, false, 0, 4, 1, "", {}},
    {Singles, 3, false, 1, 4, 1, "", {}},
    {Singles, 4, true, 0, 0, 0, "", {}},
    {Singles, 4, true, 0, 2, 1, "  Hold Instruction Call Issuer", {}},
    {Singles, 4, true, 1, -3, 1, "   Hold Instruction Call Issuer", {}},
    {Singles, 4, true, 3, 2, 1, "  Hold Instruction Call Issuer", {}},
    {Singles, 4, true, 4, 0, 0, "", {}},
    {Singles, 4, false, 0, 4, 0, "", {}},
    {Singles, 4, false, 1, 4, 0, "", {}},
    {Singles, 5, true, 0, 0, 0, "", {}},
    {Singles, 5, true, 0, 2, 0, "  Bad time value", {}},
    {Singles, 5, true, 1, -3, 0, "   Bad time value", {}},
    {Singles, 5, true, 3, 2, 0, "  Bad time value", {}},
    {Singles, 5, true, 4, 0, 0, "", {}},
    {Singles, 5, false, 0, 4, 0, "", {}},
    {Singles, 5, false, 1, 4, 0, "", {}},
    {Singles, 6, true, 0, 0, 1, "crlNum: 00\n", {}},
    {Singles, 6, true, 0, 2, 1, "  crlNum: 00\n", {}},
    {Singles, 6, true, 1, -3, 1, "   crlNum: 00\n", {}},
    {Singles, 6, true, 3, 2, 1, "  crlNum: 00\n", {}},
    {Singles, 6, true, 4, 0, 1, "crlNum: 00\n", {}},
    {Singles, 6, false, 0, 4, 0, "", {}},
    {Singles, 6, false, 1, 4, 0, "", {}},
    {Singles, 7, true, 0, 0, 0, "", {Asn1(144)}},
    {Singles, 7, true, 0, 2, 0, "", {Asn1(144)}},
    {Singles, 7, true, 1, 2, 1, "  <Parse Error>", {Asn1(144)}},
    {Singles, 7, true, 1, -3, 1, "   <Parse Error>", {Asn1(144)}},
    {Singles, 7, true, 3, 2, 85, "  0000 - 05 01                                             ..\n  0003 - <SPACES/NULS>\n", {Asn1(144)}},
    {Singles, 7, true, 3, 40, 134, "                                        0000 - 05 01                  ..\n                                        0003 - <SPACES/NULS>\n", {Asn1(144)}},
    {Singles, 7, true, 3, 71, 92, "                                                                       0003 - <SPACES/NULS>\n", {Asn1(144)}},
    {Singles, 7, true, 3, 200, 287, "                                                                                                                                0000 -   \n                                                                                                                                0003 - <SPACES/NULS>\n", {Asn1(144)}},
    {Singles, 7, true, 4, 0, 1, "", {Asn1(144)}},
    {Singles, 7, false, 0, 4, 0, "", {Asn1(144)}},
    {Singles, 7, false, 1, 4, 1, "", {Asn1(144)}},
};

struct Printed {
    int result;
    std::string output;
};

Printed PrintTo(void* extension, bool bio, std::uint64_t flag, int indent) {
    LibreSsl::Bio* out = bio ? BIO_new_nid_postfix(BIO_s_mem_nid_postfix()) : nullptr;
    Require(!bio || out);
    const int result = X509V3_EXT_print_nid_postfix(out, extension, flag, indent);
    std::string output;
    if (out) {
        char* data = nullptr;
        const auto size = BIO_ctrl_nid_postfix(out, 3, 0, &data);
        output.assign(data ? data : "", static_cast<std::size_t>(size));
        Require(BIO_free_nid_postfix(out) == 1);
    }
    return {result, output};
}

void CheckCases(const LibreSslStack* responses, const LibreSslStack* singles) {
    for (const Case& test : Cases) {
        const LibreSslStack* stack = test.stack == Responses ? responses : singles;
        Require(test.index < stack->num);
        ERR_clear_error_nid_postfix();
        const Printed printed = PrintTo(stack->data[test.index], test.bio, test.flag << 16, test.indent);
        Require(printed.result == test.result);
        Require(printed.output == test.output);
        Require(Errors() == test.errors);
    }
}

void CheckAllocationFailures(const LibreSslStack* stack) {
    for (int index = 0; index < stack->num; ++index) {
        for (int failure = 0; failure < 8; ++failure) {
            const std::size_t before = live.size();
            ERR_clear_error_nid_postfix();
            allocations = 0;
            failAt = failure;
            X509V3_EXT_print_nid_postfix(nullptr, stack->data[index], std::uint64_t {1} << 16, 4);
            failAt = -1;
            Require(live.size() == before);
            Errors();
        }
    }
}

void CheckNonceAllocation(void* nonce) {
    for (int failure = 0; failure < 2; ++failure) {
        ERR_clear_error_nid_postfix();
        allocations = 0;
        failAt = failure;
        const Printed printed = PrintTo(nonce, false, std::uint64_t {1} << 16, 4);
        failAt = -1;
        Require(printed.result == 1);
        Require(Errors() == std::vector<std::uint64_t> {Asn1(65), Ocsp(65)});
    }
    allocations = 0;
    failAt = 2;
    const Printed printed = PrintTo(nonce, false, std::uint64_t {1} << 16, 4);
    failAt = -1;
    Require(printed.result == 0);
    Require(Errors().empty());
}

void CheckWithoutObject() {
    Extension extension {nullptr, 0, nullptr};
    Printed printed = PrintTo(&extension, true, std::uint64_t {1} << 16, 1);
    Require(printed.result == 1 && printed.output == " <Not Supported>");
    printed = PrintTo(&extension, true, 0, 1);
    Require(printed.result == 0 && printed.output.empty());
    printed = PrintTo(&extension, true, std::uint64_t {5} << 16, 1);
    Require(printed.result == 1 && printed.output.empty());
    bool threw = false;
    try {
        X509V3_EXT_print_nid_postfix(nullptr, nullptr, 0, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}


struct Standard {
    const char* oid;
    const char* value;
    std::uint64_t flag;
    int indent;
    int result;
    const char* output;
    std::vector<std::uint64_t> errors;
};

const Standard Standards[] {
    {"551d13", "3000", 1, 4, 1,
        "    CA:FALSE", {}},
    {"551d13", "30030101ff", 1, 4, 1,
        "    CA:TRUE", {}},
    {"551d13", "30060101ff020100", 1, 4, 1,
        "    CA:TRUE, pathlen:0", {}},
    {"551d13", "3003020105", 1, 4, 1,
        "    CA:FALSE, pathlen:5", {}},
    {"551d13", "3003010100", 1, 4, 1,
        "    CA:FALSE", {}},
    {"551d13", "30060101ff0201ff", 1, 4, 1,
        "    CA:TRUE, pathlen:-1", {}},
    {"551d13", "300e0101ff0209400000000000000000", 1, 4, 1,
        "    CA:TRUE, pathlen:1180591620717411303424", {}},
    {"551d13", "30060201010101ff", 1, 4, 1,
        "    <Parse Error>", {Asn1(148)}},
    {"551d13", "300301", 1, 4, 1,
        "    <Parse Error>", {Asn1(155), Asn1(102), Asn1(58)}},
    {"551d0f", "030307ff80", 1, 4, 1,
        "    Digital Signature, Non Repudiation, Key Encipherment, Data Encipherment, Key Agreement, Certificate Sign, CRL Sign, Encipher Only, Decipher Only", {}},
    {"551d0f", "030100", 1, 4, 0,
        "", {}},
    {"551d0f", "03030000ff", 1, 4, 1,
        "    Decipher Only", {}},
    {"551d0f", "03020186", 1, 4, 1,
        "    Digital Signature, Certificate Sign, CRL Sign", {}},
    {"6086480186f8420101", "030200a5", 1, 4, 1,
        "    SSL Client, S/MIME, SSL CA, Object Signing CA", {}},
    {"551d0e", "0414000102030405060708090a0b0c0d0e0f10111213", 1, 4, 1,
        "    00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F:10:11:12:13", {}},
    {"551d0e", "0400", 1, 4, 0,
        "", {}},
    {"551d0e", "160178", 1, 4, 1,
        "    <Parse Error>", {Asn1(168), Asn1(58)}},
    {"551d23", "300580030102ab", 1, 4, 1,
        "    keyid:01:02:AB\n", {}},
    {"551d23", "304b800101a142a42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d"
        "756c74698613687474703a2f2f6578616d706c652e6f72672f82028001", 1, 4, 1,
        "    keyid:01\n"
        "    DirName:/C=DE/O=Org/CN=Multi\n"
        "    URI:http://example.org/\n"
        "    serial:7F:FF\n", {}},
    {"551d23", "3000", 1, 4, 0,
        "", {}},
    {"551d23", "3002a100", 1, 4, 1,
        "    <EMPTY>\n", {}},
    {"551d23", "30058000820105", 1, 4, 1,
        "    keyid\n"
        "    serial:05\n", {}},
    {"551d11", "303aa01d060a2b060104018237140203a00f0c0d75406578616d706c652e6f7267a302300088032a0304871000000000"
        "000000000000000000000000", 1, 4, 1,
        "    othername:<unsupported>, X400Name:<unsupported>, Registered ID:1.2.3.4, IP Address:0:0:0:0:0:0:0:0", {}},
    {"551d23", "3003820100", 1, 4, 1,
        "    serial:00\n", {}},
    {"551d11", "3081a7a01d060a2b060104018237140203a00f0c0d75406578616d706c652e6f7267810d61406578616d706c652e6f72"
        "67820b6578616d706c652e6f7267a3023000a42b3029310b3009060355040613024445311a300a060355040a0c034f72"
        "67300c06035504030c054d756c7469a5008613687474703a2f2f6578616d706c652e6f72672f8704c000020187102001"
        "0db80000000000000000000000018705010203040588032a0304", 1, 4, 1,
        "    othername:<unsupported>, email:a@example.org, DNS:example.org, X400Name:<unsupported>, DirName:/C=DE/O=Org/CN=Multi, EdiPartyName:<unsupported>, URI:http://example.org/, IP Address:192.0.2.1, IP Address:2001:DB8:0:0:0:0:0:1, IP Address:<invalid>, Registered ID:1.2.3.4", {}},
    {"551d11", "300ba509a1070c057061727479", 1, 4, 1,
        "    <Parse Error>", {Asn1(139), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d11", "3000", 1, 4, 1,
        "    <EMPTY>\n", {}},
    {"551d11", "30820145a48201413082013d318201393082013506035504030c82012c78787878787878787878787878787878787878"
        "787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
        "787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
        "787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
        "787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
        "787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
        "7878787878787878787878787878787878787878787878787878787878787878787878787878787878", 1, 4, 1,
        "    DirName:", {}},
    {"551d11", "3037a431302f310f300d06035504030c06610a627fc3a9310d300b060355040a1e0400410042310d300b060355040a14"
        "04543631e9a4023000", 1, 4, 1,
        "    DirName:/CN=a\\x0Ab\\x7F\\xC3\\xA9/O=\\x00A\\x00B/O=T61\\xE9, DirName:", {}},
    {"551d11", "3011a40f300d310b300906035504030c02c328", 1, 4, 1,
        "    <Parse Error>", {Asn1(134), Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d11", "30028700", 1, 4, 1,
        "    IP Address:<invalid>", {}},
    {"551d12", "3024810d61406578616d706c652e6f72678613687474703a2f2f6578616d706c652e6f72672f", 1, 4, 1,
        "    email:a@example.org, URI:http://example.org/", {}},
    {"551d1d", "303aa42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c746982"
        "0b6578616d706c652e6f7267", 1, 4, 1,
        "    DirName:/C=DE/O=Org/CN=Multi, DNS:example.org", {}},
    {"551d25", "302006082b0601050507030106082b0601050507030906042a0304050604551d2500", 1, 4, 1,
        "    TLS Web Server Authentication, OCSP Signing, 1.2.3.4.5, Any Extended Key Usage", {}},
    {"551d25", "3000", 1, 4, 0,
        "", {}},
    {"6086480186f8420401", "300a06082b06010505070304", 1, 4, 1,
        "    <Not Supported>", {}},
    {"551d20", "3081b330060604551d20003081a006022a03308199302306082b060105050702011617687474703a2f2f6370732e6578"
        "616d706c652e6f72672f303806082b06010505070202302c30201a0b56697369626c65204f7267301102010102094000"
        "000000000000000201fd0c084578706c69636974302006082b060105050702023014300a1e06004f0072006730001e06"
        "0042006d0070300c06082b060105050702023000300806032a0304020105300606022a043000", 1, 4, 1,
        "    Policy: X509v3 Any Policy\n"
        "    Policy: 1.2.3\n"
        "      CPS: http://cps.example.org/\n"
        "      User Notice:\n"
        "        Organization: Visible Org\n"
        "        Numbers: 1, 1180591620717411303424, -3\n"
        "        Explicit Text: Explicit\n"
        "      User Notice:\n"
        "        Organization: \n"
        "        Number: \n"
        "        Explicit Text: \n"
        "      User Notice:\n"
        "        Unknown Qualifier: 1.2.3.4\n"
        "    Policy: 1.2.4\n", {}},
    {"551d20", "3000", 1, 4, 1,
        "", {}},
    {"551d20", "3017301506022a03300f300d06082b060105050702010c0178", 1, 4, 1,
        "    <Parse Error>", {Asn1(168), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d20", "3022302006022a03301a301806082b06010505070202300c300a0c034f72673003020100", 1, 4, 1,
        "    Policy: 1.2.3\n"
        "      User Notice:\n"
        "        Organization: Org\n"
        "        Number: 0\n", {}},
    {"551d1f", "3081843059a024a0228613687474703a2f2f6578616d706c652e6f72672f820b6578616d706c652e6f726781020186a2"
        "2da42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c74693020"
        "a01aa118300a06035504030c0352656c300a060355040a13034f72678102078030003003810100", 1, 4, 1,
        "\n"
        "    Full Name:\n"
        "      URI:http://example.org/\n"
        "      DNS:example.org\n"
        "    Reasons:\n"
        "      Unused, Cessation Of Operation, Certificate Hold\n"
        "    CRL Issuer:\n"
        "      DirName: C = DE, O = Org + CN = Multi\n"
        "\n"
        "    Relative Name:\n"
        "      CN = Rel + O = Org\n"
        "    Reasons:\n"
        "      Unused\n"
        "\n"
        "\n"
        "    Reasons:\n"
        "      <EMPTY>\n", {}},
    {"551d1f", "3000", 1, 4, 1,
        "", {}},
    {"551d2e", "30223020a01aa118300a06035504030c0352656c300a060355040a13034f726781020780", 1, 4, 1,
        "\n"
        "    Relative Name:\n"
        "      CN = Rel + O = Org\n"
        "    Reasons:\n"
        "      Unused\n", {}},
    {"551d1c", "3029a017a0158613687474703a2f2f6578616d706c652e6f72672f8101ff8201ff830201028401ff8501ff", 1, 4, 1,
        "    Full Name:\n"
        "      URI:http://example.org/\n"
        "    Only User Certificates\n"
        "    Only CA Certificates\n"
        "    Indirect CRL\n"
        "    Only Some Reasons:\n"
        "      Certificate Hold\n"
        "    Only Attribute Certificates\n", {}},
    {"551d1c", "3010a00ea10c300a06035504030c0352656c", 1, 4, 1,
        "    Relative Name:\n"
        "      CN = Rel\n", {}},
    {"551d1c", "3000", 1, 4, 1,
        "    <EMPTY>\n", {}},
    {"551d1c", "3003810100", 1, 4, 1,
        "    <EMPTY>\n", {}},
    {"2b06010505070101", "3073301f06082b060105050730018613687474703a2f2f6578616d706c652e6f72672f303206032a0304a42b3029310b"
        "3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c7469301c06082b06010505"
        "073002871020010db8000000000000000000000001", 1, 4, 1,
        "    OCSP - URI:http://example.org/\n"
        "    1.2.3.4 - DirName:/C=DE/O=Org/CN=Multi\n"
        "    CA Issuers - IP Address:2001:DB8:0:0:0:0:0:1\n", {}},
    {"2b06010505070101", "3000", 1, 4, 1,
        "    <EMPTY>\n", {}},
    {"2b0601050507010b", "3021301f06082b060105050730058613687474703a2f2f6578616d706c652e6f72672f", 1, 4, 1,
        "    CA Repository - URI:http://example.org/\n", {}},
    {"6086480186f842010d", "160c636f6d6d656e740974657874", 1, 4, 1,
        "    comment\ttext", {}},
    {"6086480186f842010d", "1600", 1, 4, 0,
        "", {}},
    {"6086480186f842010d", "0c0178", 1, 4, 1,
        "    <Parse Error>", {Asn1(168), Asn1(58)}},
    {"6086480186f8420102", "160c687474703a2f2f626173652f", 1, 4, 1,
        "    http://base/", {}},
    {"6086480186f842010c", "1603737276", 1, 4, 1,
        "    srv", {}},
    {"551d14", "021100ffeeddccbbaa99887766554433221100", 1, 4, 1,
        "    340193404210632335760508365704335069440", {}},
    {"551d14", "0202fed4", 1, 4, 1,
        "    -300", {}},
    {"551d14", "020100", 1, 4, 1,
        "    0", {}},
    {"551d14", "0200", 1, 4, 1,
        "    0", {}},
    {"551d1b", "02050080000000", 1, 4, 1,
        "    2147483648", {}},
    {"551d36", "020100", 1, 4, 1,
        "    0", {}},
    {"551d15", "0a0100", 1, 4, 1,
        "    Unspecified", {}},
    {"551d15", "0a0108", 1, 4, 1,
        "    Remove From CRL", {}},
    {"551d15", "0a0107", 1, 4, 1,
        "    7", {}},
    {"551d15", "0a010a", 1, 4, 1,
        "    AA Compromise", {}},
    {"551d15", "0a010b", 1, 4, 1,
        "    11", {}},
    {"551d15", "0a01ff", 1, 4, 1,
        "    -1", {}},
    {"551d15", "0a0b0100000000000000000000", 1, 4, 1,
        "    1208925819614629174706176", {}},
    {"551d15", "020101", 1, 4, 1,
        "    <Parse Error>", {Asn1(168), Asn1(58)}},
    {"551d10", "3022800f32303236303130313030303030305a810f32303336313233313233353935395a", 1, 4, 1,
        "    Not Before: Jan  1 00:00:00 2026 GMT, Not After: Dec 31 23:59:59 2036 GMT", {}},
    {"551d10", "3011810f32303336313233313233353935395a", 1, 4, 1,
        "    Not After: Dec 31 23:59:59 2036 GMT", {}},
    {"551d10", "3011800f32303236303130313030303030305a", 1, 4, 1,
        "    Not Before: Jan  1 00:00:00 2026 GMT", {}},
    {"551d10", "3000", 1, 4, 1,
        "    ", {}},
    {"551d10", "3006800432303236", 1, 4, 1,
        "    Not Before: Bad time value", {}},
    {"2b65010401", "3023020100301e300a02010104057573657241301002090100000000000000000403750042", 1, 4, 1,
        "    Version: 1 (0x0)\n"
        "    Zone: 1, User: userA\n"
        "    Zone: 18446744073709551616, User: u.B", {}},
    {"2b65010401", "30050201053000", 1, 4, 1,
        "    Version: 6 (0x5)", {}},
    {"551d24", "3006800102810105", 1, 4, 1,
        "    Require Explicit Policy:2, Inhibit Policy Mapping:5", {}},
    {"551d24", "3003810100", 1, 4, 1,
        "    Inhibit Policy Mapping:0", {}},
    {"551d24", "3000", 1, 4, 0,
        "", {}},
    {"551d21", "301b300a06022a030604551d2000300d06082b0601050507030106012a", 1, 4, 1,
        "    1.2.3:X509v3 Any Policy, TLS Web Server Authentication:ISO Member Body", {}},
    {"551d21", "3000", 1, 4, 0,
        "", {}},
    {"551d1e", "30819aa0563013820b6578616d706c652e6f7267800100810105300a87080a000000ff0000003022872020010db80000"
        "00000000000000000000ffffffff00000000000000000000000030078705010203040530068704c0000201a140302da4"
        "2b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c7469300f810d"
        "61406578616d706c652e6f7267", 1, 4, 1,
        "    Permitted:\n"
        "      DNS:example.org\n"
        "      IP:10.0.0.0/255.0.0.0\n"
        "      IP:2001:DB8:0:0:0:0:0:0/FFFF:FFFF:0:0:0:0:0:0\n"
        "      IP:IP Address:<invalid>\n"
        "      IP:IP Address:<invalid>\n"
        "    Excluded:\n"
        "      DirName: C = DE, O = Org + CN = Multi\n"
        "      email:a@example.org\n", {}},
    {"551d1e", "3019a11730158613687474703a2f2f6578616d706c652e6f72672f", 1, 4, 1,
        "    Excluded:\n"
        "      URI:http://example.org/\n", {}},
    {"551d1e", "3000", 1, 4, 1,
        "", {}},
    {"2b0601050507010e", "3015020103301006082b06010505071501040474657874", 1, 4, 1,
        "    Path Length Constraint: 03\n"
        "    Policy Language: Inherit all\n"
        "    Policy Text: text\n", {}},
    {"2b0601050507010e", "3006300406022a03", 1, 4, 1,
        "    Path Length Constraint: infinite\n"
        "    Policy Language: 1.2.3\n", {}},
    {"2b0601050507010e", "300e300c06082b060105050715020400", 1, 4, 1,
        "    Path Length Constraint: infinite\n"
        "    Policy Language: Independent\n"
        "    Policy Text: \n", {}},
    {"2b0601050507010e", "3019020bff00000000000000000000300a06082b06010505071500", 1, 4, 1,
        "    Path Length Constraint: -0100000000000000000000\n"
        "    Policy Language: Any language\n", {}},
    {"2b0601050507300104", "300f06092b060105050730010106022a03", 1, 4, 1,
        "    Basic OCSP Response, 1.2.3", {}},
    {"2b0601050507300104", "3000", 1, 4, 0,
        "", {}},
    {"2b0601050507300107", "3046300e310c300a06035504030c034c6f633034301f06082b060105050730018613687474703a2f2f6578616d706c65"
        "2e6f72672f301106022a03820b6578616d706c652e6f7267", 1, 4, 1,
        "    Issuer: CN = Loc\n"
        "        OCSP - URI:http://example.org/\n"
        "        1.2.3 - DNS:example.org", {}},
    {"2b0601050507300107", "300f300d310b3009060355040613024445", 1, 4, 1,
        "    Issuer: C = DE", {}},
    {"2b0601050507300107", "30023000", 1, 4, 0,
        "    Issuer: ", {}},
    {"2b0601050507300107", "3011300d310b30090603550406130244453000", 1, 4, 1,
        "    Issuer: C = DE", {}},
    {"2b0601050507300107", "3046302731173009060355040613024445300a060355040a0c03412b42310c300a06035504030c03782c79301b301906"
        "082b06010505073002810d61406578616d706c652e6f7267", 1, 4, 1,
        "    Issuer: C = DE + O = \"A+B\", CN = \"x,y\"\n"
        "        CA Issuers - email:a@example.org", {}},
    {"551d13", "30060201010101ff", 0, 4, 0,
        "", {Asn1(148)}},
    {"551d0e", "160178", 0, 4, 0,
        "", {Asn1(168), Asn1(58)}},
    {"551d11", "300ba509a1070c057061727479", 0, 4, 0,
        "", {Asn1(139), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d13", "30030101ff", 0, 4, 1,
        "    CA:TRUE", {}},
    {"551d0e", "0400", 0, 4, 0,
        "", {}},
    {"551d13", "300301", 2, 4, 0,
        "Error in encoding\n", {Asn1(155), Asn1(102), Asn1(58), Asn1(155)}},
    {"551d13", "300301", 3, 4, 65,
        "    0000 - 30 03 01                                          0..\n", {Asn1(155), Asn1(102), Asn1(58)}},
    {"551d11", "3011a40f300d310b300906035504030c02c328", 2, 4, 1,
        "    0:d=0  hl=2 l=  17 cons: SEQUENCE          \n"
        "    2:d=1  hl=2 l=  15 cons:  cont [ 4 ]        \n"
        "    4:d=2  hl=2 l=  13 cons:   SEQUENCE          \n"
        "    6:d=3  hl=2 l=  11 cons:    SET               \n"
        "    8:d=4  hl=2 l=   9 cons:     SEQUENCE          \n"
        "   10:d=5  hl=2 l=   3 prim:      OBJECT            :commonName\n"
        "   15:d=5  hl=2 l=   2 prim:      UTF8STRING        :\303(\n", {Asn1(134), Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d11", "3011a40f300d310b300906035504030c02c328", 3, 4, 143,
        "    0000 - 30 11 a4 0f 30 0d 31 0b-30 09 06 03 55 04 03 0c   0...0.1.0...U...\n"
        "    0010 - 02 c3 28                                          ..(\n", {Asn1(134), Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(58)}},
    {"551d23", "304b800101a142a42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d"
        "756c74698613687474703a2f2f6578616d706c652e6f72672f82028001", 1, 0, 1,
        "keyid:01\n"
        "DirName:/C=DE/O=Org/CN=Multi\n"
        "URI:http://example.org/\n"
        "serial:7F:FF\n", {}},
    {"551d23", "304b800101a142a42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d"
        "756c74698613687474703a2f2f6578616d706c652e6f72672f82028001", 1, -3, 1,
        "   keyid:01\n"
        "   DirName:/C=DE/O=Org/CN=Multi\n"
        "   URI:http://example.org/\n"
        "   serial:7F:FF\n", {}},
    {"551d20", "3081b330060604551d20003081a006022a03308199302306082b060105050702011617687474703a2f2f6370732e6578"
        "616d706c652e6f72672f303806082b06010505070202302c30201a0b56697369626c65204f7267301102010102094000"
        "000000000000000201fd0c084578706c69636974302006082b060105050702023014300a1e06004f0072006730001e06"
        "0042006d0070300c06082b060105050702023000300806032a0304020105300606022a043000", 1, 0, 1,
        "Policy: X509v3 Any Policy\n"
        "Policy: 1.2.3\n"
        "  CPS: http://cps.example.org/\n"
        "  User Notice:\n"
        "    Organization: Visible Org\n"
        "    Numbers: 1, 1180591620717411303424, -3\n"
        "    Explicit Text: Explicit\n"
        "  User Notice:\n"
        "    Organization: \n"
        "    Number: \n"
        "    Explicit Text: \n"
        "  User Notice:\n"
        "    Unknown Qualifier: 1.2.3.4\n"
        "Policy: 1.2.4\n", {}},
    {"551d1f", "3081843059a024a0228613687474703a2f2f6578616d706c652e6f72672f820b6578616d706c652e6f726781020186a2"
        "2da42b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c74693020"
        "a01aa118300a06035504030c0352656c300a060355040a13034f72678102078030003003810100", 1, 2, 1,
        "\n"
        "  Full Name:\n"
        "    URI:http://example.org/\n"
        "    DNS:example.org\n"
        "  Reasons:\n"
        "    Unused, Cessation Of Operation, Certificate Hold\n"
        "  CRL Issuer:\n"
        "    DirName: C = DE, O = Org + CN = Multi\n"
        "\n"
        "  Relative Name:\n"
        "    CN = Rel + O = Org\n"
        "  Reasons:\n"
        "    Unused\n"
        "\n"
        "\n"
        "  Reasons:\n"
        "    <EMPTY>\n", {}},
    {"2b0601050507300107", "3046300e310c300a06035504030c034c6f633034301f06082b060105050730018613687474703a2f2f6578616d706c65"
        "2e6f72672f301106022a03820b6578616d706c652e6f7267", 1, 3, 1,
        "   Issuer: CN = Loc\n"
        "      OCSP - URI:http://example.org/\n"
        "      1.2.3 - DNS:example.org", {}},
    {"2b0601050507300107", "3046300e310c300a06035504030c034c6f633034301f06082b060105050730018613687474703a2f2f6578616d706c65"
        "2e6f72672f301106022a03820b6578616d706c652e6f7267", 1, 0, 1,
        "Issuer: CN = Loc\n"
        "OCSP - URI:http://example.org/\n"
        "1.2.3 - DNS:example.org", {}},
    {"551d1c", "3029a017a0158613687474703a2f2f6578616d706c652e6f72672f8101ff8201ff830201028401ff8501ff", 1, 0, 1,
        "Full Name:\n"
        "  URI:http://example.org/\n"
        "Only User Certificates\n"
        "Only CA Certificates\n"
        "Indirect CRL\n"
        "Only Some Reasons:\n"
        "  Certificate Hold\n"
        "Only Attribute Certificates\n", {}},
    {"551d1e", "30819aa0563013820b6578616d706c652e6f7267800100810105300a87080a000000ff0000003022872020010db80000"
        "00000000000000000000ffffffff00000000000000000000000030078705010203040530068704c0000201a140302da4"
        "2b3029310b3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c7469300f810d"
        "61406578616d706c652e6f7267", 1, 1, 1,
        " Permitted:\n"
        "   DNS:example.org\n"
        "   IP:10.0.0.0/255.0.0.0\n"
        "   IP:2001:DB8:0:0:0:0:0:0/FFFF:FFFF:0:0:0:0:0:0\n"
        "   IP:IP Address:<invalid>\n"
        "   IP:IP Address:<invalid>\n"
        " Excluded:\n"
        "   DirName: C = DE, O = Org + CN = Multi\n"
        "   email:a@example.org\n", {}},
    {"2b65010401", "3023020100301e300a02010104057573657241301002090100000000000000000403750042", 1, 0, 1,
        "Version: 1 (0x0)\n"
        "Zone: 1, User: userA\n"
        "Zone: 18446744073709551616, User: u.B", {}},
    {"2b0601050507010e", "3015020103301006082b06010505071501040474657874", 1, 0, 1,
        "Path Length Constraint: 03\n"
        "Policy Language: Inherit all\n"
        "Policy Text: text\n", {}},
    {"551d0f", "030307ff80", 1, -2, 1,
        "  Digital Signature, Non Repudiation, Key Encipherment, Data Encipherment, Key Agreement, Certificate Sign, CRL Sign, Encipher Only, Decipher Only", {}},
    {"551d11", "3081a7a01d060a2b060104018237140203a00f0c0d75406578616d706c652e6f7267810d61406578616d706c652e6f72"
        "67820b6578616d706c652e6f7267a3023000a42b3029310b3009060355040613024445311a300a060355040a0c034f72"
        "67300c06035504030c054d756c7469a5008613687474703a2f2f6578616d706c652e6f72672f8704c000020187102001"
        "0db80000000000000000000000018705010203040588032a0304", 1, 0, 1,
        "othername:<unsupported>, email:a@example.org, DNS:example.org, X400Name:<unsupported>, DirName:/C=DE/O=Org/CN=Multi, EdiPartyName:<unsupported>, URI:http://example.org/, IP Address:192.0.2.1, IP Address:2001:DB8:0:0:0:0:0:1, IP Address:<invalid>, Registered ID:1.2.3.4", {}},
    {"2b06010505070101", "3073301f06082b060105050730018613687474703a2f2f6578616d706c652e6f72672f303206032a0304a42b3029310b"
        "3009060355040613024445311a300a060355040a0c034f7267300c06035504030c054d756c7469301c06082b06010505"
        "073002871020010db8000000000000000000000001", 1, 0, 1,
        "OCSP - URI:http://example.org/\n"
        "1.2.3.4 - DirName:/C=DE/O=Org/CN=Multi\n"
        "CA Issuers - IP Address:2001:DB8:0:0:0:0:0:1\n", {}},
};

struct Parsed {
    const char* value;
    int indent;
    int result;
    const char* output;
    std::vector<std::uint64_t> errors;
};

const Parsed ParseCases[] {
    {"308002010504034142430000", 4, 1,
        "    0:d=0  hl=2 l=inf  cons: SEQUENCE          \n"
        "    2:d=1  hl=2 l=   1 prim:  INTEGER           :05\n"
        "    5:d=1  hl=2 l=   3 prim:  OCTET STRING      :ABC\n"
        "   10:d=1  hl=2 l=   0 prim:  EOC               \n", {}},
    {"308002010504034142430000", 0, 1,
        "    0:d=0  hl=2 l=inf  cons: SEQUENCE          \n"
        "    2:d=1  hl=2 l=   1 prim: INTEGER           :05\n"
        "    5:d=1  hl=2 l=   3 prim: OCTET STRING      :ABC\n"
        "   10:d=1  hl=2 l=   0 prim: EOC               \n", {}},
    {"06028001", 4, 1,
        "    0:d=0  hl=2 l=   2 prim: OBJECT            :BAD OBJECT\n", {Asn1(216)}},
    {"0600", 4, 1,
        "    0:d=0  hl=2 l=   0 prim: OBJECT            :BAD OBJECT\n", {Asn1(216)}},
    {"01020000", 4, 1,
        "    0:d=0  hl=2 l=   2 prim: BOOLEAN           Bad boolean\n"
        ":-1\n", {Asn1(106)}},
    {"0202ff00", 4, 1,
        "    0:d=0  hl=2 l=   2 prim: INTEGER           :-0100\n", {}},
    {"0202ff00", 0, 1,
        "    0:d=0  hl=2 l=   2 prim: INTEGER           :-0100\n", {}},
    {"020180", 4, 1,
        "    0:d=0  hl=2 l=   1 prim: INTEGER           :-80\n", {}},
    {"0a01ff", 4, 1,
        "    0:d=0  hl=2 l=   1 prim: ENUMERATED        :-01\n", {}},
    {"1e0400410042", 4, 1,
        "    0:d=0  hl=2 l=   4 prim: BMPSTRING         \n", {}},
    {"1f81000100", 4, 1,
        "    0:d=0  hl=4 l=   1 prim: <ASN1 128>        \n"
        "      0001 - <SPACES/NULS>\n", {}},
    {"410100", 4, 1,
        "    0:d=0  hl=2 l=   1 prim: appl [ 1 ]        \n", {}},
    {"c10100", 4, 1,
        "    0:d=0  hl=2 l=   1 prim: priv [ 1 ]        \n", {}},
    {"a003020101", 4, 1,
        "    0:d=0  hl=2 l=   3 cons: cont [ 0 ]        \n"
        "    2:d=1  hl=2 l=   1 prim:  INTEGER           :01\n", {}},
    {"0403000102", 4, 1,
        "    0:d=0  hl=2 l=   3 prim: OCTET STRING      \n"
        "      0000 - 00 01 02                                          ...\n", {}},
    {"30050201", 4, 0,
        "Error in encoding\n", {Asn1(155)}},
    {"1f", 4, 0,
        "Error in encoding\n", {Asn1(123)}},
    {"04050120200000", 4, 1,
        "    0:d=0  hl=2 l=   5 prim: OCTET STRING      \n"
        "      0000 - 01                                                .\n"
        "      0005 - <SPACES/NULS>\n", {}},
    {"0000", 4, 2,
        "    0:d=0  hl=2 l=   0 prim: EOC               \n", {}},
    {"0000", 0, 2,
        "    0:d=0  hl=2 l=   0 prim: EOC               \n", {}},
    {"04800000", 4, 0,
        "Error in encoding\n", {Asn1(123)}},
    {"130241420c03e282ac160140170d3236313231353132303030305a180f32303236313231353132303030305a1a014112"
        "0131140141", 4, 1,
        "    0:d=0  hl=2 l=   2 prim: PRINTABLESTRING   :AB\n"
        "    4:d=0  hl=2 l=   3 prim: UTF8STRING        :\342\202\254\n"
        "    9:d=0  hl=2 l=   1 prim: IA5STRING         :@\n"
        "   12:d=0  hl=2 l=  13 prim: UTCTIME           :261215120000Z\n"
        "   27:d=0  hl=2 l=  15 prim: GENERALIZEDTIME   :20261215120000Z\n"
        "   44:d=0  hl=2 l=   1 prim: VISIBLESTRING     :A\n"
        "   47:d=0  hl=2 l=   1 prim: NUMERICSTRING     :1\n"
        "   50:d=0  hl=2 l=   1 prim: T61STRING         :A\n", {}},
    {"0303066e5d", 4, 1,
        "    0:d=0  hl=2 l=   3 prim: BIT STRING        \n"
        "      0000 - 06 6e 5d                                          .n]\n", {}},
    {"3080308002010100000000", 4, 1,
        "    0:d=0  hl=2 l=inf  cons: SEQUENCE          \n"
        "    2:d=1  hl=2 l=inf  cons:  SEQUENCE          \n"
        "    4:d=2  hl=2 l=   1 prim:   INTEGER           :01\n"
        "    7:d=2  hl=2 l=   0 prim:   EOC               \n"
        "    9:d=1  hl=2 l=   0 prim:  EOC               \n", {}},
    {"3080308002010100000000", 0, 1,
        "    0:d=0  hl=2 l=inf  cons: SEQUENCE          \n"
        "    2:d=1  hl=2 l=inf  cons: SEQUENCE          \n"
        "    4:d=2  hl=2 l=   1 prim: INTEGER           :01\n"
        "    7:d=2  hl=2 l=   0 prim: EOC               \n"
        "    9:d=1  hl=2 l=   0 prim: EOC               \n", {}},
    {"24800401410401420000", 4, 1,
        "    0:d=0  hl=2 l=inf  cons: OCTET STRING      \n"
        "    2:d=1  hl=2 l=   1 prim:  OCTET STRING      :A\n"
        "    5:d=1  hl=2 l=   1 prim:  OCTET STRING      :B\n"
        "    8:d=1  hl=2 l=   0 prim:  EOC               \n", {}},
    {"020101ff", 4, 0,
        "    0:d=0  hl=2 l=   1 prim: INTEGER           :01\n"
        "Error in encoding\n", {Asn1(123)}},
    {"0411000102030405060708090a0b0c0d0e0f10", 4, 1,
        "    0:d=0  hl=2 l=  17 prim: OCTET STRING      \n"
        "      0000 - 00 01 02 03 04 05 06 07-08 09 0a 0b 0c 0d 0e 0f   ................\n"
        "      0010 - 10                                                .\n", {}},
    {"1c0400000041", 4, 1,
        "    0:d=0  hl=2 l=   4 prim: UNIVERSALSTRING   \n"
        "      0000 - 00 00 00 41                                       ...A\n", {}},
    {"0903800001", 4, 1,
        "    0:d=0  hl=2 l=   3 prim: REAL              \n"
        "      0000 - 80 00 01                                          ...\n", {}},
};

std::vector<unsigned char> Hex(const char* text) {
    std::vector<unsigned char> bytes;
    for (; text[0] && text[1]; text += 2) {
        auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        bytes.push_back(static_cast<unsigned char>(digit(text[0]) << 4 | digit(text[1])));
    }
    return bytes;
}

class Built {
public:
    Built(const char* oid, const char* value) : oid_(Hex(oid)), value_(Hex(value)) {
        object_ = {nullptr, nullptr, 0, static_cast<int>(oid_.size()), oid_.data(), 0};
        string_ = {static_cast<int>(value_.size()), 4, value_.data(), 0};
        extension_ = {&object_, 0, &string_};
    }
    Built(const Built&) = delete;
    Built& operator=(const Built&) = delete;
    void* Get() { return &extension_; }

private:
    std::vector<unsigned char> oid_;
    std::vector<unsigned char> value_;
    LibreSslAsn1Object object_ {};
    Asn1String string_ {};
    Extension extension_ {};
};

constexpr char UnknownOid[] = "2a030405";

void CheckStandards() {
    for (const Standard& test : Standards) {
        Built built(test.oid, test.value);
        const std::size_t before = live.size();
        ERR_clear_error_nid_postfix();
        const Printed printed = PrintTo(built.Get(), true, test.flag << 16, test.indent);
        Require(printed.result == test.result);
        Require(printed.output == test.output);
        Require(Errors() == test.errors);
        Require(live.size() == before);
    }
}

void CheckParseCases() {
    for (const Parsed& test : ParseCases) {
        Built built(UnknownOid, test.value);
        const std::size_t before = live.size();
        ERR_clear_error_nid_postfix();
        const Printed printed = PrintTo(built.Get(), true, std::uint64_t {2} << 16, test.indent);
        Require(printed.result == test.result);
        Require(printed.output == test.output);
        Require(Errors() == test.errors);
        Require(live.size() == before);
    }
}

void CheckParseDumpOverread() {
    Built built(UnknownOid, "30800000040241");
    const std::size_t before = live.size();
    LibreSsl::Bio* out = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(out != nullptr);
    bool threw = false;
    try {
        X509V3_EXT_print_nid_postfix(out, built.Get(), std::uint64_t {2} << 16, 4);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    Require(threw);
    Require(BIO_free_nid_postfix(out) == 1);
    Require(live.size() == before);
}

void CheckStandardAllocationFailures() {
    for (const Standard& test : Standards) {
        Built built(test.oid, test.value);
        const std::size_t before = live.size();
        allocations = 0;
        X509V3_EXT_print_nid_postfix(nullptr, built.Get(), std::uint64_t {1} << 16, 4);
        const int needed = allocations;
        for (int failure = 0; failure < needed; ++failure) {
            ERR_clear_error_nid_postfix();
            allocations = 0;
            failAt = failure;
            const int result = X509V3_EXT_print_nid_postfix(nullptr, built.Get(), std::uint64_t {1} << 16, 4);
            failAt = -1;
            Require(result == 0 || result == 1);
            Require(live.size() == before);
            Errors();
        }
    }
}


template<typename TAction> void RequireRejected(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool rejected = false;
    try { action(); } catch (const std::runtime_error&) { rejected = errno == 71; }
    Require(rejected, location);
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous{};
        Require(VirtualProtect(data + bytes, bytes, PAGE_NOACCESS, &previous) != 0);
#else
        bytes = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        data = static_cast<unsigned char*>(mapped);
        Require(mprotect(data + bytes, bytes, PROT_NONE) == 0);
#endif
    }
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes * 2);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    unsigned char* Tail(const unsigned char* value, std::size_t size) {
        std::memcpy(data + bytes - size, value, size);
        return data + bytes - size;
    }
private:
    unsigned char* data = nullptr;
    std::size_t bytes = 0;
};

void CheckUnreadable(void* nonce) {
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    const Printed expected = PrintTo(nonce, true, 0, 4);
    Require(expected.result == 1 && !expected.output.empty());
    const std::size_t before = live.size();
    RequireRejected([&] { X509V3_EXT_print_nid_postfix(nullptr, unmapped, 0, 4); });

    Extension extension = *static_cast<Extension*>(nonce);
    extension.object = static_cast<LibreSslAsn1Object*>(unmapped);
    RequireRejected([&] { X509V3_EXT_print_nid_postfix(nullptr, &extension, 0, 4); });
    extension = *static_cast<Extension*>(nonce);
    extension.value = static_cast<Asn1String*>(unmapped);
    RequireRejected([&] { X509V3_EXT_print_nid_postfix(nullptr, &extension, 0, 4); });

    GuardedPage objectPage;
    LibreSslAsn1Object object = *static_cast<Extension*>(nonce)->object;
    Require(object.nid == 0 && object.length > 0);
    object.data = objectPage.Tail(object.data, static_cast<std::size_t>(object.length));
    extension = *static_cast<Extension*>(nonce);
    extension.object = &object;
    Require(PrintTo(&extension, true, 0, 4).output == expected.output);
    object.length = INT_MAX;
    RequireRejected([&] { X509V3_EXT_print_nid_postfix(nullptr, &extension, 0, 4); });

    GuardedPage valuePage;
    Asn1String value = *static_cast<Extension*>(nonce)->value;
    value.data = valuePage.Tail(value.data, static_cast<std::size_t>(value.length));
    extension = *static_cast<Extension*>(nonce);
    extension.value = &value;
    const Printed fromPage = PrintTo(&extension, true, 0, 4);
    Require(fromPage.result == expected.result && fromPage.output == expected.output);
    value.length = INT_MAX;
    RequireRejected([&] { X509V3_EXT_print_nid_postfix(nullptr, &extension, 0, 4); });
    Require(live.size() == before);
}

}

int main() {
    InitializeHeap();
    const unsigned char* input = Response;
    auto* response = d2i_OCSP_RESPONSE_nid_postfix(nullptr, &input, static_cast<std::int64_t>(sizeof Response));
    Require(response && input == Response + sizeof Response);
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic && basic->tbsResponseData);
    const LibreSslStack* responses = basic->tbsResponseData->responseExtensions;
    Require(responses && responses->num == 5);
    const auto* single = static_cast<const LibreSslOcspSingleResponse*>(OCSP_resp_get0_nid_postfix(basic, 0));
    Require(single);
    const auto* singles = static_cast<const LibreSslStack*>(single->singleExtensions);
    Require(singles && singles->num == 8);
    const std::size_t decoded = live.size();
    CheckCases(responses, singles);
    Require(live.size() == decoded);
    CheckAllocationFailures(responses);
    CheckAllocationFailures(singles);
    CheckNonceAllocation(responses->data[0]);
    CheckWithoutObject();
    CheckUnreadable(responses->data[0]);
    CheckStandards();
    CheckParseCases();
    CheckParseDumpOverread();
    CheckStandardAllocationFailures();
    Require(live.size() == decoded);
    OCSP_BASICRESP_free_nid_postfix(basic);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
    return 0;
}
