#include "prx/libSceHttp/include/Http.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string_view>

namespace {

constexpr int InvalidId = static_cast<int>(0x80431100u);
constexpr unsigned char Canary = 0xa5;

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "GuestHttpUnknownId failed: %s\n", what);
    std::abort();
}

bool FilledWith(const void* bytes, std::size_t size, unsigned char value) {
    const auto* data = static_cast<const unsigned char*>(bytes);
    for (std::size_t i = 0; i < size; ++i) {
        if (data[i] != value) return false;
    }
    return true;
}

template <typename Call>
void RequireNotImplemented(Call call, const char* function, const char* input, const char* what) {
    bool threw = false;
    try {
        call();
    } catch (const std::exception& error) {
        const std::string_view message = error.what();
        threw = message.find(function) != std::string_view::npos && message.find(input) != std::string_view::npos;
        if (!threw) std::fprintf(stderr, "GuestHttpUnknownId: unexpected exception: %s\n", error.what());
    }
    Require(threw, what);
}

}

int main() {
    alignas(16) unsigned char connectionStat[sizeof(HttpConnectionStat) + 16];
    std::memset(connectionStat, Canary, sizeof(connectionStat));
    Require(sceHttpDbgGetConnectionStat(-1, reinterpret_cast<HttpConnectionStat*>(connectionStat)) == InvalidId,
            "sceHttpDbgGetConnectionStat(-1) did not answer ERROR_INVALID_ID");
    Require(FilledWith(connectionStat, sizeof(connectionStat), Canary),
            "sceHttpDbgGetConnectionStat(-1) wrote the caller's buffer");

    alignas(16) unsigned char requestStat[64];
    std::memset(requestStat, Canary, sizeof(requestStat));
    Require(sceHttpDbgGetRequestStat(-1, reinterpret_cast<HttpRequestStat*>(requestStat)) == InvalidId,
            "sceHttpDbgGetRequestStat(-1) did not answer ERROR_INVALID_ID");
    Require(FilledWith(requestStat, sizeof(requestStat), Canary),
            "sceHttpDbgGetRequestStat(-1) wrote the caller's buffer");

    HttpRequestHeader headers[2];
    std::memset(headers, Canary, sizeof(headers));
    std::uint32_t headerCount = 7;
    alignas(16) char contentLength[32];
    std::memset(contentLength, static_cast<char>(Canary), sizeof(contentLength));
    constexpr std::size_t canarySize = static_cast<std::size_t>(0xa5a5a5a5u);
    std::size_t contentLengthSize = canarySize;
    Require(sceHttpRequestGetAllHeaders(0, headers, &headerCount, contentLength, &contentLengthSize) == InvalidId,
            "sceHttpRequestGetAllHeaders(0) did not answer ERROR_INVALID_ID");
    Require(FilledWith(headers, sizeof(headers), Canary) && headerCount == 7 &&
            FilledWith(contentLength, sizeof(contentLength), Canary) && contentLengthSize == canarySize,
            "sceHttpRequestGetAllHeaders(0) wrote the caller's buffers");

    RequireNotImplemented([&] { sceHttpDbgGetConnectionStat(-1, nullptr); },
                          "sceHttpDbgGetConnectionStat", "null stat",
                          "sceHttpDbgGetConnectionStat answered a null stat before sceHttpInit");
    RequireNotImplemented([&] { sceHttpDbgGetRequestStat(-1, nullptr); },
                          "sceHttpDbgGetRequestStat", "null stat",
                          "sceHttpDbgGetRequestStat answered a null stat before sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, nullptr, &headerCount, contentLength, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null headers",
                          "sceHttpRequestGetAllHeaders answered null headers before sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, nullptr, contentLength, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null headerCount",
                          "sceHttpRequestGetAllHeaders answered null headerCount before sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, &headerCount, nullptr, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null contentLength",
                          "sceHttpRequestGetAllHeaders answered null contentLength before sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, &headerCount, contentLength, nullptr); },
                          "sceHttpRequestGetAllHeaders", "null contentLengthSize",
                          "sceHttpRequestGetAllHeaders answered null contentLengthSize before sceHttpInit");
    Require(FilledWith(headers, sizeof(headers), Canary) && headerCount == 7 &&
            FilledWith(contentLength, sizeof(contentLength), Canary) && contentLengthSize == canarySize,
            "a null pointer refusal wrote the caller's buffers before throwing");

    RequireNotImplemented([&] { sceHttpDbgGetConnectionStat(0, reinterpret_cast<HttpConnectionStat*>(connectionStat)); },
                          "sceHttpDbgGetConnectionStat", "connectionId",
                          "sceHttpDbgGetConnectionStat accepted an unmeasured id before sceHttpInit");
    Require(FilledWith(connectionStat, sizeof(connectionStat), Canary),
            "sceHttpDbgGetConnectionStat(0) wrote the caller's buffer before throwing");
    RequireNotImplemented([&] { sceHttpDbgGetRequestStat(0, reinterpret_cast<HttpRequestStat*>(requestStat)); },
                          "sceHttpDbgGetRequestStat", "requestId",
                          "sceHttpDbgGetRequestStat accepted an unmeasured id before sceHttpInit");
    Require(FilledWith(requestStat, sizeof(requestStat), Canary),
            "sceHttpDbgGetRequestStat(0) wrote the caller's buffer before throwing");
    for (const int requestId : {1, -1}) {
        RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(requestId, headers, &headerCount, contentLength, &contentLengthSize); },
                              "sceHttpRequestGetAllHeaders", "requestId",
                              "sceHttpRequestGetAllHeaders accepted an id other than 0 before sceHttpInit");
    }
    Require(FilledWith(headers, sizeof(headers), Canary) && headerCount == 7 &&
            FilledWith(contentLength, sizeof(contentLength), Canary) && contentLengthSize == canarySize,
            "sceHttpRequestGetAllHeaders wrote the caller's buffers before throwing");

    const int context = sceHttpInit_nid_postfix(0, 0, 0x10000);
    Require(context > 0, "sceHttpInit failed");
    RequireNotImplemented([&] { sceHttpDbgGetConnectionStat(-1, nullptr); },
                          "sceHttpDbgGetConnectionStat", "null stat",
                          "sceHttpDbgGetConnectionStat answered a null stat after sceHttpInit");
    RequireNotImplemented([&] { sceHttpDbgGetRequestStat(-1, nullptr); },
                          "sceHttpDbgGetRequestStat", "null stat",
                          "sceHttpDbgGetRequestStat answered a null stat after sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, nullptr, &headerCount, contentLength, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null headers",
                          "sceHttpRequestGetAllHeaders answered null headers after sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, nullptr, contentLength, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null headerCount",
                          "sceHttpRequestGetAllHeaders answered null headerCount after sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, &headerCount, nullptr, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "null contentLength",
                          "sceHttpRequestGetAllHeaders answered null contentLength after sceHttpInit");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, &headerCount, contentLength, nullptr); },
                          "sceHttpRequestGetAllHeaders", "null contentLengthSize",
                          "sceHttpRequestGetAllHeaders answered null contentLengthSize after sceHttpInit");
    RequireNotImplemented([&] { sceHttpDbgGetConnectionStat(-1, reinterpret_cast<HttpConnectionStat*>(connectionStat)); },
                          "sceHttpDbgGetConnectionStat", "initialized",
                          "sceHttpDbgGetConnectionStat accepted an initialized library");
    RequireNotImplemented([&] { sceHttpDbgGetRequestStat(-1, reinterpret_cast<HttpRequestStat*>(requestStat)); },
                          "sceHttpDbgGetRequestStat", "initialized",
                          "sceHttpDbgGetRequestStat accepted an initialized library");
    RequireNotImplemented([&] { sceHttpRequestGetAllHeaders(0, headers, &headerCount, contentLength, &contentLengthSize); },
                          "sceHttpRequestGetAllHeaders", "initialized",
                          "sceHttpRequestGetAllHeaders accepted an initialized library");
    Require(FilledWith(connectionStat, sizeof(connectionStat), Canary) &&
            FilledWith(requestStat, sizeof(requestStat), Canary) &&
            FilledWith(headers, sizeof(headers), Canary) && headerCount == 7 &&
            FilledWith(contentLength, sizeof(contentLength), Canary) && contentLengthSize == canarySize,
            "an initialized-library refusal wrote the caller's buffers");
    Require(sceHttpTerm_nid_postfix(context) == 0, "sceHttpTerm failed");

    std::puts("guest_http_unknown_id ok");
    return 0;
}
