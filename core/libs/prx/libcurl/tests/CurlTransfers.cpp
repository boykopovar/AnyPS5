#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/SslCertificateFixture.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <source_location>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
using Socket = SOCKET;
static void CloseSocket(Socket socket) {
    closesocket(socket);
}
#else
using Socket = int;
static void CloseSocket(Socket socket) {
    close(socket);
}
#endif

#ifdef _WIN32
extern "C" int CurlHostNonblock_nid_no_patch(curl_socket_t socket, int nonblocking);
extern "C" int CurlSocketNonblock_nid_no_patch(curl_socket_t socket, int nonblocking) {
    return CurlHostNonblock_nid_no_patch(socket, nonblocking);
}
struct addrinfo;
struct Curl_addrinfo;
extern "C" int CurlHostGetaddrinfoEx_nid_no_patch(const char* node, const char* service, const addrinfo* hints, Curl_addrinfo** result);
extern "C" int CurlGetaddrinfoEx_nid_no_patch(const char* node, const char* service, const addrinfo* hints, Curl_addrinfo** result) {
    return CurlHostGetaddrinfoEx_nid_no_patch(node, service, hints, result);
}
extern "C" CURLcode Curl_getformdata(CURL* easy, curl_mimepart* form, curl_httppost* post, curl_read_callback read);
extern "C" CURLcode CurlFormData_nid_no_patch(CURL* easy, curl_mimepart* form, curl_httppost* post, curl_read_callback read) {
    return Curl_getformdata(easy, form, post, read);
}
extern "C" CURLcode CurlFormFile_nid_no_patch(curl_mimepart* part, const char* filename) {
    return ::curl_mime_filedata(part, filename);
}
#endif

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "failure at %u\n", location.line());
        std::exit(1);
    }
}

static size_t APS5_VABI Write(char* buffer, size_t size, size_t count, void* opaque) {
    static_cast<std::string*>(opaque)->append(buffer, size * count);
    return size * count;
}

struct Input {
    std::string bytes;
    size_t position = 0;
};

static size_t APS5_VABI Read(char* buffer, size_t size, size_t count, void* opaque) {
    auto* input = static_cast<Input*>(opaque);
    auto length = std::min(size * count, input->bytes.size() - input->position);
    std::memcpy(buffer, input->bytes.data() + input->position, length);
    input->position += length;
    return length;
}

static int APS5_VABI Abort(void* opaque, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    ++*static_cast<int*>(opaque);
    return 1;
}

static int APS5_VABI Timer(CURLM*, int64_t timeout, void* opaque) {
    Require(timeout >= -1);
    ++*static_cast<int*>(opaque);
    return 0;
}

static std::string StreamBytes(std::FILE* stream) {
    std::fflush(stream);
    std::rewind(stream);
    std::string result;
    char buffer[256];
    while (auto count = std::fread(buffer, 1, sizeof(buffer), stream)) result.append(buffer, count);
    return result;
}

static std::string FileUrl(const std::filesystem::path& path) {
    auto text = path.generic_string();
    return "file://" + text;
}

struct Hsts {
    int reads = 0;
    int writes = 0;
    bool served = false;
    std::string written;
};

static CURLSTScode APS5_VABI HstsRead(CURL*, curl_hstsentry* entry, void* opaque) {
    auto* hsts = static_cast<Hsts*>(opaque);
    ++hsts->reads;
    if (hsts->served) return CURLSTS_DONE;
    hsts->served = true;
    std::strcpy(entry->name, "hsts.example");
    std::strcpy(entry->expire, "20991231 23:59:59");
    return CURLSTS_OK;
}

static CURLSTScode APS5_VABI HstsWrite(CURL*, curl_hstsentry* entry, curl_index*, void* opaque) {
    auto* hsts = static_cast<Hsts*>(opaque);
    ++hsts->writes;
    hsts->written = entry->name;
    return CURLSTS_OK;
}

static void TestHstsThroughDuplicates(const std::string& url) {
    Hsts hsts;
    std::string output;
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTS_CTRL, int64_t{CURLHSTS_ENABLE}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSREADFUNCTION, HstsRead) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSREADDATA, &hsts) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSWRITEFUNCTION, HstsWrite) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSWRITEDATA, &hsts) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK && !output.empty());
    Require(hsts.reads == 2);
    for (int round = 0; round < 3; ++round) {
        hsts.served = false;
        const int reads = hsts.reads;
        const int writes = hsts.writes;
        auto* duplicate = curl_easy_duphandle_nid_postfix(easy);
        Require(duplicate);
        Require(hsts.reads == reads + 2);
        hsts.written.clear();
        curl_easy_cleanup_nid_postfix(duplicate);
        Require(hsts.writes == writes + 1 && hsts.written == "hsts.example");
    }
    output.clear();
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK && !output.empty());
    const int writes = hsts.writes;
    hsts.written.clear();
    curl_easy_cleanup_nid_postfix(easy);
    Require(hsts.writes == writes + 1 && hsts.written == "hsts.example");
}

class Server {
public:
    unsigned short port = 0;

    explicit Server(std::string reply = "HTTP/1.0 200 OK\r\nContent-Length: 0\r\n\r\n") : response(std::move(reply)) {
        Require(listener != static_cast<Socket>(-1));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        Require(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        Require(listen(listener, 1) == 0);
        socklen_t length = sizeof(address);
        Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
        thread = std::thread([this] { Serve(); });
    }

    ~Server() {
        Request();
        CloseSocket(listener);
    }

    const std::string& Request() {
        if (thread.joinable()) thread.join();
        return request;
    }

private:
    Socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    std::string request;
    std::string response;
    std::thread thread;

    void Serve() {
        fd_set readable;
        FD_ZERO(&readable);
#ifdef _WIN32
        constexpr int descriptorCount = 0;
#else
        Require(listener < FD_SETSIZE);
        const int descriptorCount = listener + 1;
#endif
        FD_SET(listener, &readable);
        timeval acceptTimeout{5, 0};
        if (select(descriptorCount, &readable, nullptr, nullptr, &acceptTimeout) <= 0) return;
        const Socket client = accept(listener, nullptr, nullptr);
        if (client == static_cast<Socket>(-1)) return;
#ifdef _WIN32
        const DWORD timeout = 5000;
        Require(setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0);
#else
        const timeval timeout{5, 0};
        Require(setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
#ifdef SO_NOSIGPIPE
        const int noSigPipe = 1;
        Require(setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe)) == 0);
#endif
#endif
        char buffer[4096];
        std::size_t headerEnd = std::string::npos;
        std::size_t total = 0;
        while (true) {
            if (headerEnd == std::string::npos) {
                headerEnd = request.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    std::string headers = request.substr(0, headerEnd);
                    std::transform(headers.begin(), headers.end(), headers.begin(), [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
                    const auto field = headers.find("content-length:");
                    total = headerEnd + 4 + (field == std::string::npos ? 0 : std::strtoul(headers.c_str() + field + 15, nullptr, 10));
                }
            }
            if (headerEnd != std::string::npos && request.size() >= total) {
#ifdef MSG_NOSIGNAL
                send(client, response.data(), static_cast<int>(response.size()), MSG_NOSIGNAL);
#else
                send(client, response.data(), static_cast<int>(response.size()), 0);
#endif
                break;
            }
            const auto received = recv(client, buffer, sizeof(buffer), 0);
            if (received <= 0) break;
            request.append(buffer, static_cast<std::size_t>(received));
        }
        CloseSocket(client);
    }
};

struct Base64MimeCase {
    const char* name;
    const char* filename;
    std::string rawBytes;
};

static std::string LowercaseAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    return text;
}

