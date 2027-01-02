#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libSceHttp/src/Options.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "ProcessParametersFixture.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

constexpr int BeforeInit = static_cast<int>(0x80431001u);
constexpr int InvalidId = static_cast<int>(0x80431100u);
constexpr int InvalidValue = static_cast<int>(0x804311FEu);
constexpr int UnknownId = 0x7fff0000;
constexpr int Network = static_cast<int>(0x80431063u);
constexpr int BeforeSend = static_cast<int>(0x80431065u);
constexpr int NotFound = static_cast<int>(0x80431025u);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "%s\n", what);
    std::abort();
}

int Get(int (APS5_VABI *getter)(int, int*), int id) {
    int value = -1;
    Require(getter(id, &value) == 0, "an option getter failed on a live object");
    return value;
}

void CheckAutoRedirect(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetAutoRedirect, pattern) == 1, "a template does not follow redirects by default");
    Require(sceHttpSetAutoRedirect(pattern, 0) == 0, "sceHttpSetAutoRedirect failed on a template");
    Require(Get(sceHttpGetAutoRedirect, pattern) == 0, "sceHttpGetAutoRedirect does not return what was set");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    Require(Get(sceHttpGetAutoRedirect, connection) == 0 && Get(sceHttpGetAutoRedirect, request) == 0, "a connection or request did not take its parent's redirect option");
    Require(sceHttpSetAutoRedirect(request, 7) == 0 && Get(sceHttpGetAutoRedirect, request) == 1, "a nonzero value did not enable redirects");
    Require(Get(sceHttpGetAutoRedirect, connection) == 0, "setting a request changed its connection");
    Require(sceHttpSetAutoRedirect(pattern, 1) == 0 && Get(sceHttpGetAutoRedirect, connection) == 0, "an existing connection followed a later template change");
    Require(sceHttpGetAutoRedirect(request, nullptr) == InvalidValue, "a null output was not refused");
    Require(sceHttpGetAutoRedirect(UnknownId, nullptr) == InvalidValue, "the output pointer is not checked before the id");
    int value = 0;
    Require(sceHttpGetAutoRedirect(UnknownId, &value) == InvalidId && sceHttpSetAutoRedirect(UnknownId, 1) == InvalidId, "an unknown id was not refused");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpGetAutoRedirect(request, &value) == InvalidId, "a deleted request still has options");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

void CheckAuthEnabled(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetAuthEnabled, pattern) == 0, "authentication is enabled by default");
    Require(sceHttpSetAuthEnabled(pattern, 1) == 0 && Get(sceHttpGetAuthEnabled, pattern) == 1, "sceHttpGetAuthEnabled did not return the set value");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    Require(Get(sceHttpGetAuthEnabled, connection) == 1 && Get(sceHttpGetAuthEnabled, request) == 1, "a child did not inherit its parent's authentication option");
    Require(sceHttpSetAuthEnabled(request, 0) == 0 && Get(sceHttpGetAuthEnabled, request) == 0, "authentication could not be disabled on a request");
    Require(Get(sceHttpGetAuthEnabled, connection) == 1 && Get(sceHttpGetAuthEnabled, pattern) == 1, "setting a request changed its parent options");
    int value = -1;
    Require(sceHttpGetAuthEnabled(request, nullptr) == InvalidValue, "a null authentication output was not refused");
    Require(sceHttpGetAuthEnabled(UnknownId, nullptr) == InvalidValue, "the authentication output pointer is not checked before the id");
    Require(sceHttpGetAuthEnabled(UnknownId, &value) == InvalidId && sceHttpSetAuthEnabled(UnknownId, 1) == InvalidId, "an unknown id was not refused for authentication options");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpGetAuthEnabled(request, &value) == InvalidId, "a deleted request still has authentication options");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

void CheckCookieEnabled(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetCookieEnabled, pattern) == 0, "a template enables cookies by default");
    for (const int value : {0, 1, 2, 3, 255, -1, std::numeric_limits<int>::min(), 256}) {
        Require(sceHttpSetCookieEnabled(pattern, value) == 0 && Get(sceHttpGetCookieEnabled, pattern) == value, "the cookie-enabled getter does not return the raw value that was set");
    }
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    Require(Get(sceHttpGetCookieEnabled, connection) == 256 && Get(sceHttpGetCookieEnabled, request) == 256, "a child did not inherit its parent's raw cookie option");
    Require(sceHttpSetCookieEnabled(request, 0) == 0 && Get(sceHttpGetCookieEnabled, request) == 0, "the cookie option could not be disabled on a child");
    Require(Get(sceHttpGetCookieEnabled, connection) == 256 && Get(sceHttpGetCookieEnabled, pattern) == 256, "changing a child changed its parent or sibling");
    int value = -1;
    Require(sceHttpGetCookieEnabled(request, nullptr) == InvalidValue, "a null cookie output was not refused");
    Require(sceHttpGetCookieEnabled(UnknownId, &value) == InvalidId && value == -1 && sceHttpSetCookieEnabled(UnknownId, 2) == InvalidId, "an unknown id was not refused for cookie options");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpGetCookieEnabled(request, &value) == InvalidId && value == -1 && sceHttpSetCookieEnabled(request, 2) == InvalidId, "a deleted request retained its cookie option");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

void CheckNonblock(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetNonblock, pattern) == 0 && Get(sceHttpTryGetNonblock, pattern) == 0, "a template is nonblocking by default");
    Require(sceHttpSetNonblock(pattern, 1) == 0, "sceHttpSetNonblock failed on a template");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    Require(Get(sceHttpGetNonblock, connection) == 1, "a connection did not take its template's nonblocking option");
    Require(sceHttpTrySetNonblock(connection, 0) == 0 && Get(sceHttpTryGetNonblock, connection) == 0 && Get(sceHttpGetNonblock, connection) == 0, "sceHttpTrySetNonblock did not change the option sceHttpGetNonblock reads");
    Require(Get(sceHttpGetNonblock, pattern) == 1, "setting a connection changed its template");
    int value = 0;
    Require(sceHttpGetNonblock(connection, nullptr) == InvalidValue && sceHttpTryGetNonblock(connection, nullptr) == InvalidValue, "a null output was not refused");
    Require(sceHttpGetNonblock(UnknownId, &value) == InvalidId && sceHttpTryGetNonblock(UnknownId, &value) == InvalidId, "an unknown id was not refused by the getters");
    Require(sceHttpSetNonblock(UnknownId, 1) == InvalidId && sceHttpTrySetNonblock(UnknownId, 1) == InvalidId, "an unknown id was not refused by the setters");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

