#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <source_location>
#include <string>
#include <thread>

namespace {
#ifdef _WIN32
using Socket = SOCKET;
void CloseSocket(Socket socket) { closesocket(socket); }
#else
using Socket = int;
void CloseSocket(Socket socket) { close(socket); }
#endif

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "curl dns override: failure at %u\n", location.line());
    std::exit(1);
}

size_t APS5_VABI Write(char* buffer, size_t size, size_t count, void* opaque) {
    static_cast<std::string*>(opaque)->append(buffer, size * count);
    return size * count;
}

std::string Answer(Socket listener, const std::string& response) {
    const Socket client = accept(listener, nullptr, nullptr);
    std::string request;
    char buffer[1024];
    while (request.find("\r\n\r\n") == std::string::npos) {
        const auto count = recv(client, buffer, sizeof(buffer), 0);
        if (count <= 0) break;
        request.append(buffer, static_cast<std::size_t>(count));
    }
    for (std::size_t sent = 0; sent < response.size();) {
        const auto count = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
        if (count <= 0) break;
        sent += static_cast<std::size_t>(count);
    }
    CloseSocket(client);
    return request;
}

CURL* Open(const std::string& url, std::string& output) {
    auto* easy = curl_easy_init_nid_postfix();
    Require(easy != nullptr);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_URL, url.c_str()) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_PROXY, "") == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_TIMEOUT, std::int64_t{10}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_FOLLOWLOCATION, std::int64_t{1}) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEDATA, &output) == CURLE_OK);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_WRITEFUNCTION, Write) == CURLE_OK);
    return easy;
}
}

int main() {
    constexpr char Overrides[] = "first.override.invalid=127.0.0.1,second.override.invalid=127.0.0.1";
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    Require(_putenv_s("ANYPS5_DNS_OVERRIDE", Overrides) == 0);
#else
    Require(setenv("ANYPS5_DNS_OVERRIDE", Overrides, 1) == 0);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    Require(curl_global_init_nid_postfix(CURL_GLOBAL_DEFAULT) == CURLE_OK);

    const Socket listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    Require(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && listen(listener, 2) == 0);
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    const auto port = std::to_string(ntohs(address.sin_port));

    std::string output;
    auto* easy = Open("http://First.Override.invalid:" + port + "/", output);
    std::string first;
    std::string second;
    std::promise<void> served;
    auto finished = served.get_future();
    std::thread server([&] {
        first = Answer(listener, "HTTP/1.1 302 Found\r\nLocation: http://second.override.invalid:" + port +
            "/next\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        second = Answer(listener, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\npong");
        served.set_value();
    });
    server.detach();
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_OK);
    finished.get();
    Require(output == "pong");
    Require(first.starts_with("GET / ") && first.find("\r\nHost: First.Override.invalid:" + port + "\r\n") != std::string::npos);
    Require(second.starts_with("GET /next ") && second.find("\r\nHost: second.override.invalid:" + port + "\r\n") != std::string::npos);
    curl_easy_cleanup_nid_postfix(easy);

    easy = Open("http://first.override.invalid:" + port + "/", output);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_IPRESOLVE, std::int64_t{CURL_IPRESOLVE_V6}) == CURLE_OK);
    const auto refused = curl_easy_perform_nid_postfix(easy);
    Require(refused == CURLE_COULDNT_CONNECT || refused == CURLE_COULDNT_RESOLVE_HOST);
    curl_easy_cleanup_nid_postfix(easy);
    CloseSocket(listener);
    curl_global_cleanup_nid_postfix();
    std::puts("curl dns override tests passed");
    return 0;
}