static std::vector<std::string> SplitLinesCrlf(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t position = 0;
    while (true) {
        const std::size_t next = text.find("\r\n", position);
        const std::string line = next == std::string::npos ? text.substr(position) : text.substr(position, next - position);
        Require(line.find('\r') == std::string::npos);
        Require(line.find('\n') == std::string::npos);
        lines.push_back(line);
        if (next == std::string::npos) break;
        position = next + 2;
    }
    return lines;
}

static bool HasExactHeader(const std::vector<std::string>& lines, const std::string& expected) {
    const std::string needle = LowercaseAscii(expected);
    for (const auto& line : lines) {
        if (LowercaseAscii(line) == needle) return true;
    }
    return false;
}

static std::string ExtractMultipartBoundary(const std::string& httpHeaders) {
    for (const auto& line : SplitLinesCrlf(httpHeaders)) {
        const std::string lower = LowercaseAscii(line);
        if (!lower.starts_with("content-type:")) continue;
        Require(lower.find("multipart/form-data") != std::string::npos);
        const std::size_t marker = lower.find("boundary=");
        Require(marker != std::string::npos);
        std::size_t start = marker + 9;
        std::size_t end = line.find(';', start);
        if (end == std::string::npos) end = line.size();
        while (start < end && (line[start] == ' ' || line[start] == '\t')) ++start;
        while (end > start && (line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
        if (end - start >= 2 && line[start] == '"' && line[end - 1] == '"') {
            ++start;
            --end;
        }
        const std::string boundary = line.substr(start, end - start);
        Require(!boundary.empty());
        return boundary;
    }
    Require(false);
    return {};
}

static std::vector<std::string> SplitMultipartParts(const std::string& httpBody, const std::string& boundary) {
    const std::string open = "--" + boundary + "\r\n";
    const std::string close = "\r\n--" + boundary + "--\r\n";
    const std::string separator = "\r\n--" + boundary + "\r\n";
    Require(httpBody.starts_with(open));
    Require(httpBody.ends_with(close));
    Require(httpBody.size() >= open.size() + close.size());
    const std::string inner = httpBody.substr(open.size(), httpBody.size() - open.size() - close.size());
    std::vector<std::string> parts;
    std::size_t position = 0;
    while (true) {
        const std::size_t next = inner.find(separator, position);
        if (next == std::string::npos) {
            parts.push_back(inner.substr(position));
            break;
        }
        parts.push_back(inner.substr(position, next - position));
        position = next + separator.size();
    }
    return parts;
}

static void WriteGuestFile(const std::string& path, const std::string& text) {
    auto* file = fopen_nid_postfix(path.c_str(), "wb");
    Require(file != nullptr);
    Require(fwrite_nid_postfix(text.data(), 1, text.size(), file) == text.size());
    Require(fclose_nid_postfix(file) == 0);
}

static std::string ReadGuestFile(const std::string& path) {
    auto* file = fopen_nid_postfix(path.c_str(), "rb");
    if (file == nullptr) return {};
    std::string text;
    char buffer[256];
    while (const auto count = fread_nid_postfix(buffer, 1, sizeof(buffer), file)) text.append(buffer, count);
    Require(fclose_nid_postfix(file) == 0);
    return text;
}

static void TestLongOptionsPastInt32(const std::string& url, const std::string& content) {
    constexpr std::int64_t allBits = 0xffffffff;
    constexpr std::int64_t past32Bits = std::int64_t{1} << 32;
    std::string body;
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &body) == CURLE_OK);

    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_PROTOCOLS, allBits & ~std::int64_t{CURLPROTO_FILE}) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_UNSUPPORTED_PROTOCOL);
    for (const auto option : {CURLOPT_PROTOCOLS, CURLOPT_REDIR_PROTOCOLS, CURLOPT_MAXREDIRS, CURLOPT_DNS_CACHE_TIMEOUT,
                              CURLOPT_MAXCONNECTS, CURLOPT_LOW_SPEED_TIME, CURLOPT_ADDRESS_SCOPE}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, allBits) == CURLE_OK);
    }
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK && body == content);

    for (const auto option : {CURLOPT_HTTPAUTH, CURLOPT_PROXYAUTH}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, std::int64_t{CURLAUTH_ONLY | CURLAUTH_BASIC}) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, option, std::int64_t{CURLAUTH_ONLY}) == CURLE_NOT_BUILT_IN);
    }
    for (const auto option : {CURLOPT_ADDRESS_SCOPE, CURLOPT_TIMEOUT, CURLOPT_PORT}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, past32Bits) == CURLE_BAD_FUNCTION_ARGUMENT);
    }

    body.clear();
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMECONDITION, std::int64_t{CURL_TIMECOND_IFMODSINCE}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEVALUE, past32Bits) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK && body.empty());

    for (const auto option : {CURLOPT_INFILESIZE, CURLOPT_MAXFILESIZE, CURLOPT_POSTFIELDSIZE, CURLOPT_RESUME_FROM, CURLOPT_MAXREDIRS}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, -past32Bits) == CURLE_BAD_FUNCTION_ARGUMENT);
        Require(curl_easy_setopt_nid_postfix(easy, option, past32Bits) == CURLE_OK);
    }
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_BAD_DOWNLOAD_RESUME && body.empty());
    curl_easy_cleanup_nid_postfix(easy);

    auto* multi = curl_multi_init_nid_postfix();
    Require(multi != nullptr);
    for (const auto option : {CURLMOPT_MAXCONNECTS, CURLMOPT_MAX_TOTAL_CONNECTIONS, CURLMOPT_MAX_CONCURRENT_STREAMS, CURLMOPT_PIPELINING}) {
        Require(curl_multi_setopt_nid_postfix(multi, option, allBits) == CURLM_OK);
    }
    Require(curl_multi_cleanup_nid_postfix(multi) == CURLM_OK);
}

static std::string RedirectedRequest(std::int64_t postRedirects) {
    Server target;
    Server redirector("HTTP/1.0 301 Moved Permanently\r\nLocation: http://127.0.0.1:" + std::to_string(target.port) + "/\r\nContent-Length: 0\r\n\r\n");
    const std::string url = "http://127.0.0.1:" + std::to_string(redirector.port) + "/";
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, std::int64_t{CURL_HTTP_VERSION_1_0}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, std::int64_t{10}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_FOLLOWLOCATION, std::int64_t{1}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_POSTREDIR, postRedirects) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COPYPOSTFIELDS, "guest") == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    curl_easy_cleanup_nid_postfix(easy);
    Require(redirector.Request().starts_with("POST / "));
    return target.Request();
}

static void TestFileTimePastInt32() {
    Server server("HTTP/1.0 200 OK\r\nLast-Modified: Tue, 19 Jan 2038 03:14:08 GMT\r\nContent-Length: 0\r\n\r\n");
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    std::int64_t fileTime = 0;
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_FILETIME, &fileTime) == CURLE_OK && fileTime == -1);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, std::int64_t{CURL_HTTP_VERSION_1_0}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_FILETIME, std::int64_t{1}) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    curl_off_t wideTime = 0;
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_FILETIME_T, &wideTime) == CURLE_OK && wideTime == 2147483648LL);
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_FILETIME, &fileTime) == CURLE_OK && fileTime == wideTime);
    curl_easy_cleanup_nid_postfix(easy);
}