void CheckNamedChildren(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(sceHttpSetAuthEnabled(pattern, 1) == 0 && sceHttpSetCookieEnabled(pattern, 3) == 0, "the template options could not be set");
    const int connection = sceHttpCreateConnection(pattern, "example.com", "http", 80, 1);
    Require(connection > 0 && connection != pattern, "sceHttpCreateConnection did not return a new id");
    const int request = sceHttpCreateRequest(connection, 0, "/a", 0);
    const int urlRequest = sceHttpCreateRequestWithURL2(connection, "GET", "http://example.com/b", 0);
    Require(request > 0 && urlRequest > 0 && request != urlRequest && request != connection && urlRequest != connection, "the requests did not get new ids");
    for (const int id : {connection, request, urlRequest}) {
        Require(Get(sceHttpGetAuthEnabled, id) == 1 && Get(sceHttpGetCookieEnabled, id) == 3, "a connection or request did not take its parent's options");
    }
    Require(sceHttpSetCookieEnabled(request, 0) == 0 && Get(sceHttpGetCookieEnabled, request) == 0, "the cookie option could not be changed on a request");
    Require(Get(sceHttpGetCookieEnabled, urlRequest) == 3 && Get(sceHttpGetCookieEnabled, connection) == 3, "changing one request changed its sibling or connection");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteRequest(urlRequest) == 0, "the requests could not be deleted");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

std::array<std::byte, 64> g_process{};

void SetSdkVersion(std::uint32_t version) {
    std::memcpy(g_process.data() + 16, &version, sizeof(version));
}

void APS5_VABI SocketCreated(std::int32_t, std::int32_t, void*) {
}

void CheckOfflineSetters(int context) {
    Require(ProcessParametersFixture::Install(g_process.data(), g_process.size()), "the process parameters were not installed");
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    for (const int id : {pattern, connection, request}) {
        Require(sceHttpSetHttp09Enabled(id, 1) == 0 && sceHttpSetHttp09Enabled(id, 0) == 0 && sceHttpSetHttp09Enabled(id, 2) == 0, "sceHttpSetHttp09Enabled refused a live object");
        Require(sceHttpSetPriorityOption(id, 3) == 0 && sceHttpSetPriorityOption(id, -1) == 0, "sceHttpSetPriorityOption refused a live object");
        Require(sceHttpSetPolicyOption(id, 1) == 0 && sceHttpSetPolicyOption(id, -1) == 0, "sceHttpSetPolicyOption refused a live object");
    }
    Require(sceHttpSetHttp09Enabled(UnknownId, 1) == InvalidId, "sceHttpSetHttp09Enabled took an unknown id");
    Require(sceHttpSetPriorityOption(UnknownId, 1) == InvalidId, "sceHttpSetPriorityOption took an unknown id");
    Require(sceHttpSetPolicyOption(UnknownId, 1) == InvalidId, "sceHttpSetPolicyOption took an unknown id");
    int marker = 0;
    SetSdkVersion(0x014FFFFFu);
    for (const int id : {pattern, connection, request}) {
        Require(sceHttpSetSocketCreationCallback(id, SocketCreated, &marker) == InvalidValue, "a title built before SDK 1.50 set a socket creation callback");
    }
    Require(sceHttpSetSocketCreationCallback(UnknownId, SocketCreated, &marker) == InvalidId, "the id is not checked before the SDK version");
    SetSdkVersion(0x01500000u);
    for (const int id : {pattern, connection, request}) {
        Require(sceHttpSetSocketCreationCallback(id, SocketCreated, &marker) == 0, "sceHttpSetSocketCreationCallback refused a live object");
        Require(sceHttpSetSocketCreationCallback(id, nullptr, nullptr) == 0, "a null socket creation callback was refused");
    }
    Require(sceHttpSetSocketCreationCallback(UnknownId, SocketCreated, &marker) == InvalidId, "sceHttpSetSocketCreationCallback took an unknown id");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpSetHttp09Enabled(request, 1) == InvalidId && sceHttpSetSocketCreationCallback(pattern, SocketCreated, &marker) == InvalidId, "a deleted object still took an option");
}

void CheckOfflineSettersBeforeInit() {
    Require(sceHttpSetChunkedTransferEnabled(UnknownId, std::numeric_limits<int>::min()) == BeforeInit, "sceHttpSetChunkedTransferEnabled answered before sceHttpInit");
    Require(sceHttpsSetMinSslVersion(UnknownId, std::numeric_limits<std::uint32_t>::max()) == BeforeInit, "sceHttpsSetMinSslVersion answered before sceHttpInit");
    Require(sceHttpsSetSslVersion(UnknownId, 0) == BeforeInit && sceHttpsSetSslCallback(UnknownId, nullptr, nullptr) == BeforeInit, "an SSL setter answered before sceHttpInit");
    Require(sceHttpsEnableOption(UnknownId, 0x4000u) == BeforeInit && sceHttpsDisableOption(UnknownId, 0x01u) == BeforeInit, "an SSL option answered before sceHttpInit");
    Require(sceHttpsLoadCert(UnknownId, 0, nullptr, nullptr, nullptr) == BeforeInit && sceHttpsUnloadCert(UnknownId) == BeforeInit, "a certificate call answered before sceHttpInit");
    Require(sceHttpRedirectCacheFlush(UnknownId) == BeforeInit, "sceHttpRedirectCacheFlush answered before sceHttpInit");
    Require(sceHttpSetConnectTimeOut(UnknownId, 0) == BeforeInit && sceHttpSetSendTimeOut(UnknownId, 0) == BeforeInit && sceHttpSetRecvTimeOut(UnknownId, 0) == BeforeInit, "a timeout answered before sceHttpInit");
    Require(sceHttpSetResolveTimeOut(UnknownId, 0) == BeforeInit && sceHttpSetResolveRetry(UnknownId, -1) == BeforeInit, "a resolver setting answered before sceHttpInit");
    Require(sceHttpSetRecvBlockSize(UnknownId, 0) == BeforeInit && sceHttpSetResponseHeaderMaxSize(UnknownId, 0) == BeforeInit, "a size setting answered before sceHttpInit");
    Require(sceHttpSetRedirectCallback(UnknownId, nullptr, nullptr) == BeforeInit && sceHttpSetCookieRecvCallback(UnknownId, nullptr, nullptr) == BeforeInit, "a callback setter answered before sceHttpInit");
    Require(sceHttpSetCookieSendCallback(UnknownId, nullptr, nullptr) == BeforeInit && sceHttpSetAuthInfoCallback(UnknownId, nullptr, nullptr) == BeforeInit, "a callback setter answered before sceHttpInit");
    Require(sceHttpAddRequestHeader(UnknownId, nullptr, nullptr, 7) == BeforeInit && sceHttpRemoveRequestHeader(UnknownId, nullptr) == BeforeInit, "a header call answered before sceHttpInit");
    Require(sceHttpAbortRequest(UnknownId) == BeforeInit && sceHttpSetRequestContentLength(UnknownId, 0) == BeforeInit && sceHttpSendRequest(UnknownId, nullptr, 0) == BeforeInit, "a request call answered before sceHttpInit");
    Require(sceHttpGetStatusCode(UnknownId, nullptr) == BeforeInit && sceHttpReadData(UnknownId, nullptr, 0) == BeforeInit, "a response reader answered before sceHttpInit");
    Require(sceHttpGetResponseContentLength(UnknownId, nullptr, nullptr) == BeforeInit && sceHttpGetAllResponseHeaders(UnknownId, nullptr, nullptr) == BeforeInit, "a response reader answered before sceHttpInit");
    Require(sceHttpAddQuery(UnknownId, nullptr) == InvalidValue && sceHttpAddQuery(UnknownId, "a=b") == InvalidId, "sceHttpAddQuery started requiring initialisation");
    Require(sceHttpGetEpollId(UnknownId, nullptr, nullptr) == BeforeInit, "sceHttpGetEpollId answered before sceHttpInit");
    Require(sceHttpSetEpollId(UnknownId, std::numeric_limits<int>::min(), reinterpret_cast<void*>(std::uintptr_t{0x10})) == BeforeInit, "sceHttpSetEpollId answered before sceHttpInit");
    Require(sceHttpSetHttp09Enabled(UnknownId, 1) == BeforeInit, "sceHttpSetHttp09Enabled answered before sceHttpInit");
    Require(sceHttpSetPriorityOption(UnknownId, 1) == BeforeInit, "sceHttpSetPriorityOption answered before sceHttpInit");
    Require(sceHttpSetPolicyOption(UnknownId, 1) == BeforeInit, "sceHttpSetPolicyOption answered before sceHttpInit");
    Require(sceHttpSetSocketCreationCallback(UnknownId, nullptr, nullptr) == BeforeInit, "sceHttpSetSocketCreationCallback answered before sceHttpInit");
}

