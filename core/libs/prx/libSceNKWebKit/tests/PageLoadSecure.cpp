#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/SslCertificateFixture.hpp"

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <cstring>

namespace {

using namespace PageLoadServer;

constexpr std::uint32_t kSdk500 = 0x05000000;
constexpr std::uint32_t kPollTime = 50;
constexpr std::uint32_t kReadTime = 60'000;
constexpr std::string_view kSecurePage = "<title>Secure</title>";

class SecureServer {
public:
    explicit SecureServer(const char* certificateText = AddressServerPem, const char* keyText = AddressServerKey) {
        mbedtls_net_init(&listener);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_x509_crt_init(&certificate);
        mbedtls_pk_init(&key);
        mbedtls_ssl_config_init(&config);
        Require(mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) == 0);
        Require(mbedtls_x509_crt_parse(&certificate, reinterpret_cast<const unsigned char*>(certificateText), std::strlen(certificateText) + 1) == 0);
        Require(mbedtls_pk_parse_key(&key, reinterpret_cast<const unsigned char*>(keyText), std::strlen(keyText) + 1, nullptr, 0, mbedtls_ctr_drbg_random, &random) == 0);
        Require(mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
        mbedtls_ssl_conf_read_timeout(&config, kReadTime);
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_NONE);
        Require(mbedtls_ssl_conf_own_cert(&config, &certificate, &key) == 0);
        Require(mbedtls_net_bind(&listener, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP) == 0);
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        Require(getsockname(listener.fd, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = std::to_string(ntohs(address.sin_port));
        thread = std::thread([this] { Serve(); });
    }
    SecureServer(const SecureServer&) = delete;
    SecureServer& operator=(const SecureServer&) = delete;
    ~SecureServer() {
        Close();
        mbedtls_ssl_config_free(&config);
        mbedtls_pk_free(&key);
        mbedtls_x509_crt_free(&certificate);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
        mbedtls_net_free(&listener);
    }

    std::vector<std::string> Close() {
        isClosing = true;
        if (thread.joinable()) thread.join();
        return std::exchange(requests, {});
    }

    std::string AddressAt(const std::string& host) const { return "https://" + host + ":" + port + "/"; }

    std::string answer = PageOf(kSecurePage).text;
    std::string rest;

private:
    void Serve() {
        while (!isClosing) {
            if (mbedtls_net_poll(&listener, MBEDTLS_NET_POLL_READ, kPollTime) != MBEDTLS_NET_POLL_READ) continue;
            mbedtls_net_context client;
            mbedtls_net_init(&client);
            Require(mbedtls_net_accept(&listener, &client, nullptr, 0, nullptr) == 0);
            mbedtls_ssl_context session;
            mbedtls_ssl_init(&session);
            Require(mbedtls_ssl_setup(&session, &config) == 0);
            mbedtls_ssl_set_bio(&session, &client, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
            if (mbedtls_ssl_handshake(&session) == 0) Answer(session);
            else hasRefusedClient = true;
            mbedtls_ssl_free(&session);
            mbedtls_net_free(&client);
        }
    }

    void Answer(mbedtls_ssl_context& session) {
        unsigned char buffer[4096];
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
            const int count = mbedtls_ssl_read(&session, buffer, sizeof(buffer));
            if (count <= 0) return;
            request.append(reinterpret_cast<const char*>(buffer), static_cast<std::size_t>(count));
        }
        requests.push_back(std::move(request));
        Send(session, answer);
        if (!rest.empty()) {
            while (!sendsRest && !isClosing) std::this_thread::sleep_for(1ms);
            Send(session, rest);
        }
        mbedtls_ssl_close_notify(&session);
    }

    static void Send(mbedtls_ssl_context& session, std::string_view text) {
        mbedtls_ssl_write(&session, reinterpret_cast<const unsigned char*>(text.data()), text.size());
    }

public:
    std::atomic<bool> sendsRest{false};
    std::atomic<bool> hasRefusedClient{false};

private:
    std::atomic<bool> isClosing{false};
    std::string port;
    std::vector<std::string> requests;
    mbedtls_net_context listener;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;
    mbedtls_ssl_config config;
    std::thread thread;
};

class CertificateList {
public:
    explicit CertificateList(std::string_view text) {
        std::filesystem::create_directories(folder);
        std::ofstream output(folder / "CA_LIST.cer", std::ios::binary);
        output << text;
        output.close();
        Require(output.good());
        AddPathAlias_nid_no_patch(guestFolder.c_str(), folder.string().c_str());
    }
    CertificateList(const CertificateList&) = delete;
    CertificateList& operator=(const CertificateList&) = delete;
    ~CertificateList() {
        RemovePathAlias_nid_no_patch(guestFolder.c_str());
        std::error_code error;
        std::filesystem::remove_all(folder, error);
    }

private:
    std::string guestFolder = std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/cert";
    std::filesystem::path folder = std::filesystem::temp_directory_path() / ("nkwebkit-certificates-" + server->root.substr(17, server->root.size() - 18));
};

void ListenToChallenges(NetworkScene& scene, bool asksFirst) {
    WKPageNavigationClientV3 client{};
    client.base = {3, &scene};
    client.didStartProvisionalNavigation = &Started;
    client.didFailProvisionalNavigation = &Failed;
    client.didFinishNavigation = &Finished;
    if (asksFirst) client.canAuthenticateAgainstProtectionSpace = reinterpret_cast<decltype(client.canAuthenticateAgainstProtectionSpace)>(&Started);
    else client.didReceiveAuthenticationChallenge = reinterpret_cast<decltype(client.didReceiveAuthenticationChallenge)>(&Started);
    WKPageSetPageNavigationClient(scene.page, &client.base);
}

void TestCertificates() {
    struct Row {
        const char* certificate;
        const char* key;
        const char* host;
        const char* list;
        bool isShown;
    };
    for (const auto& [certificate, key, host, list, isShown] : {Row{ServerPem, ServerKey, "localhost", RootPem, true}, Row{AddressServerPem, AddressServerKey, "127.0.0.1", RootPem, true},
             Row{ServerPem, ServerKey, "localhost", ClientPem, false}, Row{ServerPem, ServerKey, "127.0.0.1", RootPem, false}, Row{AddressServerPem, AddressServerKey, "localhost", RootPem, false},
             Row{ExpiredServerPem, ExpiredServerKey, "localhost", RootPem, false}, Row{AddressServerPem, AddressServerKey, "secure.invalid", RootPem, false}}) {
        const CertificateList trusted(list);
        SecureServer secure(certificate, key);
        const auto address = secure.AddressAt(host);
        NetworkScene scene;
        const auto events = scene.RunURL(address);
        if (isShown) RequireText(events, AskedFor(address) + "\nresponse shown | " + address + " " + address + " - - 0.10" + ShownAs(address, "0.50"));
        else RequireText(events, AskedFor(address) + FailedWith("CurlErrorDomain 1024 'Canceled From ServerTrustEvaluation'", address));
        RequireText(TitleOf(scene), isShown ? "Secure" : "Network Error");
        const auto* const information = WKFrameGetCertificateInfo(WKPageGetMainFrame(scene.page));
        Require(!information == (Program() >= ProgramSdk::Sdk900) && WKCertificateInfoGetVerificationError(information) == 0);
        const std::string stop = information && isShown ? ": the certificates of an https page not implemented" : "";
        RequireText(Stopped([information] { Require(WKCertificateInfoGetCertificateChainSize(information) == 0); }), stop.empty() ? "no error" : "WKCertificateInfoGetCertificateChainSize" + stop);
        RequireText(Stopped([information] { Require(!WKCertificateInfoCopyCertificateAtIndex(information, 0)); }), stop.empty() ? "no error" : "WKCertificateInfoCopyCertificateAtIndex" + stop);
        for (const bool asksFirst : {false, true}) {
            NetworkScene asked;
            ListenToChallenges(asked, asksFirst);
            if (isShown) Require(asked.RunURL(address).ends_with("\nfinish | " + address + " - " + address + " - 1.00"));
            else RequireText(asked.StopReason(address), "NKWebKit page load: a refused certificate that the navigation client answers not implemented");
        }
        const auto requests = secure.Close();
        Require(requests.size() == (isShown ? 3u : 0u));
        for (const auto& request : requests) Require(request.starts_with("GET / HTTP/1.1\r\n") && request.find("Upgrade-Insecure-Requests") == std::string::npos);
    }
    const auto plain = "https" + server->root.substr(4);
    const CertificateList trusted(RootPem);
    NetworkScene scene;
    ListenToChallenges(scene, false);
    RequirePart(scene.RunURL(plain), "\nfail CurlErrorDomain 35 'SSL connect error' " + plain + " | ");
}

void TestUpgradeHeader() {
    const CertificateList trusted(RootPem);
    const auto countOf = [](const std::vector<std::string>& requests) {
        return std::ranges::count_if(requests, [](const std::string& request) { return request.find("\r\nUpgrade-Insecure-Requests: 1\r\n") != std::string::npos; });
    };
    {
        SecureServer secure;
        server->Serve("secure", {RedirectTo(secure.AddressAt("127.0.0.1"))});
        NetworkScene scene;
        scene.RunURL("secure");
        scene.Reload();
        RequireText(TitleOf(scene), "Secure");
        const auto requests = secure.Close();
        Require(requests.size() == 2 && countOf(requests) == 2);
    }
    SecureServer secure;
    secure.answer = RedirectTo(server->root + "a.html").text;
    server->TakeRequests();
    NetworkScene scene;
    scene.RunURL(secure.AddressAt("127.0.0.1"));
    RequireText(TitleOf(scene), "A");
    auto requests = server->TakeRequests();
    Require(requests.size() == 1 && countOf(requests) == 0);
    scene.Reload();
    requests = server->TakeRequests();
    Require(requests.size() == 1 && countOf(requests) == 1);
}

void TestLateCertificate() {
    const CertificateList trusted(ClientPem);
    SecureServer secure(ServerPem, ServerKey);
    NetworkScene scene;
    ListenToChallenges(scene, false);
    scene.onStart = [&secure](Scene& ended) {
        TurnOnce();
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while (!secure.hasRefusedClient && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(1ms);
        std::this_thread::sleep_for(200ms);
        static_cast<NetworkScene&>(ended).EndAndLoad("a.html");
        for (int turn = 0; turn < 10; ++turn) TurnOnce();
    };
    scene.LoadURL(secure.AddressAt("localhost"));
    scene.RunUntil({"\nfinish"});
    Require(secure.hasRefusedClient && TitleOf(scene) == "A");
}

void ListenToSecurity(NetworkScene& scene) {
    WKPageStateClientV0 client{};
    client.base = {0, &scene};
    client.didChangeHasOnlySecureContent = [](const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\nsecurity"; };
    client.didChangeTitle = [](const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\ntitle " + TitleOf(SceneOf(clientInfo)); };
    WKPageSetPageStateClient(scene.page, &client.base);
}

std::string NamesOf(const std::string& events) {
    std::string names;
    for (std::size_t start = 1; start < events.size(); start = events.find('\n', start) + 1) {
        const auto line = events.substr(start, events.find('\n', start) - start);
        names += line.substr(0, line.find(" | ")) + ", ";
        if (events.find('\n', start) == std::string::npos) break;
    }
    return names;
}

void TestInsecureForms() {
    constexpr const char* form = "<form action=http://a.test/></form>";
    const CertificateList trusted(RootPem);
    const bool tellsTitleEarly = Program() < 0x06000000;
    const std::string asked = "action, security, start, response shown, ", title = "title x, ";
    const auto run = [&](const std::string& head, const std::string& first, const std::string& rest) {
        SecureServer secure;
        const auto address = secure.AddressAt("127.0.0.1");
        secure.answer = "HTTP/1.1 200 OK\r\n" + head + "Content-Length: " + std::to_string(first.size() + rest.size()) + "\r\n\r\n" + first;
        secure.rest = rest;
        NetworkScene scene;
        ListenToSecurity(scene);
        scene.LoadURL(address);
        if (!rest.empty()) {
            scene.RunUntil({"\ncommit"});
            scene.events += "\nrest";
            secure.sendsRest = true;
        }
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while (scene.events.find("\nfinish") == std::string::npos && std::chrono::steady_clock::now() < end) {
            if (const auto reason = Stopped(&RunUntilIdle); reason != "no error") return NamesOf(scene.Take()) + reason;
            std::this_thread::sleep_for(1ms);
        }
        RunUntilIdle();
        return NamesOf(scene.Take());
    };
    const std::string html = "Content-Type: text/html\r\n", utf8 = "Content-Type: text/html; charset=utf-8\r\n", policy = "Content-Security-Policy: base-uri 'none'\r\n";
    const std::string end = "parsed, finish, ", insecure = "security, ", lateTitle = insecure + end + title;
    RequireText(run(html, form + std::string("<title>x</title>"), ""), asked + "commit, " + (tellsTitleEarly ? insecure + title + end : lateTitle));
    RequireText(run(html, "<title>x</title>" + std::string(form), ""), asked + "commit, " + (tellsTitleEarly ? title + insecure + end : lateTitle));
    RequireText(run(utf8, "<title>x</title>" + std::string(form), "<p>"), asked + "commit, " + (tellsTitleEarly ? title + insecure : insecure + title) + "rest, " + end);
    RequireText(run(utf8, "<title>x</title>", form), asked + "commit, " + title + "rest, " + insecure + end);
    RequireText(run(html, "<title>x</title>", form), asked + "commit, rest, " + (tellsTitleEarly ? title + insecure + end : lateTitle));
    RequireText(run(html, "<title>x</title><form action=x></form>", ""), asked + "commit, " + (tellsTitleEarly ? title + end : end + title));

    const std::string base = "<base href=http://a.test/><form action=x></form>", uncertain = asked + "NKWebKit page load: a document with a form action that may be insecure not implemented";
    RequireText(run(html, base, ""), asked + "commit, " + insecure + end);
    RequireText(run(html + "Content-Security-Policy-Report-Only: base-uri 'none'\r\n", base, ""), asked + "commit, " + insecure + end);
    RequireText(run(html + policy, base, ""), uncertain);
    RequireText(run(html + policy, form, ""), Program() < ProgramSdk::Sdk900 ? uncertain : asked + "commit, " + insecure + end);
    RequireText(run(html + "Content-Security-Policy: sandbox\r\n", form, ""), Program() < ProgramSdk::Sdk900 ? uncertain : asked + "commit, " + insecure + end);
    RequireText(run(html + policy, "<form action=https://a.test/></form>", ""), asked + "commit, " + end);
}

void TestAdditionalRoot() {
    SecureServer secure(ServerPem, ServerKey);
    const auto address = secure.AddressAt("localhost");
    const CertificateList trusted(ClientPem);
    const auto program = Program();
    const auto check = [&](const std::vector<const char*>& additional, bool isShown) {
        const Owned dataStore(WKWebsiteDataStoreCreateNonPersistentDataStore());
        NetworkScene scene(WKContextCreate(), nullptr, dataStore.Get());
        for (const auto* const text : additional) {
            const Owned textRef(text ? WKStringCreateWithUTF8CString(text) : nullptr);
            WKWebsiteDataStoreSetAdditionalRootCA(dataStore.Get(), textRef.Get());
        }
        RequirePart(scene.RunURL(address), isShown ? "\nresponse shown" : "\nfail CurlErrorDomain 1024 ");
    };
    check({nullptr}, false);
    check({RootPem}, true);
    check({nullptr}, program != kSdk500);
    check({ClientPem}, false);
    check({"no certificate"}, false);
    check({RootPem, "no certificate", nullptr}, true);
    check({RootPem, ClientPem}, false);
    if (program == kSdk500) {
        ProgramSdk::Use(ProgramSdk::Sdk300);
        check({RootPem, "no certificate"}, false);
        check({"no certificate", RootPem}, true);
        ProgramSdk::Use(program);
    }
    Require(secure.Close().size() == 3);
}

void TestSecureCookies() {
    server->Serve("open", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: one=1; path=/\r\nSet-Cookie: two=2; path=/\r\n")});
    server->Serve("secure", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: one=secret; path=/; Secure\r\n")});
    const CertificateList trusted(RootPem);
    SecureServer secure;
    const Owned dataStore(WKWebsiteDataStoreCreateNonPersistentDataStore());
    NetworkScene scene(WKContextCreate(), nullptr, dataStore.Get());
    const auto cookiesFor = [&](const std::string& address) {
        server->TakeRequests();
        RequirePart(scene.RunURL(address), "\nfinish");
        return LineOf(server->TakeRequests().back(), "Cookie");
    };
    Require(cookiesFor("open") == "-" && cookiesFor("secure") == "one=1; two=2" && cookiesFor("a.html") == "two=2");
    RequirePart(scene.RunURL(secure.AddressAt("127.0.0.1")), "\nfinish");
    Require(cookiesFor("open") == "two=2" && cookiesFor("a.html") == "one=1; two=2");
    RequirePart(scene.RunURL(secure.AddressAt("127.0.0.1")), "\nfinish");
    const auto requests = secure.Close();
    Require(requests.size() == 2 && LineOf(requests[0], "Cookie") == "two=2; one=secret" && LineOf(requests[1], "Cookie") == "one=1; two=2");
}

void TestReloadsWithAdditionalRoot() {
    SecureServer secure(ServerPem, ServerKey);
    const CertificateList trusted(ClientPem);
    const Owned dataStore(WKWebsiteDataStoreCreateNonPersistentDataStore());
    const auto use = [&dataStore](const char* text) { WKWebsiteDataStoreSetAdditionalRootCA(dataStore.Get(), Owned(WKStringCreateWithUTF8CString(text)).Get()); };
    use(RootPem);
    NetworkScene scene(WKContextCreate(), nullptr, dataStore.Get());
    RequirePart(scene.RunURL(secure.AddressAt("localhost")), "\nresponse shown");
    RequirePart(scene.Reload(), "\nresponse shown");
    use(ClientPem);
    RequirePart(scene.Reload(), "\nfail CurlErrorDomain 1024 ");
    use(RootPem);
    WKPageTerminate(scene.page);
    RequirePart(scene.Reload(), "\nresponse shown");
    use(ClientPem);
    RequirePart(scene.Reload(), "\nfail CurlErrorDomain 1024 ");
    Require(secure.Close().size() == 3);
}

void TestSignIn() {
    for (const std::string status : {"401 Unauthorized", "407 Proxy Authentication Required"}) {
        server->Serve("private", {PageOf("<title>Private</title>", "Content-Type: text/html\r\nWWW-Authenticate: Basic realm=\"x\"\r\n", status)});
        server->Serve("toprivate", {RedirectTo(AddressWithName("private"))});
        server->Serve("back", {RedirectTo("/private")});
        {
            NetworkScene scene;
            RequirePart(scene.RunURL("private"), ShownAs("private", "0.50"));
            Require(TitleOf(scene) == "Private");
        }
        for (const auto& address : {AddressWithName("private"), std::string("toprivate"), AddressWithName("back")}) {
            NetworkScene scene;
            RequireText(scene.StopReason(address), "NKWebKit page load: a sign-in with the name in the address not implemented");
        }
        for (const bool asksFirst : {false, true}) {
            NetworkScene scene;
            ListenToChallenges(scene, asksFirst);
            RequireText(scene.StopReason("private"), "NKWebKit page load: a sign-in that the navigation client answers not implemented");
        }
    }
    NetworkScene scene;
    ListenToChallenges(scene, false);
    Require(scene.RunURL("a.html").ends_with("\nfinish | a.html - a.html - 1.00"));
}

void TestProxy() {
    const Environment all("all_proxy", server->root), plain("http_proxy", server->root), none("no_proxy", "");
    server->TakeRequests();
    NetworkScene scene;
    Require(scene.RunURL("a.html").ends_with("\nfinish | a.html - a.html - 1.00"));
    const auto requests = server->TakeRequests();
    Require(requests.size() == 1 && requests.front().starts_with("GET /a.html HTTP/1.1\r\n"));
}

}  // namespace

int main() {
    const Environment addresses("ANYPS5_DNS_OVERRIDE", "secure.invalid=127.0.0.1");
    RunNetworkTests({&TestCertificates, &TestLateCertificate, &TestAdditionalRoot, &TestReloadsWithAdditionalRoot, &TestUpgradeHeader, &TestInsecureForms, &TestSecureCookies, &TestSignIn, &TestProxy});
}