static void TestMaskOptionsPastInt32(const std::string& url) {
    constexpr std::int64_t allBits = 0xffffffff;
    constexpr std::int64_t past32Bits = std::int64_t{1} << 32;
    for (const std::int64_t high : {allBits & ~std::int64_t{CURL_REDIR_POST_ALL}, past32Bits}) {
        Require(RedirectedRequest(high | CURL_REDIR_POST_302 | CURL_REDIR_POST_303).starts_with("GET / "));
        Require(RedirectedRequest(high | CURL_REDIR_POST_301).starts_with("POST / "));
    }

    for (const bool enabled : {false, true}) {
        Hsts hsts;
        std::string output;
        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &output) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSREADFUNCTION, HstsRead) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTSREADDATA, &hsts) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTS_CTRL, std::int64_t{CURLHSTS_ENABLE}) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HSTS_CTRL, enabled ? allBits : allBits & ~std::int64_t{CURLHSTS_ENABLE}) == CURLE_OK);
        Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK && !output.empty());
        Require((hsts.reads != 0) == enabled);
        curl_easy_cleanup_nid_postfix(easy);
    }

    const std::string cache = "/anyps5-curl-altsvc-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    for (const std::int64_t mask : {allBits, allBits & ~std::int64_t{CURLALTSVC_READONLYFILE}, past32Bits}) {
        const bool readOnly = (mask & CURLALTSVC_READONLYFILE) != 0;
        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_ALTSVC, cache.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_ALTSVC_CTRL, std::int64_t{CURLALTSVC_READONLYFILE}) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_ALTSVC_CTRL, mask) == CURLE_OK);
        curl_easy_cleanup_nid_postfix(easy);
        Require(ReadGuestFile(cache).empty() == readOnly);
        if (!readOnly) Require(remove_nid_postfix(cache.c_str()) == 0);
    }

    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    for (const auto option : {CURLOPT_SSLVERSION, CURLOPT_PROXY_SSLVERSION}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, past32Bits | CURL_SSLVERSION_TLSv1_2) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, option, allBits & ~std::int64_t{0xffff} | CURL_SSLVERSION_TLSv1_2) == CURLE_BAD_FUNCTION_ARGUMENT);
    }
    for (const auto option : {CURLOPT_HTTPAUTH, CURLOPT_PROXYAUTH}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, past32Bits) == CURLE_NOT_BUILT_IN);
        Require(curl_easy_setopt_nid_postfix(easy, option, past32Bits | CURLAUTH_BASIC) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, option, std::int64_t{CURLAUTH_NONE}) == CURLE_OK);
    }
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_ALTSVC_CTRL, std::int64_t{0}) == CURLE_BAD_FUNCTION_ARGUMENT);
    for (const auto option : {CURLOPT_POSTREDIR, CURLOPT_GSSAPI_DELEGATION}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, -past32Bits) == CURLE_BAD_FUNCTION_ARGUMENT);
    }
    for (const auto option : {CURLOPT_HEADEROPT, CURLOPT_MIME_OPTIONS, CURLOPT_SSL_OPTIONS, CURLOPT_PROXY_SSL_OPTIONS,
                              CURLOPT_SSL_VERIFYHOST, CURLOPT_PROXY_SSL_VERIFYHOST, CURLOPT_DOH_SSL_VERIFYHOST}) {
        Require(curl_easy_setopt_nid_postfix(easy, option, allBits) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, option, -past32Bits) == CURLE_OK);
    }
    curl_easy_cleanup_nid_postfix(easy);
}

static std::string UniqueSuffix() {
    return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

static bool Recorded(const std::string& guestPath) {
    const auto paths = WrittenPaths_nid_no_patch();
    return std::find(paths.begin(), paths.end(), ResolvePath_nid_no_patch(guestPath.c_str()).lexically_normal()) != paths.end();
}

static void RemoveAndForget(const std::string& guestPath) {
    Require(remove_nid_postfix(guestPath.c_str()) == 0);
    SyncWrittenPaths_nid_no_patch();
    Require(!Recorded(guestPath));
}

static CURLcode PerformTlsWithFiles(const std::vector<std::pair<CURLoption, std::string>>& files) {
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Server server;
    const std::string url = "https://127.0.0.1:" + std::to_string(server.port) + "/";
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    for (const auto& [option, file] : files) Require(curl_easy_setopt_nid_postfix(easy, option, file.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT_MS, static_cast<std::int64_t>(500)) == CURLE_OK);
    const auto result = static_cast<CURLcode>(curl_easy_perform_nid_postfix(easy));
    curl_easy_cleanup_nid_postfix(easy);
    return result;
}

static void TestGuestFileOptions(const std::string& prefix) {
    const std::string directory = prefix + UniqueSuffix();
    Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
    const std::string cookies = directory + "/cookies.txt";
    const std::string netrc = directory + "/netrc";
    const std::string jar = directory + "/jar.txt";
    const std::string ca = directory + "/ca.pem";
    const std::string certificate = directory + "/client.pem";
    const std::string key = directory + "/client.key";
    const std::string revocations = directory + "/revoked.pem";
    const std::string missing = directory + "/missing.pem";
    WriteGuestFile(certificate, ClientPem);
    WriteGuestFile(key, ClientKey);
    WriteGuestFile(revocations,
        "-----BEGIN X509 CRL-----\n"
        "MIG0MF0CAQEwCgYIKoZIzj0EAwIwHDEaMBgGA1UEAwwRYW55cHM1LWN1cmwtZmls\n"
        "ZXMXDTI2MTIyNDE3MTUxOVoYDzIxMjYxMTMwMTcxNTE5WqAOMAwwCgYDVR0UBAMC\n"
        "AQEwCgYIKoZIzj0EAwIDRwAwRAIgdlLkQA6PlHb3//7A87tjcoddjmLlKSWdDErT\n"
        "N8sgtBsCIBXSGmohZQYgS+5IbLnAnpQE/52l1atZmhCmPo36oFR/\n"
        "-----END X509 CRL-----\n");
    WriteGuestFile(cookies, "127.0.0.1\tFALSE\t/\tFALSE\t0\tguest\tcookie\n");
    WriteGuestFile(netrc, "machine 127.0.0.1 login guest password secret\n");
    WriteGuestFile(ca,
        "-----BEGIN CERTIFICATE-----\n"
        "MIIBjDCCATOgAwIBAgIUJTITjGabd7w+NEvUhe6a72xPtSQwCgYIKoZIzj0EAwIw\n"
        "GzEZMBcGA1UEAwwQYW55cHM1LWN1cmwtdGVzdDAgFw0yNjExMjAyMDM5MDZaGA8y\n"
        "MTI2MTAyNzIwMzkwNlowGzEZMBcGA1UEAwwQYW55cHM1LWN1cmwtdGVzdDBZMBMG\n"
        "ByqGSM49AgEGCCqGSM49AwEHA0IABDr+cTAWtUCNcXKv290JZBGDYv2yux/VNEVu\n"
        "MMqJbYeVH8+TAU8XTI4CK2genbyM8CBDwd+DXKxhwgxHhtT9ulWjUzBRMB0GA1Ud\n"
        "DgQWBBRAKdeiE2w3h4+DwCZ4hSoxFqazIjAfBgNVHSMEGDAWgBRAKdeiE2w3h4+D\n"
        "wCZ4hSoxFqazIjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0cAMEQCIBA5\n"
        "l4vQXZ+bne6vDMVWtFscwgmhm6PSGzs4R16mgUUaAiATobfFR+KRSzNwnyp82urt\n"
        "DJ+4B2KsL1vGfpZv9qJJ0Q==\n"
        "-----END CERTIFICATE-----\n");

    {
        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Server server;
        const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
        std::string responseBody;
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIEFILE, cookies.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NETRC, static_cast<std::int64_t>(CURL_NETRC_REQUIRED)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NETRC_FILE, netrc.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
        Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
        curl_easy_cleanup_nid_postfix(easy);
        const std::string& request = server.Request();
        const auto headers = SplitLinesCrlf(request.substr(0, request.find("\r\n\r\n")));
        Require(HasExactHeader(headers, "Cookie: guest=cookie"));
        Require(HasExactHeader(headers, "Authorization: Basic Z3Vlc3Q6c2VjcmV0"));
    }

    {
        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIEJAR, jar.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, "127.0.0.1\tFALSE\t/\tFALSE\t0\tjar\tvalue") == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, "FLUSH") == CURLE_OK);
        Require(ReadGuestFile(jar).find("127.0.0.1\tFALSE\t/\tFALSE\t0\tjar\tvalue") != std::string::npos);
        curl_easy_cleanup_nid_postfix(easy);
    }

    using Files = std::vector<std::pair<CURLoption, std::string>>;
    const auto rejected = PerformTlsWithFiles({{CURLOPT_CAINFO, ca}});
    Require(rejected != CURLE_OK && rejected != CURLE_SSL_CACERT_BADFILE && rejected != CURLE_SSL_CERTPROBLEM && rejected != CURLE_SSL_CRL_BADFILE);
    for (const auto& files : {
             Files{{CURLOPT_CAINFO, ca}, {CURLOPT_CAPATH, directory}},
             Files{{CURLOPT_CAINFO, ca}, {CURLOPT_CRLFILE, revocations}},
             Files{{CURLOPT_CAINFO, ca}, {CURLOPT_SSLCERT, certificate}, {CURLOPT_SSLKEY, key}}})
        Require(PerformTlsWithFiles(files) == rejected);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, missing}}) == CURLE_SSL_CACERT_BADFILE);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, ca}, {CURLOPT_CAPATH, missing}}) == CURLE_SSL_CACERT_BADFILE);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, ca}, {CURLOPT_CRLFILE, missing}}) == CURLE_SSL_CRL_BADFILE);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, ca}, {CURLOPT_SSLCERT, missing}}) == CURLE_SSL_CERTPROBLEM);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, ca}, {CURLOPT_SSLCERT, certificate}, {CURLOPT_SSLKEY, missing}}) == CURLE_SSL_CERTPROBLEM);
    Require(PerformTlsWithFiles({{CURLOPT_CAINFO, ca}, {CURLOPT_SSLKEY, certificate}}) == CURLE_SSL_CERTPROBLEM);

    for (const auto& file : {cookies, netrc, jar, ca, certificate, key, revocations}) Require(remove_nid_postfix(file.c_str()) == 0);
    Require(rmdir_nid_postfix(directory.c_str()) == 0);
}