void CheckAcceptEncodingGzip(int context) {
    const int plain = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, plain) == 0, "a template asks for gzip by default");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(context, 1) == 0, "sceHttpSetDefaultAcceptEncodingGZIPEnabled failed");
    const int compressed = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, compressed) == 1, "a new template did not take its context's gzip default");
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, plain) == 0, "the context default changed an existing template");
    const int connection = sceHttpCreateConnectionWithURL(compressed, "http://example.com/", 1);
    Require(sceHttpSetAcceptEncodingGZIPEnabled(connection, 0) == 0 && Get(sceHttpGetAcceptEncodingGZIPEnabled, connection) == 0, "sceHttpGetAcceptEncodingGZIPEnabled does not return what was set");
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, compressed) == 1, "setting a connection changed its template");
    const int other = sceHttpInit_nid_postfix(1, 1, 0x10000);
    const int otherTemplate = sceHttpCreateTemplate(other, "anyps5-test", 2, 0);
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, otherTemplate) == 0, "one context's gzip default reached another context");
    int value = 0;
    Require(sceHttpGetAcceptEncodingGZIPEnabled(connection, nullptr) == InvalidValue, "a null output was not refused");
    Require(sceHttpGetAcceptEncodingGZIPEnabled(UnknownId, &value) == InvalidId && sceHttpSetAcceptEncodingGZIPEnabled(UnknownId, 1) == InvalidId, "an unknown id was not refused");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(UnknownId, 1) == InvalidId, "an unknown context was not refused");
    Require(sceHttpDeleteTemplate(otherTemplate) == 0 && sceHttpTerm_nid_postfix(other) == 0, "the second context did not close");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(other, 1) == InvalidId, "a closed context still takes a gzip default");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(context, 0) == 0, "the gzip default could not be reset");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(compressed) == 0 && sceHttpDeleteTemplate(plain) == 0, "delete failed");
}

void CheckEpoll(int context) {
    HttpEpollHandle epoll = nullptr;
    Require(sceHttpCreateEpoll(context, &epoll) == 0 && epoll != nullptr, "sceHttpCreateEpoll failed");
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const auto initial = FindHttpOptions(pattern);
    Require(initial && initial->epollId == -1, "a template did not start with the default epoll id");
    int marker = 0;
    for (const int value : {std::numeric_limits<int>::min(), -1, 0, std::numeric_limits<int>::max()}) {
        Require(sceHttpSetEpollId(pattern, value, &marker) == 0, "sceHttpSetEpollId refused a 32-bit epoll id");
        const auto options = FindHttpOptions(pattern);
        Require(options && options->epollId == value, "sceHttpSetEpollId did not retain the epoll id");
    }
    Require(sceHttpSetEpollId(pattern, 17, &marker) == 0, "sceHttpSetEpollId failed on a template");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const auto connectionOptions = FindHttpOptions(connection);
    Require(connectionOptions && connectionOptions->epollId == 17, "a connection did not inherit its template's epoll id");
    Require(sceHttpSetEpollId(connection, std::numeric_limits<int>::min(), reinterpret_cast<void*>(std::uintptr_t{0x10})) == 0, "sceHttpSetEpollId read its user argument");
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    const auto requestOptions = FindHttpOptions(request);
    Require(requestOptions && requestOptions->epollId == std::numeric_limits<int>::min(), "a request did not inherit its connection's epoll id");
    Require(sceHttpSetEpollId(request, std::numeric_limits<int>::max(), nullptr) == 0, "sceHttpSetEpollId failed on a request");
    Require(FindHttpOptions(request)->epollId == std::numeric_limits<int>::max() && FindHttpOptions(connection)->epollId == std::numeric_limits<int>::min() && FindHttpOptions(pattern)->epollId == 17, "changing a request changed a parent epoll id");
    Require(sceHttpSetEpollId(pattern, 23, nullptr) == 0 && FindHttpOptions(connection)->epollId == std::numeric_limits<int>::min(), "an existing connection followed a later template epoll id change");
    Require(sceHttpSetEpollId(context, 1, nullptr) == InvalidId && sceHttpSetEpollId(UnknownId, std::numeric_limits<int>::max(), reinterpret_cast<void*>(std::uintptr_t{0x10})) == InvalidId, "sceHttpSetEpollId accepted an invalid object id");
    int epollId = 7;
    void* idArgument = &marker;
    Require(sceHttpGetEpollId(pattern, &epollId, &idArgument) == 0 && epollId == 23 && idArgument == &marker, "sceHttpGetEpollId did not return a template's epoll id");
    Require(sceHttpGetEpollId(connection, &epollId, &idArgument) == 0 && epollId == std::numeric_limits<int>::min() && idArgument == &marker, "sceHttpGetEpollId did not return a connection's epoll id");
    Require(sceHttpGetEpollId(request, &epollId, &idArgument) == 0 && epollId == std::numeric_limits<int>::max() && idArgument == &marker, "sceHttpGetEpollId did not return a request's epoll id");
    epollId = 7;
    Require(sceHttpGetEpollId(UnknownId, nullptr, &idArgument) == InvalidValue, "the epoll id output is not checked before the id");
    Require(sceHttpGetEpollId(UnknownId, &epollId, &idArgument) == InvalidId && epollId == 7 && idArgument == &marker, "sceHttpGetEpollId changed outputs for an unknown id");
    HttpEpollHandle bound = epoll;
    void* argument = &marker;
    Require(sceHttpGetEpoll(request, &bound, &argument) == 0 && bound == nullptr && argument == nullptr, "a new request is bound to an epoll");
    Require(sceHttpSetEpoll(request, epoll, &marker) == 0, "sceHttpSetEpoll failed");
    Require(sceHttpGetEpoll(request, &bound, &argument) == 0 && bound == epoll && argument == &marker, "sceHttpGetEpoll does not return the binding that was set");
    bound = nullptr;
    Require(sceHttpGetEpoll(request, &bound, nullptr) == 0 && bound == epoll, "sceHttpGetEpoll needs the argument output");
    Require(sceHttpGetEpoll(connection, &bound, &argument) == 0 && bound == nullptr, "binding a request bound its connection");
    Require(sceHttpUnsetEpoll(request) == 0 && sceHttpGetEpoll(request, &bound, &argument) == 0 && bound == nullptr && argument == nullptr, "sceHttpUnsetEpoll left the binding");
    Require(sceHttpGetEpoll(request, nullptr, &argument) == InvalidValue, "a null epoll output was not refused");
    Require(sceHttpGetEpoll(UnknownId, &bound, &argument) == InvalidId && sceHttpSetEpoll(UnknownId, epoll, nullptr) == InvalidId && sceHttpUnsetEpoll(UnknownId) == InvalidId, "an unknown id was not refused");
    const auto unknownEpoll = reinterpret_cast<HttpEpollHandle>(std::uintptr_t{0x1234});
    Require(sceHttpSetEpoll(request, nullptr, &marker) == InvalidId && sceHttpSetEpoll(request, unknownEpoll, &marker) == InvalidId, "sceHttpSetEpoll took a handle that is not an epoll");
    Require(sceHttpDestroyEpoll(context, epoll) == 0, "sceHttpDestroyEpoll failed");
    Require(sceHttpSetEpoll(request, epoll, &marker) == InvalidId, "sceHttpSetEpoll took a destroyed epoll");
    Require(sceHttpGetEpoll(request, &bound, &argument) == 0 && bound == nullptr, "a refused sceHttpSetEpoll changed the binding");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpSetEpollId(request, 1, nullptr) == InvalidId, "a deleted request still accepted an epoll id");
    Require(sceHttpSetDelayBuildRequestEnabled(request, 1) == InvalidId, "a deleted request still accepted delay build request");
}

