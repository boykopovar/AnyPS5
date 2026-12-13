#include "prx/libSceIcu/TextPathUtils.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidCharFound = 10;

std::string LastError;

void APS5_VABI CaptureError(void*, const char* fmt, void* argsPtr) {
    if (fmt && argsPtr) LastError = fmt;
}

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "TextPathUtils test failed: %s\n", what);
    std::abort();
}

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    Expect(false, what);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    char16_t decBuf[16]{};
    const std::int32_t decLen = uprv_itou_nid_postfix(decBuf, 16, 42, 10, 4);
    Expect(decLen == 4 && decBuf[0] == u'0' && decBuf[1] == u'0' && decBuf[2] == u'4' && decBuf[3] == u'2' &&
               decBuf[4] == u'\0',
           "uprv_itou zero-pads decimal output and NUL-terminates");

    char16_t hexBuf[16]{};
    const std::int32_t hexLen = uprv_itou_nid_postfix(hexBuf, 16, 0xCAFE, 16, 0);
    Expect(hexLen == 4 && hexBuf[0] == u'C' && hexBuf[1] == u'A' && hexBuf[2] == u'F' && hexBuf[3] == u'E' &&
               hexBuf[4] == u'\0',
           "uprv_itou formats uppercase hex");

    Expect(uprv_pathIsAbsolute_nid_postfix("/app0/eboot.bin") == 1, "leading slash path is absolute");
    Expect(uprv_pathIsAbsolute_nid_postfix("relative/path") == 0, "relative path is not absolute");
    Expect(uprv_pathIsAbsolute_nid_postfix("") == 0, "empty path is not absolute");
    Expect(uprv_pathIsAbsolute_nid_postfix(nullptr) == 0, "null path is not absolute");

    Icu::DataSwapper ds{};
    ds.printError = reinterpret_cast<Icu::DataPrintError>(&CaptureError);
    const char input[] = "AZaz09";
    std::uint8_t output[6]{};
    std::int32_t status = Success;
    const std::int32_t count = uprv_ebcdicFromAscii_nid_postfix(&ds, input, 6, output, &status);
    Expect(status == Success && count == 6 && output[0] == 0xC1 && output[1] == 0xE9 && output[2] == 0x81 &&
               output[3] == 0xA9 && output[4] == 0xF0 && output[5] == 0xF9,
           "uprv_ebcdicFromAscii converts invariant ASCII to EBCDIC");

    const std::uint8_t badInput[] = {'A', 0xFF};
    std::uint8_t badOut[2]{};
    std::int32_t badStatus = Success;
    LastError.clear();
    Expect(uprv_ebcdicFromAscii_nid_postfix(&ds, badInput, 2, badOut, &badStatus) == 0 &&
               badStatus == InvalidCharFound && !LastError.empty(),
           "non-invariant byte triggers U_INVALID_CHAR_FOUND");

    std::int32_t argStatus = Success;
    Expect(uprv_ebcdicFromAscii_nid_postfix(nullptr, input, 6, output, &argStatus) == 0 &&
               argStatus == IllegalArgument,
           "null swapper sets U_ILLEGAL_ARGUMENT_ERROR");

    ExpectThrow([&] { uprv_itou_nid_postfix(nullptr, 8, 1, 10, 0); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] { uprv_itou_nid_postfix(decBuf, 8, 1, 99, 0); }, "invalid radix throws");
    Expect(errno == ERANGE, "errno preserved on TextPathUtils throw");

    std::puts("text path utils tests passed");
    return 0;
}