static void TestFilesCurlWrites(const std::string& prefix) {
    const std::string directory = prefix + UniqueSuffix();
    Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
    const std::string jar = directory + "/jar.txt";
    const std::string hsts = directory + "/hsts.txt";
    const std::string altsvc = directory + "/altsvc.txt";
    constexpr const char* Cookie = "127.0.0.1\tFALSE\t/\tFALSE\t0\tjar\tvalue";
    const auto open = [](CURLoption option, const std::string& file) {
        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Require(curl_easy_setopt_nid_postfix(easy, option, file.c_str()) == CURLE_OK);
        return easy;
    };

    auto* easy = open(CURLOPT_COOKIEJAR, jar);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, Cookie) == CURLE_OK);
    Require(!Recorded(jar));
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, "FLUSH") == CURLE_OK);
    Require(Recorded(jar) && ReadGuestFile(jar).find(Cookie) != std::string::npos);
    RemoveAndForget(jar);
    auto* duplicate = curl_easy_duphandle_nid_postfix(easy);
    Require(duplicate != nullptr);
    curl_easy_cleanup_nid_postfix(easy);
    Require(Recorded(jar));
    RemoveAndForget(jar);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_COOKIELIST, Cookie) == CURLE_OK);
    curl_easy_cleanup_nid_postfix(duplicate);
    Require(Recorded(jar) && ReadGuestFile(jar).find(Cookie) != std::string::npos);
    RemoveAndForget(jar);

    auto* share = curl_share_init_nid_postfix();
    Require(share != nullptr);
    Require(curl_share_setopt_nid_postfix(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE) == CURLSHE_OK);
    easy = open(CURLOPT_COOKIEJAR, jar);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_SHARE, share) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, Cookie) == CURLE_OK);
    Require(!Recorded(jar));
    curl_easy_cleanup_nid_postfix(easy);
    Require(curl_share_cleanup_nid_postfix(share) == CURLSHE_OK);
    Require(Recorded(jar) && ReadGuestFile(jar).find(Cookie) != std::string::npos);
    RemoveAndForget(jar);

    curl_easy_cleanup_nid_postfix(open(CURLOPT_COOKIEJAR, jar));
    Require(Recorded(jar) && ReadGuestFile(jar).find("generated by libcurl") != std::string::npos);
    RemoveAndForget(jar);

    struct Cache {
        CURLoption option;
        CURLoption control;
        std::int64_t unsaved;
        std::string file;
        std::string contents;
        std::string kept;
    };
    for (const auto& cache : {
             Cache{CURLOPT_HSTS, CURLOPT_HSTS_CTRL, 0, hsts,
                 "hsts.example \"20991231 23:59:59\"\n", "hsts.example"},
             Cache{CURLOPT_ALTSVC, CURLOPT_ALTSVC_CTRL, CURLALTSVC_H1 | CURLALTSVC_READONLYFILE, altsvc,
                 "h1 origin.example 443 h1 alternative.example 443 \"20991231 23:59:59\" 0 0\n", "alternative.example"}}) {
        WriteGuestFile(cache.file, cache.contents);
        SyncWrittenPaths_nid_no_patch();
        easy = open(cache.option, cache.file);
        RemoveAndForget(cache.file);
        Require(curl_easy_setopt_nid_postfix(easy, cache.control, cache.unsaved) == CURLE_OK);
        curl_easy_cleanup_nid_postfix(easy);
        Require(!Recorded(cache.file) && ReadGuestFile(cache.file).empty());

        WriteGuestFile(cache.file, cache.contents);
        easy = open(cache.option, cache.file);
        RemoveAndForget(cache.file);
        curl_easy_cleanup_nid_postfix(easy);
        Require(Recorded(cache.file));
        Require(ReadGuestFile(cache.file).find("generated by libcurl") != std::string::npos);
        Require(ReadGuestFile(cache.file).find(cache.kept) != std::string::npos);
        RemoveAndForget(cache.file);
    }

    const auto host = ResolvePath_nid_no_patch(directory.c_str());
    for (const auto& [option, file] : {std::pair{CURLOPT_COOKIEJAR, jar}, std::pair{CURLOPT_HSTS, hsts}, std::pair{CURLOPT_ALTSVC, altsvc}}) {
        const auto blocked = ResolvePath_nid_no_patch(file.c_str());
        Require(std::filesystem::create_directory(blocked));
        easy = open(option, file);
        if (option == CURLOPT_COOKIEJAR) Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_COOKIELIST, Cookie) == CURLE_OK);
        curl_easy_cleanup_nid_postfix(easy);
        Require(!Recorded(file));
        Require(std::distance(std::filesystem::directory_iterator(host), {}) == 1);
        Require(std::filesystem::remove(blocked));
    }
    Require(rmdir_nid_postfix(directory.c_str()) == 0);
}