void CheckTermEndsOptions() {
    const int context = sceHttpInit_nid_postfix(1, 1, 0x10000);
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    Require(sceHttpTerm_nid_postfix(context) == 0, "sceHttpTerm failed");
    int value = -1;
    HttpEpollHandle bound = nullptr;
    Require(sceHttpGetAutoRedirect(pattern, &value) == BeforeInit && sceHttpSetAutoRedirect(pattern, 0) == BeforeInit, "the redirect option outlived the last sceHttpTerm");
    Require(sceHttpGetAuthEnabled(pattern, &value) == BeforeInit && sceHttpSetAuthEnabled(pattern, 0) == BeforeInit, "the authentication option outlived the last sceHttpTerm");
    Require(sceHttpGetCookieEnabled(pattern, &value) == InvalidId && sceHttpSetCookieEnabled(pattern, 0) == InvalidId, "the cookie option outlived the last sceHttpTerm");
    Require(sceHttpGetNonblock(connection, &value) == BeforeInit && sceHttpTryGetNonblock(connection, &value) == BeforeInit, "the nonblocking getters work after the last sceHttpTerm");
    Require(sceHttpSetNonblock(connection, 1) == BeforeInit && sceHttpTrySetNonblock(connection, 1) == BeforeInit, "the nonblocking setters work after the last sceHttpTerm");
    Require(sceHttpGetAcceptEncodingGZIPEnabled(pattern, &value) == BeforeInit && sceHttpSetAcceptEncodingGZIPEnabled(pattern, 1) == BeforeInit, "the gzip option outlived the last sceHttpTerm");
    Require(sceHttpGetEpoll(connection, &bound, nullptr) == BeforeInit && sceHttpUnsetEpoll(connection) == BeforeInit, "the epoll binding outlived the last sceHttpTerm");
    Require(sceHttpGetEpollId(connection, nullptr, nullptr) == BeforeInit, "the epoll id binding outlived the last sceHttpTerm");
    Require(sceHttpSetEpollId(connection, std::numeric_limits<int>::max(), reinterpret_cast<void*>(std::uintptr_t{0x10})) == BeforeInit, "the epoll id outlived the last sceHttpTerm");
    Require(sceHttpCacheRedirectedConnectionEnabled(connection, 1) == BeforeInit, "sceHttpCacheRedirectedConnectionEnabled works after the last sceHttpTerm");
    Require(sceHttpSetProxy(connection, 1, 0, "proxy.example", 3128) == BeforeInit, "sceHttpSetProxy works after the last sceHttpTerm");
    Require(sceHttpsEnableOptionPrivate(connection, 0x4000u) == BeforeInit && sceHttpsDisableOptionPrivate(connection, 0x4000u) == BeforeInit, "the private SSL options work after the last sceHttpTerm");
    Require(sceHttpGetNonblock(connection, nullptr) == BeforeInit, "a null output is checked before initialisation");
    Require(value == -1 && bound == nullptr, "a refused getter wrote its output");
    const int next = sceHttpInit_nid_postfix(1, 1, 0x10000);
    Require(sceHttpSetAutoRedirect(pattern, 0) == InvalidId && sceHttpGetNonblock(connection, &value) == InvalidId && sceHttpSetEpollId(connection, 1, nullptr) == InvalidId, "an object outlived the last sceHttpTerm into a new sceHttpInit");
    Require(sceHttpTerm_nid_postfix(next) == 0, "sceHttpTerm failed");
}

bool RefusesNull(int context, int* netPoolId, int* sslContextId) {
    try {
        sceHttpGetRegisteredCtxIds(context, netPoolId, sslContextId);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void CheckTermEndsContextObjects() {
    const int first = sceHttpInit_nid_postfix(1, 1, 0x10000);
    const int second = sceHttpInit_nid_postfix(1, 1, 0x10000);
    Require(first > 0 && second > 0 && first != second, "sceHttpInit failed");
    const int firstTemplate = sceHttpCreateTemplate(first, "first-agent", 2, 0);
    Require(sceHttpSetAutoRedirect(firstTemplate, 0) == 0, "sceHttpSetAutoRedirect failed");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(first, 1) == 0, "sceHttpSetDefaultAcceptEncodingGZIPEnabled failed");
    const int firstGzipTemplate = sceHttpCreateTemplate(first, "first-gzip", 2, 0);
    Require(Get(sceHttpGetAcceptEncodingGZIPEnabled, firstGzipTemplate) == 1, "first gzip template did not inherit gzip default");
    const int firstConnection = sceHttpCreateConnectionWithURL(firstTemplate, "http://example.com/", 1);
    const int firstNamedConnection = sceHttpCreateConnection(firstTemplate, "example.com", "http", 80, 1);
    const int firstRequest = sceHttpCreateRequestWithURL(firstConnection, 0, "http://example.com/a", 0);
    const int firstNamedRequest = sceHttpCreateRequest2(firstNamedConnection, "GET", "/b", 0);
    const int firstUrlRequest = sceHttpCreateRequestWithURL2(firstNamedConnection, "GET", "http://example.com/c", 0);
    const int firstPlainRequest = sceHttpCreateRequest(firstConnection, 0, "/d", 0);
    const int firstDetachedTemplate = sceHttpCreateTemplate(first, "first-detached", 2, 0);
    const int firstDetachedConnection = sceHttpCreateConnectionWithURL(firstDetachedTemplate, "http://example.com/", 1);
    const int firstDetachedRequest = sceHttpCreateRequestWithURL(firstDetachedConnection, 0, "http://example.com/detached", 0);
    Require(sceHttpDeleteTemplate(firstDetachedTemplate) == 0 && sceHttpDeleteConnection(firstDetachedConnection) == 0, "deleting detached parent objects failed");
    Require(FindHttpOptions(firstDetachedRequest).has_value(), "deleting parent removed child request before sceHttpTerm");
    const int secondTemplate = sceHttpCreateTemplate(second, "second-agent", 2, 0);
    Require(sceHttpSetNonblock(secondTemplate, 1) == 0, "sceHttpSetNonblock failed");
    const int secondConnection = sceHttpCreateConnectionWithURL(secondTemplate, "http://example.com/", 1);
    const int secondRequest = sceHttpCreateRequestWithURL(secondConnection, 0, "http://example.com/e", 0);
    const int orphanConnection = sceHttpCreateConnectionWithURL(UnknownId, "http://example.com/", 1);
    const int unknownTemplate = sceHttpCreateTemplate(UnknownId, "unknown-agent", 2, 0);
    Require(sceHttpTerm_nid_postfix(first) == 0, "sceHttpTerm failed on first context");
    int value = -1;
    HttpConnectionStat stat{};
    std::memset(&stat, 0x5A, sizeof(stat));
    const HttpConnectionStat statSentinel = stat;
    const auto firstObjects = {firstTemplate, firstGzipTemplate, firstConnection, firstNamedConnection, firstRequest, firstNamedRequest, firstUrlRequest, firstPlainRequest, firstDetachedRequest};
    for (const int id : firstObjects) {
        Require(!FindHttpOptions(id).has_value(), "an object of the terminated context kept its options");
        value = -1;
        Require(sceHttpGetAutoRedirect(id, &value) == InvalidId && value == -1, "an object of the terminated context remained valid");
        Require(sceHttpSetNonblock(id, 1) == InvalidId, "an object of the terminated context accepted option updates");
    }
    Require(sceHttpSendRequest(firstRequest, nullptr, 0) == InvalidId, "a request of the terminated context remained sendable");
    Require(sceHttpGetConnectionStat(firstConnection, &stat) == InvalidId && std::memcmp(&stat, &statSentinel, sizeof(stat)) == 0, "a connection of the terminated context stayed valid or changed output");
    Require(sceHttpDeleteTemplate(firstTemplate) == 0, "deleting a template of the terminated context failed");
    for (const int id : {secondTemplate, secondConnection, secondRequest}) {
        Require(FindHttpOptions(id).has_value(), "terminating one context removed another context's object");
        Require(Get(sceHttpGetNonblock, id) == 1 && Get(sceHttpGetAutoRedirect, id) == 1, "terminating one context altered another context's options");
    }
    Require(sceHttpSendRequest(secondRequest, nullptr, 0) == Network, "terminating one context broke another context's request");
    Require(FindHttpOptions(orphanConnection).has_value() && FindHttpOptions(unknownTemplate).has_value(), "terminating one context removed objects with no live context");
    Require(sceHttpTerm_nid_postfix(second) == 0, "sceHttpTerm failed on second context");
    for (const int id : {secondTemplate, secondConnection, secondRequest, orphanConnection, unknownTemplate}) {
        Require(!FindHttpOptions(id).has_value(), "an object outlived the last sceHttpTerm");
        value = -1;
        Require(sceHttpGetAutoRedirect(id, &value) == BeforeInit && value == -1, "an object remained reachable after the last sceHttpTerm");
    }
    const int third = sceHttpInit_nid_postfix(1, 1, 0x10000);
    Require(third > 0, "sceHttpInit failed after terminating all contexts");
    for (const int id : firstObjects) {
        value = -1;
        Require(sceHttpGetAutoRedirect(id, &value) == InvalidId && value == -1, "a terminated first-context object reappeared in a later context");
    }
    for (const int id : {secondTemplate, secondConnection, secondRequest, orphanConnection, unknownTemplate}) {
        value = -1;
        Require(sceHttpGetAutoRedirect(id, &value) == InvalidId && value == -1, "a terminated object reappeared in a later context");
    }
    Require(sceHttpTerm_nid_postfix(third) == 0, "sceHttpTerm failed on third context");
}

void CheckRegisteredCtxIds() {
    int netPoolId = -1;
    int sslContextId = -1;
    Require(sceHttpGetRegisteredCtxIds(UnknownId, &netPoolId, &sslContextId) == BeforeInit, "sceHttpGetRegisteredCtxIds answered before sceHttpInit");
    const int first = sceHttpInit_nid_postfix(3, 7, 0x10000);
    const int second = sceHttpInit_nid_postfix(5, 9, 0x20000);
    Require(sceHttpGetRegisteredCtxIds(first, &netPoolId, &sslContextId) == 0 && netPoolId == 3 && sslContextId == 7, "the ids given to the first sceHttpInit were not reported");
    Require(sceHttpGetRegisteredCtxIds(second, &netPoolId, &sslContextId) == 0 && netPoolId == 5 && sslContextId == 9, "the ids given to the second sceHttpInit were not reported");
    Require(RefusesNull(second, nullptr, &sslContextId) && RefusesNull(second, &netPoolId, nullptr), "a null output was taken");
    netPoolId = -1;
    sslContextId = -1;
    Require(sceHttpGetRegisteredCtxIds(UnknownId, &netPoolId, &sslContextId) == InvalidId, "sceHttpGetRegisteredCtxIds took an unknown id");
    Require(sceHttpTerm_nid_postfix(first) == 0, "sceHttpTerm failed");
    Require(sceHttpGetRegisteredCtxIds(first, &netPoolId, &sslContextId) == InvalidId, "a terminated context still reported its ids");
    Require(netPoolId == -1 && sslContextId == -1, "a refused query wrote its outputs");
    Require(sceHttpTerm_nid_postfix(second) == 0, "sceHttpTerm failed");
    Require(sceHttpGetRegisteredCtxIds(second, &netPoolId, &sslContextId) == BeforeInit, "sceHttpGetRegisteredCtxIds answered after the last sceHttpTerm");
}

void CheckUnobservedOptions(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    Require(sceHttpCacheRedirectedConnectionEnabled(pattern, 0) == 0 && sceHttpCacheRedirectedConnectionEnabled(request, 1) == 0, "sceHttpCacheRedirectedConnectionEnabled refused a live object");
    Require(sceHttpCacheRedirectedConnectionEnabled(UnknownId, 1) == InvalidId, "sceHttpCacheRedirectedConnectionEnabled took an unknown id");
    Require(sceHttpSetDelayBuildRequestEnabled(pattern, 1) == 0 && sceHttpSetDelayBuildRequestEnabled(request, 0) == 0, "sceHttpSetDelayBuildRequestEnabled refused a live object");
    Require(sceHttpSetDelayBuildRequestEnabled(UnknownId, 1) == InvalidId, "sceHttpSetDelayBuildRequestEnabled took an unknown id");
    for (const auto option : {sceHttpsEnableOptionPrivate, sceHttpsDisableOptionPrivate}) {
        Require(option(connection, 0x2dffu) == 0 && option(connection, 0) == 0, "a private SSL option within the mask was refused");
        Require(option(connection, 0x0100u) == 0 && option(connection, 0x2000u) == 0, "a private-only SSL flag was refused");
        Require(option(connection, 0x0200u) == InvalidValue && option(connection, 0x4000u) == InvalidValue, "an SSL flag outside the private mask was taken");
        Require(option(UnknownId, 0x0200u) == InvalidValue, "the SSL flags are not checked before the id");
        Require(option(UnknownId, 0x01u) == InvalidId, "a private SSL option took an unknown id");
    }
    for (const int id : {pattern, connection, request}) {
        Require(sceHttpSetProxy(id, 1, 0, "proxy.example", 3128) == 0, "sceHttpSetProxy refused a live object");
    }
    Require(sceHttpSetProxy(connection, 0, 0, nullptr, 0) == InvalidValue, "sceHttpSetProxy took a null host");
    Require(sceHttpSetProxy(UnknownId, 0, 0, nullptr, 0) == InvalidValue, "the proxy host is not checked before the id");
    Require(sceHttpSetProxy(UnknownId, 1, 1, "proxy.example", 8080) == InvalidId, "sceHttpSetProxy took an unknown id");
    Require(sceHttpAbortRequestForce(request) == 0, "sceHttpAbortRequestForce failed on a live request");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpSetDelayBuildRequestEnabled(request, 1) == InvalidId, "a deleted request still accepted delay build request");
}