static std::string MakeBinaryPayload(std::size_t length, unsigned char seed) {
    std::string bytes;
    bytes.reserve(length);
    constexpr unsigned char required[] = {0x00, 0xFF, 0x80, 0x01, 0x7F, 0xFE};
    for (std::size_t index = 0; index < length; ++index) {
        const unsigned char value = index < sizeof(required)
            ? required[index]
            : static_cast<unsigned char>((index * 37 + seed) & 0xFF);
        bytes.push_back(static_cast<char>(value));
    }
    return bytes;
}

static std::string ExpectedMimeBase64(const std::string& input) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    std::size_t lineLength = 0;
    for (std::size_t index = 0; index < input.size(); index += 3) {
        if (lineLength == 76) {
            encoded += "\r\n";
            lineLength = 0;
        }
        const unsigned char b0 = static_cast<unsigned char>(input[index]);
        const bool hasB1 = index + 1 < input.size();
        const bool hasB2 = index + 2 < input.size();
        const unsigned char b1 = hasB1 ? static_cast<unsigned char>(input[index + 1]) : 0;
        const unsigned char b2 = hasB2 ? static_cast<unsigned char>(input[index + 2]) : 0;
        const unsigned int triple = (static_cast<unsigned int>(b0) << 16) |
            (static_cast<unsigned int>(b1) << 8) | static_cast<unsigned int>(b2);
        encoded.push_back(alphabet[(triple >> 18) & 0x3F]);
        encoded.push_back(alphabet[(triple >> 12) & 0x3F]);
        encoded.push_back(hasB1 ? alphabet[(triple >> 6) & 0x3F] : '=');
        encoded.push_back(hasB2 ? alphabet[triple & 0x3F] : '=');
        lineLength += 4;
    }
    return encoded;
}

static void VerifyBase64Part(const std::string& rawPart, const Base64MimeCase& expected) {
    const std::size_t headerEnd = rawPart.find("\r\n\r\n");
    Require(headerEnd != std::string::npos);
    const auto headerLines = SplitLinesCrlf(rawPart.substr(0, headerEnd));
    Require(HasExactHeader(headerLines,
        std::string("Content-Disposition: form-data; name=\"") + expected.name + "\"; filename=\"" + expected.filename + "\""));
    Require(HasExactHeader(headerLines, "Content-Type: application/octet-stream"));
    Require(HasExactHeader(headerLines, "Content-Transfer-Encoding: base64"));

    const std::string body = rawPart.substr(headerEnd + 4);
    const auto bodyLines = SplitLinesCrlf(body);
    Require(!bodyLines.empty());
    Require(bodyLines.size() == (expected.rawBytes.size() + 56) / 57);
    for (std::size_t index = 0; index + 1 < bodyLines.size(); ++index) {
        Require(bodyLines[index].size() == 76);
    }
    Require(!bodyLines.back().empty() && bodyLines.back().size() <= 76);
    for (const auto& line : bodyLines) {
        Require(line.size() % 4 == 0);
    }
    const std::size_t remainder = expected.rawBytes.size() % 3;
    if (remainder == 0) {
        Require(!body.ends_with('='));
    } else if (remainder == 1) {
        Require(body.ends_with("=="));
    } else {
        Require(body.ends_with('=') && !body.ends_with("=="));
    }
    Require(body == ExpectedMimeBase64(expected.rawBytes));
}

static void TestMimeBase64Transfer() {
    const std::vector<Base64MimeCase> cases{
        {"wrapped", "wrapped.bin", MakeBinaryPayload(120, 17)},
        {"pad2", "pad2.bin", MakeBinaryPayload(4, 0)},
        {"pad1", "pad1.bin", MakeBinaryPayload(65, 91)},
    };

    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    auto* mime = curl_mime_init_nid_postfix(easy);
    Require(mime != nullptr);

    for (const auto& item : cases) {
        auto* part = curl_mime_addpart_nid_postfix(mime);
        Require(part != nullptr);
        Require(curl_mime_name_nid_postfix(part, item.name) == CURLE_OK);
        Require(curl_mime_filename_nid_postfix(part, item.filename) == CURLE_OK);
        Require(curl_mime_type_nid_postfix(part, "application/octet-stream") == CURLE_OK);
        Require(curl_mime_data_nid_postfix(part, item.rawBytes.data(), item.rawBytes.size()) == CURLE_OK);
        Require(curl_mime_encoder_nid_postfix(part, "base64") == CURLE_OK);
    }

    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    std::string responseBody;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_MIMEPOST, mime) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);

    const std::string& request = server.Request();
    const std::size_t requestHeaderEnd = request.find("\r\n\r\n");
    Require(requestHeaderEnd != std::string::npos);
    const std::string httpHeaders = request.substr(0, requestHeaderEnd);
    const std::string httpBody = request.substr(requestHeaderEnd + 4);
    const std::string boundary = ExtractMultipartBoundary(httpHeaders);
    const auto parts = SplitMultipartParts(httpBody, boundary);
    Require(parts.size() == cases.size());
    for (std::size_t index = 0; index < cases.size(); ++index) {
        VerifyBase64Part(parts[index], cases[index]);
    }

    curl_mime_free_nid_postfix(mime);
    curl_easy_cleanup_nid_postfix(easy);
}

static void TestMimeFileGuestPath(const std::string& prefix) {
    const std::string name = prefix + UniqueSuffix() + ".bin";
    const std::string guestPath = "/" + name;
    const std::string contents("guest file\0bytes\xff", 17);
    auto* file = fopen_nid_postfix(guestPath.c_str(), "wb");
    Require(file != nullptr);
    Require(fwrite_nid_postfix(contents.data(), 1, contents.size(), file) == contents.size());
    Require(fclose_nid_postfix(file) == 0);

    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    auto* mime = curl_mime_init_nid_postfix(easy);
    Require(mime != nullptr);
    auto* part = curl_mime_addpart_nid_postfix(mime);
    Require(part != nullptr);
    Require(curl_mime_name_nid_postfix(part, "upload") == CURLE_OK);
    Require(curl_mime_filedata_nid_postfix(part, guestPath.c_str()) == CURLE_OK);
    auto* missing = curl_mime_addpart_nid_postfix(mime);
    Require(missing != nullptr);
    Require(curl_mime_filedata_nid_postfix(missing, ("/" + name + "-missing").c_str()) == CURLE_READ_ERROR);
    Require(curl_mime_filedata_nid_postfix(missing, ("/" + std::string(300, 'n')).c_str()) == CURLE_READ_ERROR);
    Require(curl_mime_data_nid_postfix(missing, "replaced", CURL_ZERO_TERMINATED) == CURLE_OK);
    Require(curl_mime_name_nid_postfix(missing, "replaced") == CURLE_OK);
    Require(curl_mime_filename_nid_postfix(missing, nullptr) == CURLE_OK);

    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    std::string responseBody;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_MIMEPOST, mime) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);

    const std::string& request = server.Request();
    const std::size_t requestHeaderEnd = request.find("\r\n\r\n");
    Require(requestHeaderEnd != std::string::npos);
    const auto parts = SplitMultipartParts(request.substr(requestHeaderEnd + 4), ExtractMultipartBoundary(request.substr(0, requestHeaderEnd)));
    Require(parts.size() == 2);
    const std::size_t headerEnd = parts[0].find("\r\n\r\n");
    Require(headerEnd != std::string::npos);
    Require(HasExactHeader(SplitLinesCrlf(parts[0].substr(0, headerEnd)), "Content-Disposition: form-data; name=\"upload\"; filename=\"" + name + "\""));
    Require(parts[0].substr(headerEnd + 4) == contents);

    curl_mime_free_nid_postfix(mime);
    curl_easy_cleanup_nid_postfix(easy);
    Require(remove_nid_postfix(guestPath.c_str()) == 0);
}

static void TestHttpPostTransfer() {
    guest_curl_httppost* form = nullptr;
    guest_curl_httppost* last = nullptr;
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "first", CURLFORM_COPYCONTENTS, "alpha", CURLFORM_END) == CURL_FORMADD_OK);
    static const char binaryContents[] = {'b', '\0', 'c'};
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "second", CURLFORM_PTRCONTENTS, binaryContents,
        CURLFORM_CONTENTSLENGTH, std::int64_t{3}, CURLFORM_CONTENTTYPE, "application/x-test", CURLFORM_END) == CURL_FORMADD_OK);

    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    std::string responseBody;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTPPOST, form) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    auto* duplicate = curl_easy_duphandle_nid_postfix(easy);
    Require(duplicate != nullptr);
    curl_easy_cleanup_nid_postfix(easy);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK);

    const std::string& request = server.Request();
    const std::size_t requestHeaderEnd = request.find("\r\n\r\n");
    Require(requestHeaderEnd != std::string::npos);
    Require(request.starts_with("POST / "));
    const auto parts = SplitMultipartParts(request.substr(requestHeaderEnd + 4), ExtractMultipartBoundary(request.substr(0, requestHeaderEnd)));
    Require(parts.size() == 2);
    Require(parts[0].find("Content-Disposition: form-data; name=\"first\"") != std::string::npos);
    Require(parts[0].ends_with("\r\n\r\nalpha"));
    Require(parts[1].find("Content-Disposition: form-data; name=\"second\"") != std::string::npos);
    Require(parts[1].find("Content-Type: application/x-test") != std::string::npos);
    Require(parts[1].ends_with(std::string("\r\n\r\nb\0c", 7)));

    curl_easy_reset_nid_postfix(duplicate);
    curl_easy_cleanup_nid_postfix(duplicate);
    curl_formfree_nid_postfix(form);
}

static size_t APS5_VABI AppendFormText(void* target, const char* buffer, size_t length) {
    static_cast<std::string*>(target)->append(buffer, length);
    return length;
}

static void TestHttpPostGuestFiles(const std::string& prefix) {
    const std::string name = prefix + UniqueSuffix();
    const std::string firstName = name + "-first.bin";
    const std::string secondName = name + "-second.txt";
    const std::string firstText("guest\0file", 10);
    WriteGuestFile("/" + firstName, firstText);
    WriteGuestFile("/" + secondName, "second file");
    guest_curl_httppost* form = nullptr;
    guest_curl_httppost* last = nullptr;
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "single", CURLFORM_FILE, ("/" + firstName).c_str(), CURLFORM_END) == CURL_FORMADD_OK);
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "renamed", CURLFORM_FILE, ("/" + secondName).c_str(),
        CURLFORM_FILENAME, "given.txt", CURLFORM_END) == CURL_FORMADD_OK);
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "content", CURLFORM_FILECONTENT, ("/" + secondName).c_str(), CURLFORM_END) == CURL_FORMADD_OK);
    auto* stream = fopen_nid_postfix(("/" + secondName).c_str(), "rb");
    Require(stream != nullptr);
    Require(curl_formadd_nid_postfix(&form, &last, CURLFORM_COPYNAME, "stream", CURLFORM_STREAM, stream,
        CURLFORM_CONTENTSLENGTH, std::int64_t{11}, CURLFORM_END) == CURL_FORMADD_OK);
    const auto check = [&](const std::string& body, const std::string& boundary, bool streamed) {
        const auto parts = SplitMultipartParts(body, boundary);
        Require(parts.size() == 4);
        Require(parts[0].find("Content-Disposition: form-data; name=\"single\"; filename=\"" + firstName + "\"\r\n") != std::string::npos);
        Require(parts[0].ends_with("\r\n\r\n" + firstText));
        Require(parts[1].find("Content-Disposition: form-data; name=\"renamed\"; filename=\"given.txt\"\r\n") != std::string::npos);
        Require(parts[1].ends_with("\r\n\r\nsecond file"));
        Require(parts[2].find("Content-Disposition: form-data; name=\"content\"\r\n") != std::string::npos);
        Require(parts[2].ends_with("\r\n\r\nsecond file"));
        Require(parts[3].find("Content-Disposition: form-data; name=\"stream\"") != std::string::npos);
        Require(parts[3].ends_with(streamed ? "\r\n\r\nsecond file" : "\r\n\r\n"));
    };

    std::string serialized;
    Require(curl_formget_nid_postfix(form, &serialized, AppendFormText) == CURLE_OK);
    const std::size_t serializedHeaderEnd = serialized.find("\r\n\r\n");
    Require(serializedHeaderEnd != std::string::npos);
    check(serialized.substr(serializedHeaderEnd + 4), ExtractMultipartBoundary(serialized.substr(0, serializedHeaderEnd)), false);

    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTPPOST, form) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    const std::string& request = server.Request();
    const std::size_t requestHeaderEnd = request.find("\r\n\r\n");
    Require(requestHeaderEnd != std::string::npos);
    check(request.substr(requestHeaderEnd + 4), ExtractMultipartBoundary(request.substr(0, requestHeaderEnd)), true);
    Require(fclose_nid_postfix(stream) == 0);

    guest_curl_httppost* missing = nullptr;
    last = nullptr;
    Require(curl_formadd_nid_postfix(&missing, &last, CURLFORM_COPYNAME, "missing", CURLFORM_FILE, ("/" + name + "-missing").c_str(), CURLFORM_END) == CURL_FORMADD_OK);
    Server unused("HTTP/1.0 200 OK\r\nContent-Length: 0\r\n\r\n");
    const std::string unusedUrl = "http://127.0.0.1:" + std::to_string(unused.port) + "/";
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, unusedUrl.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTPPOST, missing) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_READ_ERROR);
    missing->next = missing;
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_BAD_FUNCTION_ARGUMENT);
    missing->next = nullptr;

    curl_easy_cleanup_nid_postfix(easy);
    curl_formfree_nid_postfix(missing);
    curl_formfree_nid_postfix(form);
    Require(remove_nid_postfix(("/" + firstName).c_str()) == 0);
    Require(remove_nid_postfix(("/" + secondName).c_str()) == 0);
}

#ifndef _WIN32
static CURLcode PerformThroughEnvironmentProxy() {
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy);
    std::string output;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, "http://127.0.0.1:1/") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_CONNECTTIMEOUT_MS, 5000L) == CURLE_OK);
    const CURLcode result = static_cast<CURLcode>(curl_easy_perform_nid_postfix(easy));
    curl_easy_cleanup_nid_postfix(easy);
    return result;
}