void CheckUnsentRequest(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    int status = -1;
    int result = -1;
    std::uint64_t length = 7;
    char* headers = nullptr;
    std::size_t headerSize = 7;
    char data[8]{};
    for (int pass = 0; pass < 2; ++pass) {
        Require(sceHttpGetStatusCode(request, &status) == BeforeSend && status == -1, "sceHttpGetStatusCode did not answer BEFORE_SEND for an unsent request");
        Require(sceHttpGetResponseContentLength(request, &result, &length) == BeforeSend && result == -1 && length == 7, "sceHttpGetResponseContentLength did not answer BEFORE_SEND for an unsent request");
        Require(sceHttpGetAllResponseHeaders(request, &headers, &headerSize) == BeforeSend && headers == nullptr && headerSize == 7, "sceHttpGetAllResponseHeaders did not answer BEFORE_SEND for an unsent request");
        Require(sceHttpReadData(request, data, sizeof(data)) == BeforeSend && data[0] == 0, "sceHttpReadData did not answer BEFORE_SEND for an unsent request");
        Require(sceHttpAbortRequest(request) == 0, "sceHttpAbortRequest refused a live request");
    }
    for (const int id : {pattern, connection, context, UnknownId}) {
        Require(sceHttpGetStatusCode(id, &status) == InvalidId && sceHttpGetResponseContentLength(id, &result, &length) == InvalidId, "a response reader took an id that is not a request");
        Require(sceHttpGetAllResponseHeaders(id, &headers, &headerSize) == InvalidId && sceHttpReadData(id, data, sizeof(data)) == InvalidId, "a response reader took an id that is not a request");
        Require(sceHttpAbortRequest(id) == InvalidId && sceHttpSetRequestContentLength(id, 1) == InvalidId, "a request call took an id that is not a request");
        Require(sceHttpAddQuery(id, "a=b") == InvalidId && sceHttpSendRequest(id, nullptr, 0) == InvalidId, "a request call took an id that is not a request");
    }
    Require(sceHttpGetStatusCode(UnknownId, nullptr) == InvalidValue && sceHttpReadData(UnknownId, nullptr, 1) == InvalidValue, "an output is not checked before the id");
    Require(sceHttpGetResponseContentLength(UnknownId, &result, nullptr) == InvalidValue && sceHttpGetResponseContentLength(UnknownId, nullptr, &length) == InvalidValue, "an output is not checked before the id");
    Require(sceHttpGetAllResponseHeaders(UnknownId, nullptr, &headerSize) == InvalidValue && sceHttpGetAllResponseHeaders(UnknownId, &headers, nullptr) == InvalidValue, "an output is not checked before the id");
    Require(sceHttpSetRequestContentLength(request, 0) == 0 && sceHttpSetRequestContentLength(request, std::numeric_limits<std::uint64_t>::max()) == 0, "sceHttpSetRequestContentLength refused an unsent request");
    Require(sceHttpAddQuery(request, "a=b") == 0 && sceHttpAddQuery(request, nullptr) == InvalidValue, "sceHttpAddQuery did not check its query");
    Require(sceHttpSendRequest(request, nullptr, 0) == Network && sceHttpSendRequest(request, "a", 1) == Network, "sceHttpSendRequest did not answer ERROR_NETWORK for a live request");
    Require(sceHttpGetStatusCode(request, &status) == BeforeSend, "a failed send changed the request");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpGetStatusCode(request, &status) == InvalidId && sceHttpAbortRequest(request) == InvalidId, "a deleted request still answered");
    Require(sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
}

int CountHeaders(int id, const std::string& name, const char* value) {
    const auto options = FindHttpOptions(id);
    Require(options.has_value(), "a live object has no options");
    return static_cast<int>(std::count_if(options->headers.begin(), options->headers.end(), [&name, value](const auto& header) {
        return header.first == name && (value == nullptr || header.second == value);
    }));
}

void CheckRequestHeaders(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(CountHeaders(pattern, "User-Agent", "anyps5-test") == 1, "a template did not keep its User-Agent header");
    Require(sceHttpRemoveRequestHeader(pattern, "user-agent") == 0 && sceHttpRemoveRequestHeader(pattern, "User-Agent") == NotFound, "the User-Agent header was not removed once");
    Require(sceHttpAddRequestHeader(pattern, "X-Test", "one", 1) == 0 && sceHttpAddRequestHeader(pattern, "x-test", "two", 1) == 0, "sceHttpAddRequestHeader did not add to a template");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    Require(CountHeaders(connection, "X-Test", "one") == 1 && CountHeaders(connection, "x-test", "two") == 1, "a connection did not copy its template's headers");
    Require(sceHttpRemoveRequestHeader(connection, "X-TEST") == 0 && sceHttpRemoveRequestHeader(connection, "X-Test") == NotFound, "one removal did not drop every header of that name");
    Require(sceHttpRemoveRequestHeader(pattern, "X-Test") == 0, "removing a connection's header changed its template");
    Require(sceHttpAddRequestHeader(connection, "X-Mode", "a", 1) == 0 && sceHttpAddRequestHeader(connection, "X-Mode", "b", 1) == 0, "sceHttpAddRequestHeader did not add to a connection");
    Require(sceHttpAddRequestHeader(connection, "x-mode", "c", 0) == 0 && CountHeaders(connection, "X-Mode", nullptr) == 0 && CountHeaders(connection, "x-mode", "c") == 1, "an overwrite did not replace every header of that name");
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    Require(CountHeaders(request, "x-mode", "c") == 1 && sceHttpRemoveRequestHeader(request, "X-MODE") == 0 && CountHeaders(connection, "x-mode", "c") == 1, "a request did not keep its own copy of its connection's headers");
    Require(sceHttpAddRequestHeader(request, "X-Mode", "d", 2) == InvalidValue && sceHttpAddRequestHeader(UnknownId, "X-Mode", "d", 2) == InvalidValue, "a mode above 1 was taken or checked after the id");
    Require(sceHttpAddRequestHeader(UnknownId, "X-Mode", "d", 0) == InvalidId && sceHttpAddRequestHeader(UnknownId, nullptr, nullptr, 1) == InvalidId && sceHttpAddRequestHeader(context, "X", "y", 1) == InvalidId, "sceHttpAddRequestHeader took an unknown id");
    Require(sceHttpAddRequestHeader(request, nullptr, "d", 1) == InvalidValue && sceHttpAddRequestHeader(request, "X-Null", nullptr, 1) == InvalidValue, "a null name or value was taken");
    Require(sceHttpAddRequestHeader(connection, "X-Mode", nullptr, 0) == InvalidValue && sceHttpRemoveRequestHeader(connection, "X-Mode") == NotFound, "an overwrite with no value kept the old header");
    Require(sceHttpRemoveRequestHeader(UnknownId, nullptr) == NotFound && sceHttpRemoveRequestHeader(UnknownId, "X") == InvalidId && sceHttpRemoveRequestHeader(context, "X") == InvalidId, "sceHttpRemoveRequestHeader checked its arguments in another order");
    const std::string longName(0x1000, 'n');
    const std::string longValue(0x10000, 'v');
    Require(sceHttpAddRequestHeader(request, longName.c_str(), longValue.c_str(), 1) == 0 && CountHeaders(request, longName.substr(0, 0xfff), longValue.substr(0, 0xffff).c_str()) == 1, "a long header was not cut to the module's limits");
    Require(sceHttpRemoveRequestHeader(request, longName.c_str()) == 0, "a long name did not match its stored prefix");
    const int longAgentTemplate = sceHttpCreateTemplate(context, longValue.c_str(), 2, 0);
    Require(CountHeaders(longAgentTemplate, "User-Agent", longValue.substr(0, 0xffff).c_str()) == 1, "the initial User-Agent exceeded the header value limit");
    Require(sceHttpDeleteTemplate(longAgentTemplate) == 0, "delete failed");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpAddRequestHeader(request, "X", "y", 1) == InvalidId && sceHttpRemoveRequestHeader(pattern, "X") == InvalidId, "a deleted object still took a header");
}

void CheckSetterArguments(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    for (const int id : {pattern, connection, request}) {
        for (const auto setter : {sceHttpSetConnectTimeOut, sceHttpSetSendTimeOut, sceHttpSetRecvTimeOut}) {
            Require(setter(id, 1) == 0 && setter(id, std::numeric_limits<std::uint32_t>::max()) == 0, "a timeout refused a live object");
            Require(setter(id, 0) == InvalidValue, "a timeout of 0 was taken");
        }
        SetSdkVersion(0x016FFFFFu);
        Require(sceHttpSetResolveTimeOut(id, 1) == 0 && sceHttpSetResolveTimeOut(id, 0) == InvalidValue, "an old title's resolve timeout was checked against one second");
        SetSdkVersion(0x01700000u);
        Require(sceHttpSetResolveTimeOut(id, 999999) == InvalidValue && sceHttpSetResolveTimeOut(id, 1000000) == 0, "a resolve timeout under one second was taken");
        Require(sceHttpSetResolveRetry(id, 1) == 0 && sceHttpSetResolveRetry(id, 0) == InvalidValue && sceHttpSetResolveRetry(id, -1) == InvalidValue, "sceHttpSetResolveRetry took 0 or a negative count");
        Require(sceHttpSetRecvBlockSize(id, 0) == 0 && sceHttpSetResponseHeaderMaxSize(id, 0) == 0 && sceHttpSetResponseHeaderMaxSize(id, std::numeric_limits<std::uint64_t>::max()) == 0, "a size setting refused a live object");
        Require(sceHttpSetRedirectCallback(id, nullptr, nullptr) == 0 && sceHttpSetCookieRecvCallback(id, nullptr, nullptr) == 0, "a callback setter refused a live object");
        Require(sceHttpSetCookieSendCallback(id, nullptr, nullptr) == 0 && sceHttpSetAuthInfoCallback(id, nullptr, nullptr) == 0, "a callback setter refused a live object");
        SetSdkVersion(0x02FFFFFFu);
        Require(sceHttpSetChunkedTransferEnabled(id, 2) == 0 && sceHttpSetChunkedTransferEnabled(id, -1) == 0, "an old title's chunked transfer value was checked");
        SetSdkVersion(0x03000000u);
        Require(sceHttpSetChunkedTransferEnabled(id, 0) == 0 && sceHttpSetChunkedTransferEnabled(id, 1) == 0, "sceHttpSetChunkedTransferEnabled refused 0 or 1");
        Require(sceHttpSetChunkedTransferEnabled(id, 2) == InvalidValue && sceHttpSetChunkedTransferEnabled(id, -1) == InvalidValue, "sceHttpSetChunkedTransferEnabled took a value above 1");
        Require(sceHttpsEnableOption(id, 0x20ffu) == 0 && sceHttpsEnableOption(id, 0x0100u) == InvalidValue && sceHttpsEnableOption(id, 0x4000u) == InvalidValue, "sceHttpsEnableOption did not keep to its flag mask");
        Require(sceHttpsDisableOption(id, 0x20dau) == 0 && sceHttpsDisableOption(id, 0x0200u) == InvalidValue, "sceHttpsDisableOption did not keep to its flag mask");
        for (const std::uint32_t verify : {0x01u, 0x04u, 0x20u, 0x25u}) Require(sceHttpsDisableOption(id, verify) == 0, "disabling a verification flag refused a live object");
    }
    for (const int id : {UnknownId, context}) {
        for (const auto setter : {sceHttpSetConnectTimeOut, sceHttpSetSendTimeOut, sceHttpSetRecvTimeOut}) Require(setter(id, 0) == InvalidId, "a timeout checked its value before the id");
        Require(sceHttpSetResolveTimeOut(id, 1000000) == InvalidId && sceHttpSetResolveTimeOut(id, 0) == InvalidValue, "sceHttpSetResolveTimeOut checked in another order");
        Require(sceHttpSetResolveRetry(id, 0) == InvalidId && sceHttpSetResolveRetry(id, -1) == InvalidValue, "sceHttpSetResolveRetry checked in another order");
        Require(sceHttpSetRecvBlockSize(id, 1) == InvalidId && sceHttpSetResponseHeaderMaxSize(id, 1) == InvalidId, "a size setting took an unknown id");
        Require(sceHttpSetRedirectCallback(id, nullptr, nullptr) == InvalidId && sceHttpSetCookieRecvCallback(id, nullptr, nullptr) == InvalidId, "a callback setter took an unknown id");
        Require(sceHttpSetCookieSendCallback(id, nullptr, nullptr) == InvalidId && sceHttpSetAuthInfoCallback(id, nullptr, nullptr) == InvalidId, "a callback setter took an unknown id");
        Require(sceHttpSetChunkedTransferEnabled(id, 1) == InvalidId && sceHttpSetChunkedTransferEnabled(id, 2) == InvalidValue, "sceHttpSetChunkedTransferEnabled checked in another order");
        Require(sceHttpsEnableOption(id, 0x01u) == InvalidId && sceHttpsEnableOption(id, 0x0100u) == InvalidValue && sceHttpsDisableOption(id, 0x02u) == InvalidId, "an SSL option checked in another order");
        Require(sceHttpsDisableOption(id, 0x25u) == InvalidId, "disabling a verification flag took an unknown id");
        Require(sceHttpsSetSslCallback(id, nullptr, nullptr) == InvalidId && sceHttpsSetSslVersion(id, 0) == InvalidId && sceHttpsSetMinSslVersion(id, 0) == InvalidId, "an SSL setter took an unknown id");
    }
    for (const int id : {pattern, connection}) {
        Require(sceHttpsSetSslCallback(id, nullptr, nullptr) == 0 && sceHttpsSetSslVersion(id, 3) == 0 && sceHttpsSetMinSslVersion(id, 0x303u) == 0, "an SSL setter refused a template or connection");
    }
    Require(sceHttpsSetSslCallback(request, nullptr, nullptr) == InvalidId, "sceHttpsSetSslCallback took a request");
    SetSdkVersion(0x01FFFFFFu);
    Require(sceHttpsSetSslVersion(request, 3) == 0 && sceHttpsSetMinSslVersion(request, 0x303u) == 0, "an old title could not set a request's SSL version");
    SetSdkVersion(0x02000000u);
    Require(sceHttpsSetSslVersion(request, 3) == InvalidId && sceHttpsSetMinSslVersion(request, 0x303u) == InvalidId, "a newer title set a request's SSL version");
    Require(sceHttpRedirectCacheFlush(context) == 0, "sceHttpRedirectCacheFlush refused a live context");
    for (const int id : {pattern, UnknownId}) {
        Require(sceHttpRedirectCacheFlush(id) == InvalidId && sceHttpsLoadCert(id, 0, nullptr, nullptr, nullptr) == InvalidId && sceHttpsUnloadCert(id) == InvalidId, "a context call took an id that is not a context");
    }
    Require(sceHttpsLoadCert(context, 0, nullptr, nullptr, nullptr) == 0 && sceHttpsUnloadCert(context) == 0, "a certificate call refused a live context");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpSetConnectTimeOut(request, 1) == InvalidId && sceHttpsSetSslCallback(connection, nullptr, nullptr) == InvalidId, "a deleted object still took a setting");
}