static void TestInternalLookupsReadGuestEnvironment() {
    constexpr const char* names[] = {"http_proxy", "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY"};
    std::vector<std::pair<std::string, std::string>> savedHost;
    for (const char* name : names) {
        if (const char* value = std::getenv(name)) savedHost.emplace_back(name, value);
        Require(::unsetenv(name) == 0);
        Require(unsetenv_nid_postfix(name) == 0);
    }
    constexpr char malformedProxy[] = "http://[";

    Require(::setenv("http_proxy", malformedProxy, 1) == 0);
    Require(PerformThroughEnvironmentProxy() == CURLE_COULDNT_CONNECT);
    Require(::unsetenv("http_proxy") == 0);

    Require(setenv_nid_postfix("http_proxy", malformedProxy, 1) == 0);
    Require(PerformThroughEnvironmentProxy() == CURLE_COULDNT_RESOLVE_PROXY);
    Require(::setenv("no_proxy", "127.0.0.1", 1) == 0);
    Require(PerformThroughEnvironmentProxy() == CURLE_COULDNT_RESOLVE_PROXY);
    Require(::unsetenv("no_proxy") == 0);
    Require(setenv_nid_postfix("no_proxy", "127.0.0.1", 1) == 0);
    Require(PerformThroughEnvironmentProxy() == CURLE_COULDNT_CONNECT);

    for (const char* name : names) Require(unsetenv_nid_postfix(name) == 0);
    for (const auto& [name, value] : savedHost) Require(::setenv(name.c_str(), value.c_str(), 1) == 0);
}

static void TestNetrcFromGuestHome() {
    const char* savedHome = getenv_nid_postfix("HOME");
    const bool hadHome = savedHome != nullptr;
    const std::string saved = hadHome ? savedHome : "";
    const std::string directory = "/anyps5-curl-home-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
    const std::string netrc = directory + "/.netrc";
    WriteGuestFile(netrc, "machine 127.0.0.1 login guest password secret\n");
    Require(setenv_nid_postfix("HOME", directory.c_str(), 1) == 0);

    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    std::string responseBody;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NETRC, static_cast<std::int64_t>(CURL_NETRC_REQUIRED)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    const auto result = static_cast<CURLcode>(curl_easy_perform_nid_postfix(easy));
    curl_easy_cleanup_nid_postfix(easy);

    Require(hadHome ? setenv_nid_postfix("HOME", saved.c_str(), 1) == 0 : unsetenv_nid_postfix("HOME") == 0);
    Require(remove_nid_postfix(netrc.c_str()) == 0);
    Require(rmdir_nid_postfix(directory.c_str()) == 0);
    Require(result == CURLE_OK);
    const std::string& request = server.Request();
    const auto headers = SplitLinesCrlf(request.substr(0, request.find("\r\n\r\n")));
    Require(HasExactHeader(headers, "Authorization: Basic Z3Vlc3Q6c2VjcmV0"));
}

static void TestAmbiguousGuestHome() {
    const std::string directory = "/anyps5-curl-case-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
    const auto host = ResolvePath_nid_no_patch(directory.c_str());
    Require(std::filesystem::create_directory(host / "Home"));
    const bool caseSensitive = std::filesystem::create_directory(host / "HOME");
    if (caseSensitive) {
        const char* savedHome = getenv_nid_postfix("HOME");
        const bool hadHome = savedHome != nullptr;
        const std::string saved = hadHome ? savedHome : "";
        Require(setenv_nid_postfix("HOME", (directory + "/home").c_str(), 1) == 0);

        auto* easy = curl_easy_init_nid_postfix();
        Require(easy != nullptr);
        Server server;
        const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
        std::string responseBody;
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NETRC, static_cast<std::int64_t>(CURL_NETRC_OPTIONAL)) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
        Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
        const auto result = static_cast<CURLcode>(curl_easy_perform_nid_postfix(easy));
        curl_easy_cleanup_nid_postfix(easy);

        Require(hadHome ? setenv_nid_postfix("HOME", saved.c_str(), 1) == 0 : unsetenv_nid_postfix("HOME") == 0);
        Require(std::filesystem::remove(host / "HOME"));
        Require(result == CURLE_OK);
        const std::string& request = server.Request();
        Require(request.find("Authorization:") == std::string::npos);
    }
    Require(std::filesystem::remove(host / "Home"));
    Require(rmdir_nid_postfix(directory.c_str()) == 0);
}
#endif

#ifdef _WIN32
static std::string RequestWithNetrc() {
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Server server;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.port) + "/";
    std::string responseBody;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HTTP_VERSION, static_cast<std::int64_t>(CURL_HTTP_VERSION_1_0)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, static_cast<std::int64_t>(10)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_NETRC, static_cast<std::int64_t>(CURL_NETRC_REQUIRED)) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &responseBody) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    curl_easy_cleanup_nid_postfix(easy);
    return server.Request();
}

static std::wstring HostHome() {
    std::wstring value(32767, L'\0');
    value.resize(GetEnvironmentVariableW(L"HOME", value.data(), static_cast<DWORD>(value.size())));
    return value;
}

static void TestNetrcFromHostHome(const std::string& prefix) {
    const std::string directory = prefix + UniqueSuffix();
    Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
    const std::wstring saved = HostHome();
    Require(SetEnvironmentVariableW(L"HOME", ResolvePath_nid_no_patch(directory.c_str()).c_str()) != 0);
    for (const std::string name : {"/.netrc", "/_netrc"}) {
        const std::string netrc = directory + name;
        WriteGuestFile(netrc, "machine 127.0.0.1 login guest password secret\n");
        const std::string request = RequestWithNetrc();
        const auto headers = SplitLinesCrlf(request.substr(0, request.find("\r\n\r\n")));
        Require(HasExactHeader(headers, "Authorization: Basic Z3Vlc3Q6c2VjcmV0"));
        Require(remove_nid_postfix(netrc.c_str()) == 0);
    }
    Require(SetEnvironmentVariableW(L"HOME", saved.empty() ? nullptr : saved.c_str()) != 0);
    Require(rmdir_nid_postfix(directory.c_str()) == 0);
}

static void TestNetrcFromMalformedHostHome() {
    const std::wstring saved = HostHome();
    for (const wchar_t* home : {L"C:\\anyps5-\xdc00-home", L"C:\\anyps5-\xd800-home"}) {
        Require(SetEnvironmentVariableW(L"HOME", home) != 0);
        Require(RequestWithNetrc().find("Authorization:") == std::string::npos);
    }
    Require(SetEnvironmentVariableW(L"HOME", saved.empty() ? nullptr : saved.c_str()) != 0);
}
#endif