void CheckProxy(int context) {
    const int pattern = sceHttpCreateTemplate(context, "anyps5-test", 2, 0);
    Require(sceHttpSetProxy(pattern, 1, 2, "proxy.example", 3128) == 0, "sceHttpSetProxy failed on a template");
    const auto stored = FindHttpOptions(pattern);
    Require(stored && stored->proxyHttpConf == 1 && stored->proxyWlanConf == 2 && stored->proxyPort == 3128 && stored->proxyHost == "proxy.example", "sceHttpSetProxy did not store the proxy settings");
    const int connection = sceHttpCreateConnectionWithURL(pattern, "http://example.com/", 1);
    const auto inherited = FindHttpOptions(connection);
    Require(inherited && inherited->proxyHttpConf == 1 && inherited->proxyWlanConf == 2 && inherited->proxyPort == 3128 && inherited->proxyHost == "proxy.example", "a connection did not inherit its template's proxy");
    Require(sceHttpSetProxy(connection, 0, 0, "other.proxy", 8080) == 0, "sceHttpSetProxy failed on a connection");
    const auto updated = FindHttpOptions(connection);
    Require(updated && updated->proxyHttpConf == 0 && updated->proxyWlanConf == 0 && updated->proxyPort == 8080 && updated->proxyHost == "other.proxy", "sceHttpSetProxy did not update a connection's proxy");
    Require(FindHttpOptions(pattern)->proxyHost == "proxy.example", "setting a connection changed its template's proxy");
    const int request = sceHttpCreateRequestWithURL(connection, 0, "http://example.com/a", 0);
    const auto requestProxy = FindHttpOptions(request);
    Require(requestProxy && requestProxy->proxyHost == "other.proxy" && requestProxy->proxyPort == 8080, "a request did not inherit its connection's proxy");
    Require(sceHttpSetProxy(request, 3, 0, "request.proxy", 9000) == 0, "sceHttpSetProxy failed on a request");
    Require(FindHttpOptions(request)->proxyHttpConf == 3 && FindHttpOptions(connection)->proxyHttpConf == 0, "setting a request changed its connection's proxy");
    Require(sceHttpDeleteRequest(request) == 0 && sceHttpDeleteConnection(connection) == 0 && sceHttpDeleteTemplate(pattern) == 0, "delete failed");
    Require(sceHttpSetProxy(request, 1, 0, "gone.proxy", 1) == InvalidId, "a deleted request still stored a proxy");
}

}

int main() {
    Require(sceHttpSetDelayBuildRequestEnabled(UnknownId, 1) == BeforeInit, "delay build request was taken before sceHttpInit");
    const int context = sceHttpInit_nid_postfix(1, 1, 0x10000);
    Require(context > 0, "sceHttpInit failed");
    CheckAutoRedirect(context);
    CheckAuthEnabled(context);
    CheckCookieEnabled(context);
    CheckNonblock(context);
    CheckNamedChildren(context);
    CheckAcceptEncodingGzip(context);
    CheckEpoll(context);
    CheckUnobservedOptions(context);
    CheckProxy(context);
    CheckOfflineSetters(context);
    CheckUnsentRequest(context);
    CheckRequestHeaders(context);
    CheckSetterArguments(context);
    Require(sceHttpTerm_nid_postfix(context) == 0, "sceHttpTerm failed");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(context, 1) == BeforeInit, "a gzip default was taken before sceHttpInit");
    CheckTermEndsOptions();
    CheckTermEndsContextObjects();
    CheckRegisteredCtxIds();
    CheckOfflineSettersBeforeInit();
    std::puts("HTTP option tests passed");
    return 0;
}