int main() {
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    Require(curl_global_init_nid_postfix(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    auto path = std::filesystem::temp_directory_path() /
        ("anyps5-curl-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string bytes("transfer bytes\0with binary\xff", 27);
    {
        std::ofstream file(path, std::ios::binary);
        file.write(bytes.data(), bytes.size());
        Require(file.good());
    }
    auto url = FileUrl(path);
    TestHstsThroughDuplicates(url);
    TestLongOptionsPastInt32(url, bytes);
    TestFileTimePastInt32();
    TestMaskOptionsPastInt32(url);
    for (const std::string prefix : {"/anyps5-curl-files-", "/anyps5-curl-\u0444\u00e9\u65e5\U0001f36a-"}) {
        TestGuestFileOptions(prefix);
        TestFilesCurlWrites(prefix);
    }
#ifdef _WIN32
    for (const std::string prefix : {"/anyps5-curl-home-", "/anyps5-curl-home-\u00e9-", "/anyps5-curl-home-\u0444\u65e5-"}) TestNetrcFromHostHome(prefix);
    TestNetrcFromMalformedHostHome();
#else
    TestInternalLookupsReadGuestEnvironment();
    TestNetrcFromGuestHome();
    TestAmbiguousGuestHome();
#endif
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy);
    std::string output;
    std::string headers;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HEADERDATA, &headers) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_HEADERFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_PRIVATE, &path) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    Require(output == bytes);
    Require(headers.starts_with("Content-Length: " + std::to_string(bytes.size()) + "\r\nAccept-ranges: bytes\r\nLast-Modified: "));
    Require(headers.ends_with(" GMT\r\n\r\n"));
    int64_t response = -1;
    curl_off_t downloaded = -1;
    char* effective = nullptr;
    char* content = reinterpret_cast<char*>(1);
    void* privateData = nullptr;
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_RESPONSE_CODE, &response) == CURLE_OK && response == 0);
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_SIZE_DOWNLOAD_T, &downloaded) == CURLE_OK && downloaded == bytes.size());
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK);
    Require(effective == url);
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_CONTENT_TYPE, &content) == CURLE_OK && !content);
    Require(curl_easy_getinfo_nid_postfix(easy, CURLINFO_PRIVATE, &privateData) == CURLE_OK && privateData == &path);
    auto* duplicate = curl_easy_duphandle_nid_postfix(easy);
    Require(duplicate);
    curl_easy_cleanup_nid_postfix(easy);
    output.clear();
    headers.clear();
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK && output == bytes);
    auto* multi = curl_multi_init_nid_postfix();
    Require(multi);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_PIPELINING_SITE_BL, nullptr) == CURLM_OK);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_PIPELINING_SERVER_BL, nullptr) == CURLM_OK);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_CONTENT_LENGTH_PENALTY_SIZE, curl_off_t{1} << 40) == CURLM_OK);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_CHUNK_LENGTH_PENALTY_SIZE, curl_off_t{1} << 40) == CURLM_OK);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_LASTENTRY) == CURLM_UNKNOWN_OPTION);
    int timerCalls = 0;
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_TIMERDATA, &timerCalls) == CURLM_OK);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_TIMERFUNCTION, Timer) == CURLM_OK);
    output.clear();
    Require(curl_multi_add_handle_nid_postfix(multi, duplicate) == CURLM_OK);
    int running;
    do {
        Require(curl_multi_perform_nid_postfix(multi, &running) == CURLM_OK);
        if (running) Require(curl_multi_wait_nid_postfix(multi, nullptr, 0, 10, nullptr) == CURLM_OK);
    } while (running);
    int remaining;
    auto* message = curl_multi_info_read_nid_postfix(multi, &remaining);
    Require(message && message->msg == CURLMSG_DONE && message->data.result == CURLE_OK);
    Require(output == bytes && timerCalls > 0);
    Require(curl_multi_remove_handle_nid_postfix(multi, duplicate) == CURLM_OK);
    Require(curl_multi_cleanup_nid_postfix(multi) == CURLM_OK);
    int abortCalls = 0;
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_XFERINFODATA, &abortCalls) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_XFERINFOFUNCTION, Abort) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_NOPROGRESS, int64_t{0}) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_ABORTED_BY_CALLBACK && abortCalls > 0);
    curl_easy_reset_nid_postfix(duplicate);
    auto* native = std::fopen((path.string() + "-native").c_str(), "w+b");
    Require(native);
    FileStream guest(native);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, &guest) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK);
    Require(StreamBytes(native) == bytes);
    auto* second = std::fopen((path.string() + "-second").c_str(), "w+b");
    Require(second);
    FileStream secondGuest(second);
    output.clear();
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEFUNCTION, nullptr) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, &secondGuest) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK && output.empty());
    Require(StreamBytes(second) == bytes);
    std::fclose(native);
    std::fclose(second);
    curl_easy_reset_nid_postfix(duplicate);
    auto uploadPath = path;
    uploadPath += "-upload";
    auto uploadUrl = FileUrl(uploadPath);
    Input input{bytes};
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_URL, uploadUrl.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_UPLOAD, int64_t{1}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_READFUNCTION, Read) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_READDATA, &input) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(bytes.size())) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK && input.position == bytes.size());
    std::ifstream uploaded(uploadPath, std::ios::binary);
    Require(std::string(std::istreambuf_iterator<char>(uploaded), {}) == bytes);
    uploaded.close();
    auto* inputFile = std::fopen((path.string() + "-inputFile").c_str(), "w+b");
    Require(inputFile);
    Require(std::fwrite(bytes.data(), 1, bytes.size(), inputFile) == bytes.size());
    std::rewind(inputFile);
    FileStream guestInput(inputFile);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_READFUNCTION, nullptr) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_READDATA, &guestInput) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK);
    std::ifstream defaultUploaded(uploadPath, std::ios::binary);
    Require(std::string(std::istreambuf_iterator<char>(defaultUploaded), {}) == bytes);
    defaultUploaded.close();
    std::fclose(inputFile);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_READDATA, nullptr) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_ABORTED_BY_CALLBACK);
    curl_easy_reset_nid_postfix(duplicate);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, nullptr) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_WRITE_ERROR);
    curl_easy_reset_nid_postfix(duplicate);
    output.clear();
    headers.clear();
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_HEADERDATA, &headers) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK && output == bytes);
    Require(headers.starts_with("Content-Length: "));
    Require(curl_easy_setopt_nid_postfix(duplicate, CURLOPT_HEADERDATA, nullptr) == CURLE_OK);
    output.clear();
    Require(curl_easy_perform_nid_postfix(duplicate) == CURLE_OK && output == bytes);
    auto* guestLog = std::fopen((path.string() + "-guestLog").c_str(), "w+b");
    auto* hostLog = std::fopen((path.string() + "-hostLog").c_str(), "w+b");
    auto* hostSink = std::fopen((path.string() + "-hostSink").c_str(), "w+b");
    Require(guestLog && hostLog && hostSink);
    FileStream guestLogStream(guestLog);
    auto* verbose = curl_easy_init_nid_postfix();
    Require(verbose);
    Require(curl_easy_setopt_nid_postfix(verbose, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(verbose, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(verbose, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(verbose, CURLOPT_STDERR, &guestLogStream) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(verbose, CURLOPT_VERBOSE, int64_t{1}) == CURLE_OK);
    auto* host = ::curl_easy_init();
    Require(host);
    Require(::curl_easy_setopt(host, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(::curl_easy_setopt(host, CURLOPT_WRITEDATA, hostSink) == CURLE_OK);
    Require(::curl_easy_setopt(host, CURLOPT_STDERR, hostLog) == CURLE_OK);
    Require(::curl_easy_setopt(host, CURLOPT_VERBOSE, 1L) == CURLE_OK);
    Require(::curl_easy_perform(host) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(verbose) == CURLE_OK);
    ::curl_easy_cleanup(host);
    curl_easy_cleanup_nid_postfix(verbose);
    Require(StreamBytes(guestLog) == StreamBytes(hostLog));
    std::fclose(guestLog);
    std::fclose(hostLog);
    std::fclose(hostSink);
    curl_easy_cleanup_nid_postfix(duplicate);
    for (const auto* suffix : {"native", "second", "inputFile", "guestLog", "hostLog", "hostSink"})
        std::filesystem::remove(path.string() + "-" + suffix);
    std::filesystem::remove(path);
    std::filesystem::remove(uploadPath);
    TestMimeBase64Transfer();
    for (const std::string prefix : {"anyps5-curl-mime-", "anyps5-curl-\u0444\u00e9\u65e5-"}) {
        TestMimeFileGuestPath(prefix);
        TestHttpPostGuestFiles(prefix);
    }
    TestHttpPostTransfer();
    curl_global_cleanup_nid_postfix();
#ifdef _WIN32
    WSACleanup();
#endif
}
