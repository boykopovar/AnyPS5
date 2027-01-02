#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"
#include "prx/libSceNKWebKit/src/NetworkProcess.hpp"
#include "prx/libSceNKWebKit/src/Object.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <thread>

namespace {

using namespace PageLoadServer;

constexpr std::uint32_t kSdk600 = 0x06000000;
constexpr std::uint32_t kAlways = 0, kNever = 1, kOnlyFromMain = 2, kExclusivelyFromMain = 3, kUnknownPolicy = 7;

bool IsOld() { return Program() < kSdk600; }
bool IsNew() { return Program() >= ProgramSdk::Sdk900; }

Owned StringOf(const std::string& text) { return Owned(WKStringCreateWithUTF8CString(text.c_str())); }
Owned AddressFor(const std::string& text) { return Owned(WKURLCreateWithUTF8CString(text.c_str())); }

struct StoreScene : NetworkScene {
    StoreScene(const Owned& context, const void* dataStore) : NetworkScene(WKRetain(context.Get()), nullptr, dataStore) {}

    std::vector<std::string> RequestsFor(const std::string& address) {
        server->TakeRequests();
        RequirePart(RunURL(address), "\nfinish");
        return server->TakeRequests();
    }

    std::string CookiesFor(const std::string& address) {
        const auto requests = RequestsFor(address);
        Require(!requests.empty());
        return LineOf(requests.back(), "Cookie");
    }
};

class Answers {
public:
    void Delete(const void* cookieStore, const char* name = "deleted") { WKHTTPCookieStoreDeleteAllCookies(cookieStore, Add(name), &Called); }
    void Accept(const void* cookieStore, std::uint32_t policy, const char* name = "accepted") { WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(cookieStore, policy, Add(name), &Called); }
    std::string Take() {
        RunUntilIdle();
        return Now();
    }
    std::string Now() { return std::exchange(text, {}); }

private:
    struct Call {
        Answers* owner;
        std::string name;
    };

    void* Add(const char* name) { return &calls.emplace_back(this, name); }
    static void APS5_VABI Called(void* context) {
        const auto& call = *static_cast<const Call*>(context);
        call.owner->text += call.name + (std::this_thread::get_id() == call.owner->home ? " " : " elsewhere ");
    }

    const std::thread::id home = std::this_thread::get_id();
    std::deque<Call> calls;
    std::string text;
};

const void* CookieStoreOf(const Owned& dataStore) { return WKWebsiteDataStoreGetHTTPCookieStore(dataStore.Get()); }

Owned ConfiguredStore(const char* cookieFile = nullptr) {
    const Owned configuration(WKWebsiteDataStoreConfigurationCreate());
    if (cookieFile) WKWebsiteDataStoreConfigurationSetCookieStorageFile(configuration.Get(), StringOf(cookieFile).Get());
    return Owned(WKWebsiteDataStoreCreateWithConfiguration(configuration.Get()));
}

void Forget(const void* dataStore) {
    WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(WKWebsiteDataStoreGetHTTPCookieStore(dataStore), kAlways, nullptr, nullptr);
    WKHTTPCookieStoreDeleteAllCookies(WKWebsiteDataStoreGetHTTPCookieStore(dataStore), nullptr, nullptr);
    RunUntilIdle();
}

void ServeCookies() {
    server->Serve("set1", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: one=1\r\n")});
    server->Serve("set2", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: two=2; Max-Age=1000\r\n")});
    server->Serve("hidden", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: one=hidden; HttpOnly\r\n")});
    server->Serve("nothing", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: \r\n")});
    server->Serve("unnamed", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: x; path=/\r\n")});
    server->Serve("blank", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: =; path=/\r\n")});
    server->Serve("foreign", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: far=1; domain=far.invalid; path=/\r\n")});
    server->Serve("deep/a.html", {PageOf("<title>Deep</title>")});
}

void TestObjects() {
    const auto* const common = WKWebsiteDataStoreGetDefaultDataStore();
    const Owned priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), other(WKWebsiteDataStoreCreateNonPersistentDataStore()), configured = ConfiguredStore();
    Require(priv.Get() != other.Get() && priv.Get() != common && configured.Get() != common);
    for (const auto* const dataStore : {common, priv.Get(), configured.Get()}) {
        Require(WKGetTypeID(dataStore) == WKWebsiteDataStoreGetTypeID());
        const auto* const cookieStore = WKWebsiteDataStoreGetHTTPCookieStore(dataStore);
        Require(WKGetTypeID(cookieStore) == WKHTTPCookieStoreGetTypeID() && cookieStore == WKWebsiteDataStoreGetHTTPCookieStore(dataStore));
    }
    Require(CookieStoreOf(priv) != CookieStoreOf(other));
}

void TestStores() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), other(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene common(context, nullptr);
    Require(common.CookiesFor("set1") == "-" && common.CookiesFor("set2") == "one=1" && common.CookiesFor("a.html") == "one=1; two=2");
    {
        StoreScene shown(context, priv.Get()), second(context, other.Get());
        Require(shown.CookiesFor("a.html") == "-" && shown.CookiesFor("set2") == "-" && shown.CookiesFor("a.html") == "two=2" && second.CookiesFor("a.html") == "-");
        Answers answers;
        answers.Delete(CookieStoreOf(priv));
        Require(answers.Now().empty() && answers.Take() == "deleted ");
        Require(shown.CookiesFor("a.html") == "-" && common.CookiesFor("a.html") == "one=1; two=2");
    }
    {
        const auto configured = ConfiguredStore(), apart = ConfiguredStore("/app0/other.db");
        StoreScene shown(context, configured.Get()), elsewhere(context, apart.Get());
        Require(shown.CookiesFor("a.html") == "two=2" && common.CookiesFor("a.html") == "two=2" && elsewhere.CookiesFor("a.html") == "-");
        Require(shown.CookiesFor("set1") == "two=2" && common.CookiesFor("a.html") == "two=2; one=1");
    }
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
    Require(common.CookiesFor("a.html") == "-");
}

void TestSingleWebProcess() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), other(WKWebsiteDataStoreCreateNonPersistentDataStore());
    WKContextSetUsesSingleWebProcess(context.Get(), true);
    StoreScene first(context, priv.Get()), second(context, other.Get());
    Require(first.CookiesFor("set1") == "-" && second.CookiesFor("set2") == "one=1" && first.CookiesFor("a.html") == "one=1; two=2");
    Forget(other.Get());
    Require(second.CookiesFor("a.html") == "one=1; two=2");
    Forget(priv.Get());
    Require(second.CookiesFor("a.html") == "-");
}

void TestAnswers() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    Answers answers;
    answers.Accept(CookieStoreOf(priv), kNever, "never");
    answers.Delete(CookieStoreOf(priv));
    answers.Accept(CookieStoreOf(priv), kAlways, "always");
    Require(answers.Now().empty() && answers.Take() == (Program() == ProgramSdk::Sdk800 ? "deleted never always " : "never deleted always "));

    StoreScene shown(context, priv.Get());
    Require(shown.CookiesFor("set2") == "-");
    answers.Accept(CookieStoreOf(priv), kNever, "never");
    answers.Delete(CookieStoreOf(priv));
    answers.Accept(CookieStoreOf(priv), kAlways, "always");
    Require(answers.Take() == (IsNew() ? "never deleted always " : "deleted never always ") && shown.CookiesFor("a.html") == "two=2");

    const void* kept;
    {
        const Owned released(WKWebsiteDataStoreCreateNonPersistentDataStore());
        kept = WKRetain(CookieStoreOf(released));
    }
    const Owned cookieStore(kept);
    WKHTTPCookieStoreDeleteAllCookies(cookieStore.Get(), nullptr, nullptr);
    answers.Delete(cookieStore.Get());
    answers.Accept(cookieStore.Get(), kNever);
    Require(answers.Now() == (IsOld() ? "" : "deleted accepted ") && answers.Take() == (IsOld() ? "deleted accepted " : ""));
}

void TestAcceptPolicy() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), later(WKWebsiteDataStoreCreateNonPersistentDataStore());
    const auto* const common = WKWebsiteDataStoreGetDefaultDataStore();
    StoreScene first(context, common), second(context, priv.Get());
    Require(first.CookiesFor("set1") == "-" && second.CookiesFor("set1") == "-");
    Answers answers;
    answers.Accept(WKWebsiteDataStoreGetHTTPCookieStore(common), kNever);
    Require(answers.Take() == "accepted ");
    Require(first.CookiesFor("set2") == "-" && first.CookiesFor("a.html") == "-");
    Require(second.CookiesFor("set2") == (IsNew() ? "one=1" : "-") && second.CookiesFor("a.html") == (IsNew() ? "one=1; two=2" : "-"));
    StoreScene third(context, later.Get());
    Require(third.CookiesFor("set1") == "-" && third.CookiesFor("a.html") == "one=1");
    for (const auto policy : {kAlways, kOnlyFromMain, kExclusivelyFromMain, kUnknownPolicy}) {
        answers.Accept(CookieStoreOf(priv), policy);
        answers.Delete(CookieStoreOf(priv));
        answers.Take();
        Require(second.CookiesFor("set1") == "-" && second.CookiesFor("a.html") == "one=1");
        Require(first.CookiesFor("a.html") == (IsNew() ? "-" : "one=1"));
    }
    Forget(common);
}

void Put(const Owned& dataStore, const std::string& hostname, const std::string& cookie) {
    WKHTTPCookieStoreSetCookieForHostname(CookieStoreOf(dataStore), StringOf(hostname).Get(), StringOf(cookie).Get());
}

void TestCookiesOfProgram() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), other(WKWebsiteDataStoreCreateNonPersistentDataStore());
    Put(priv, "http://127.0.0.1/", "early=1");
    StoreScene scene(context, priv.Get());
    Require(scene.CookiesFor("a.html") == (Program() == ProgramSdk::Sdk800 ? "early=1" : "-"));
    Forget(priv.Get());

    struct Row {
        std::string hostname;
        std::string cookie;
        std::string sent;
        std::string sentDeep;
    };
    for (const auto& [hostname, cookie, sent, sentDeep] : {Row{server->root, "a=1", "a=1", "a=1"}, Row{"http://127.0.0.1", "a=1", "a=1", "a=1"}, Row{"http://127.0.0.1/", "a=1; path=/deep", "-", "a=1"}, Row{"http://127.0.0.1/deep/x.html", "a=1", "-", "a=1"},
             Row{"127.0.0.1", "a=1", "-", "-"}, Row{"", "a=1", "-", "-"}, Row{"http://127.0.0.1/", "", "-", "-"}, Row{"http://127.0.0.1/", "a=1; Max-Age=100", "a=1", "a=1"}, Row{"http://127.0.0.1/", "a=1; Max-Age=0", "-", "-"},
             Row{"http://127.0.0.1/", "a=1; HttpOnly", "-", "-"}, Row{"http://127.0.0.1/", "a=1; Secure", "-", "-"}, Row{"http://127.0.0.1/", "a=1; Domain=127.0.0.1", "a=1", "a=1"}, Row{"http://127.0.0.1/", "a=1; Domain=example.com", "-", "-"},
             Row{"http://127.0.0.1/", "a=1, b=2; c=3", "a=1, b=2", "a=1, b=2"}, Row{"http://127.0.0.1/", "a=\u00e4\u20ac", "a=\xe4?", "a=\xe4?"}}) {
        Put(priv, hostname, cookie);
        Put(other, hostname, "other=1");
        RunUntilIdle();
        PreciseSleepUs(2000);
        RequireText(scene.CookiesFor("a.html"), sent);
        RequireText(scene.CookiesFor("deep/a.html"), sentDeep);
        Forget(priv.Get());
    }

    Require(scene.CookiesFor("hidden") == "-");
    Put(priv, "http://127.0.0.1/", "one=mine");
    Put(priv, "http://127.0.0.1/", "two=mine");
    Require(scene.CookiesFor("a.html") == "one=hidden; two=mine");

    Answers answers;
    for (const auto& [policy, isStored] : {std::pair{kOnlyFromMain, true}, std::pair{kExclusivelyFromMain, false}, std::pair{kUnknownPolicy, true}, std::pair{kNever, false}}) {
        answers.Accept(CookieStoreOf(priv), policy);
        Put(priv, "http://127.0.0.1/", "three=" + std::to_string(policy));
        answers.Accept(CookieStoreOf(priv), kAlways);
        RunUntilIdle();
        Require((scene.CookiesFor("a.html").find("three=" + std::to_string(policy)) != std::string::npos) == isStored);
    }
    Forget(priv.Get());
    answers.Accept(CookieStoreOf(priv), kOnlyFromMain);
    Put(priv, "http://127.0.0.1/", "four=4");
    Require(scene.CookiesFor("a.html") == "-");

    const Owned late(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene waiting(context, late.Get());
    Put(late, "http://127.0.0.1/", "late=1");
    RequireText(waiting.CookiesFor("a.html"), IsNew() ? "-" : "late=1");

    Put(Owned(WKRetain(WKWebsiteDataStoreGetDefaultDataStore())), "http://127.0.0.1/", "five=5");
    RunUntilIdle();
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
}

void TestMaximumAge() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene scene(context, priv.Get());
    Require(scene.CookiesFor("a.html") == "-");
    const std::string past = "; Expires=Thu, 01 Jan 1970 00:00:00 GMT";
    struct Row {
        std::string attributes;
        bool isSent;
    };
    for (const auto& [attributes, isSent] : {Row{"Max-Age=3000abc" + past, true}, Row{"Max-Age= 3000 " + past, true}, Row{"Max-Age=+3000" + past, true}, Row{"Max-Age=3000.9" + past, true}, Row{"Max-Age=-1x", false}, Row{"Max-Age=0x10", false},
             Row{"Max-Age=", true}, Row{"Max-Age=" + past, false}, Row{"Max-Age=abc" + past, false}, Row{"Max-Age=+-5", true}, Row{"Max-Age=9223372036854775807", false}, Row{"Max-Age=9300000000000000", false}, Row{"Max-Age=9200000000000000", true}, Row{"Max-Age=9223372036854775808", true},
             Row{"Max-Age=9223372036854775808" + past, false}, Row{"Max-Age=-1x; Max-Age=", !IsOld()}}) {
        Put(priv, "http://127.0.0.1/", "a=1; " + attributes);
        RunUntilIdle();
        PreciseSleepUs(2000);
        RequireText(attributes + " " + scene.CookiesFor("a.html"), attributes + (isSent ? " a=1" : " -"));
        Forget(priv.Get());
    }
}

void TestCookiesWithoutName() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene scene(context, priv.Get());
    Require(scene.CookiesFor("nothing") == "-");
    RequireText(scene.CookiesFor("a.html"), IsOld() ? "=" : "-");
    Forget(priv.Get());
    struct Row {
        std::vector<std::string> cookies;
        std::string sentBefore600;
        std::string sent;
    };
    for (const auto& [cookies, sentBefore600, sent] : {Row{{"x"}, "=x", "x"}, Row{{"=x"}, "=x", "x"}, Row{{" = y "}, "=y", "y"}, Row{{"=a=b"}, "=a=b", "a=b"}, Row{{"="}, "=", "-"}, Row{{"; path=/"}, "=", "-"}, Row{{"\t"}, "=", "-"}, Row{{""}, "-", "-"},
             Row{{"a="}, "a=", "a="}, Row{{"x; Max-Age=-1"}, "-", "-"}, Row{{"x", "=y"}, "=y", "y"}, Row{{"x", "="}, "=", "x"}, Row{{"x", "=; Max-Age=-1"}, "-", "x"}, Row{{"x", "a=1"}, "=x; a=1", "x; a=1"}, Row{{"=__Secure-x"}, "=__Secure-x", "__Secure-x"}}) {
        for (const auto& cookie : cookies) Put(priv, "http://127.0.0.1/", cookie);
        RunUntilIdle();
        PreciseSleepUs(2000);
        RequireText(cookies.back() + " " + scene.CookiesFor("a.html"), cookies.back() + " " + (IsOld() ? sentBefore600 : sent));
        Forget(priv.Get());
    }
    Require(scene.CookiesFor("unnamed") == "-");
    RequireText(scene.CookiesFor("blank"), IsOld() ? "=x" : "x");
    RequireText(scene.CookiesFor("a.html"), IsOld() ? "=" : "x");
}

void TestCookieForAnotherHost() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene scene(context, priv.Get());
    const auto farRoot = "http://far.invalid" + server->root.substr(server->root.rfind(':'));
    Require(scene.CookiesFor("foreign") == "-" && scene.CookiesFor(farRoot + "a.html") == "-");
    Require(scene.CookiesFor(farRoot + "foreign") == "-" && scene.CookiesFor(farRoot + "a.html") == "far=1");
}

std::string Base64Of(std::string_view text) {
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    std::uint32_t bits = 0;
    int count = 0;
    for (const unsigned char byte : text) {
        bits = bits << 8 | byte;
        for (count += 8; count >= 6; count -= 6) encoded += letters[bits >> (count - 6) & 63];
    }
    if (count) encoded += letters[bits << (6 - count) & 63];
    encoded.resize((encoded.size() + 3) / 4 * 4, '=');
    return encoded;
}

void SetProxy(const Owned& dataStore, const char* address, const char* ignoredHosts) {
    const Owned addressRef(address ? WKURLCreateWithUTF8CString(address) : nullptr), hostsRef(ignoredHosts ? WKStringCreateWithUTF8CString(ignoredHosts) : nullptr);
    WKWebsiteDataStoreEnableCustomNetworkProxySettings(dataStore.Get(), addressRef.Get(), hostsRef.Get());
}

void TestProxy() {
    const auto host = server->root.substr(7, server->root.size() - 8), port = host.substr(host.find(':') + 1);
    const std::string remote = "http://example.invalid/b.html";
    server->ServeTarget(remote, {PageOf("<title>Far</title>", "Content-Type: text/html\r\nSet-Cookie: far=1\r\n")});
    server->ServeTarget(server->root + "a.html", {PageOf("<title>Through</title>")});
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), other(WKWebsiteDataStoreCreateNonPersistentDataStore());
    SetProxy(priv, server->root.c_str(), nullptr);
    StoreScene scene(context, priv.Get());
    Require(scene.RequestsFor(remote).front().starts_with("GET " + remote + " HTTP/1.1\r\n") && TitleOf(scene) == "Far" && scene.CookiesFor(remote) == "far=1");
    WKWebsiteDataStoreDisableNetworkProxySettings(priv.Get());
    RequirePart(scene.RunURL(remote), "\nfail CurlErrorDomain 6 ");

    struct Row {
        std::string proxy;
        const char* ignoredHosts;
        bool isUsed;
    };
    for (const auto& [proxy, ignoredHosts, isUsed] : {Row{server->root, nullptr, true}, Row{server->root, "example.invalid", true}, Row{server->root, "example.invalid,127.0.0.1", false}, Row{server->root, "*", false}, Row{host, nullptr, true},
             Row{"http://name:word@" + host, nullptr, true}, Row{"ftp://" + host, nullptr, false}, Row{"file:///a", nullptr, false}, Row{"", nullptr, false}}) {
        SetProxy(priv, proxy.empty() ? nullptr : proxy.c_str(), ignoredHosts);
        const auto requests = scene.RequestsFor("a.html");
        Require(requests.size() == 1 && requests.front().starts_with((isUsed ? "GET " + server->root : "GET /") + "a.html HTTP/1.1\r\n") && LineOf(requests.front(), "Proxy-Authorization") == "-");
        Require(TitleOf(scene) == (isUsed ? "Through" : "A"));
    }
    const auto known = "http://far.invalid:" + port + "/a.html";
    for (const char* const ignoredHosts : {static_cast<const char*>(nullptr), "far.invalid"}) {
        SetProxy(priv, ("http://proxy.invalid:" + port).c_str(), ignoredHosts);
        Require(scene.RequestsFor(known).front().starts_with("GET " + (ignoredHosts ? "/a.html" : known) + " HTTP/1.1\r\nHost: far.invalid:" + port + "\r\n"));
    }
    SetProxy(priv, server->root.c_str(), nullptr);
    {
        const Owned unused(WKWebsiteDataStoreCreateNonPersistentDataStore());
        Require(scene.RequestsFor("a.html").front().starts_with("GET " + server->root));
    }
    Require(scene.RequestsFor("a.html").front().starts_with(Program() == ProgramSdk::Sdk800 ? "GET /" : "GET " + server->root));
    SetProxy(priv, "http://127.0.0.1:0/", nullptr);
    RequirePart(scene.RunURL("a.html"), "\nfail CurlErrorDomain 7 ");
    WKWebsiteDataStoreEnableDefaultNetworkProxySettings(priv.Get());
    Require(scene.RequestsFor("a.html").front().starts_with("GET /a.html HTTP/1.1\r\n"));

    const auto refusal = PageOf("<title>Name?</title>", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"x\"\r\n", "407 Proxy Authentication Required");
    server->ServeTarget(remote, {refusal, PageOf("<title>Far</title>")});
    SetProxy(priv, ("http://na%20me:wo%3Ard@" + host).c_str(), nullptr);
    auto requests = scene.RequestsFor(remote);
    Require(requests.size() == 2 && LineOf(requests[0], "Proxy-Authorization") == "-" && LineOf(requests[1], "Proxy-Authorization") == "Basic bmEgbWU6d286cmQ=" && TitleOf(scene) == "Far");
    Require(LineOf(scene.RequestsFor(remote).front(), "Proxy-Authorization") == "Basic bmEgbWU6d286cmQ=");
    struct SignInRow {
        const char* spelled;
        const char* meant;
    };
    for (const auto& [spelled, meant] : {SignInRow{"name:p%40ss", "name:p@ss"}, SignInRow{"name:p%2540ss", "name:p@ss"}, SignInRow{"name:p%252540ss", "name:p@ss"}, SignInRow{"name:p%25252540ss", "name:p%40ss"}, SignInRow{"name:p%0zss", "name:p%0zss"},
             SignInRow{"name:%2F%3F%23%5C%25", "name:/?#\\%"}, SignInRow{"na%40me:word", "na@me:word"}, SignInRow{"na%3Ame:%C3%A9", "na:me:\xc3\xa9"}}) {
        server->ServeTarget(remote, {refusal, PageOf("<title>Far</title>")});
        SetProxy(priv, ("http://" + std::string(spelled) + "@" + host).c_str(), nullptr);
        RequireText(LineOf(scene.RequestsFor(remote).back(), "Proxy-Authorization"), "Basic " + Base64Of(meant));
    }
    for (const auto* const spelled : {"name:p%09ss", "name:p%0A%0Dss"}) {
        server->ServeTarget(remote, {refusal, PageOf("<title>Far</title>")});
        SetProxy(priv, ("http://" + std::string(spelled) + "@" + host).c_str(), nullptr);
        RequireText(LineOf(scene.RequestsFor(remote).back(), "Proxy-Authorization"), "Basic " + Base64Of("name:pss"));
    }
    for (const auto& spelled : {std::string("name:p%01ss"), std::string("name:p%2501ss"), std::string("name:p%252501ss"), std::string("name:p%1F"), std::string("name:%2509"), std::string("na%01me"), std::string("name:p%00ss"), host + "%00:word"}) {
        SetProxy(priv, ("http://" + spelled + "@" + host).c_str(), "127.0.0.2");
        server->TakeRequests();
        RequirePart(scene.RunURL("a.html"), "\nfail CurlErrorDomain 5 ");
        Require(server->TakeRequests().empty());
        SetProxy(priv, ("http://" + spelled + "@" + host).c_str(), "127.0.0.1");
        Require(scene.RequestsFor("a.html").front().starts_with("GET /a.html HTTP/1.1\r\n"));
    }
    const auto choice = PageOf("", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"x\"\r\nProxy-Authenticate: Digest realm=\"x\", nonce=\"y\"\r\n", "407 Proxy Authentication Required");
    for (const auto& [spelled, meant] : {SignInRow{"name:word", "name"}, SignInRow{"na%3Ame:word", "na"}}) {
        server->ServeTarget(remote, {choice, PageOf("<title>Far</title>")});
        SetProxy(priv, ("http://" + std::string(spelled) + "@" + host).c_str(), nullptr);
        requests = scene.RequestsFor(remote);
        Require(requests.size() == 2 && LineOf(requests[1], "Proxy-Authorization").starts_with("Digest username=\"" + std::string(meant) + "\"") && LineOf(scene.RequestsFor(remote).front(), "Proxy-Authorization") == "-");
    }
    server->ServeTarget(remote, {refusal});
    SetProxy(priv, server->root.c_str(), nullptr);
    requests = scene.RequestsFor(remote);
    Require(requests.size() == 1 && TitleOf(scene) == "Name?");

    StoreScene second(context, other.Get());
    Require(second.RequestsFor("a.html").front().starts_with("GET /a.html HTTP/1.1\r\n"));
    Require(scene.RequestsFor("a.html").front().starts_with("GET /a.html HTTP/1.1\r\n"));
    if (!IsOld()) return;
    for (const bool startsWithProxy : {false, true}) {
        const Owned fresh(WKContextCreate()), through(WKWebsiteDataStoreCreateNonPersistentDataStore()), direct(WKWebsiteDataStoreCreateNonPersistentDataStore());
        SetProxy(through, server->root.c_str(), nullptr);
        StoreScene first(fresh, through.Get()), last(fresh, direct.Get());
        WKWebsiteDataStoreSetAdditionalRootCA((startsWithProxy ? through : direct).Get(), StringOf("none").Get());
        Require(first.RequestsFor("a.html").front().starts_with(startsWithProxy ? "GET /a.html HTTP/1.1\r\n" : "GET " + server->root + "a.html HTTP/1.1\r\n"));
    }
}

std::string ReloadedRequest(StoreScene& scene, void (APS5_VABI* reload)(const void*) = &WKPageReload) {
    server->TakeRequests();
    reload(scene.page);
    RequirePart(scene.Wait(), "\nfinish");
    const auto requests = server->TakeRequests();
    Require(requests.size() == 1);
    return requests.front();
}

void TestReloadsOfStores() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene common(context, nullptr), shown(context, priv.Get());
    const auto partsOf = [](const std::string& request) { return LineOf(request, "Cookie") + " | " + LineOf(request, "Cache-Control"); };
    Require(common.CookiesFor("set1") == "-" && shown.CookiesFor("set2") == "-");
    RequireText(partsOf(ReloadedRequest(shown)), "two=2 | -");
    RequireText(partsOf(ReloadedRequest(common)), "one=1 | -");
    RequireText(partsOf(shown.RequestsFor("set2").front()), "two=2 | max-age=0");
    RequireText(partsOf(ReloadedRequest(shown)), "two=2 | max-age=0");
    WKPageTerminate(shown.page);
    RequireText(LineOf(ReloadedRequest(shown), "Cookie"), "two=2");
    WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(CookieStoreOf(priv), kNever, nullptr, nullptr);
    RunUntilIdle();
    RequireText(LineOf(ReloadedRequest(shown), "Cookie"), "-");
    Forget(priv.Get());
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
}

void TestReloadsInPrimaryStore() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), later(WKWebsiteDataStoreCreateNonPersistentDataStore());
    WKContextSetPrimaryWebsiteDataStore(context.Get(), priv.Get());
    StoreScene scene(context, nullptr);
    Require(scene.CookiesFor("set1") == "-");
    WKContextSetPrimaryWebsiteDataStore(context.Get(), later.Get());
    for (const bool hasEnded : {false, true}) {
        if (hasEnded) WKPageTerminate(scene.page);
        RequireText(LineOf(ReloadedRequest(scene), "Cookie"), "one=1");
    }
    Forget(IsOld() ? priv.Get() : WKWebsiteDataStoreGetDefaultDataStore());
    RequireText(LineOf(ReloadedRequest(scene), "Cookie"), "-");
    Forget(IsOld() ? priv.Get() : WKWebsiteDataStoreGetDefaultDataStore());
}

void TestReloadsThroughProxy() {
    const std::string remote = "http://example.invalid/b.html", line = "GET " + remote + " HTTP/1.1\r\n";
    server->ServeTarget(remote, {PageOf("<title>Far</title>", "Content-Type: text/html\r\nSet-Cookie: far=1\r\n")});
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    SetProxy(priv, server->root.c_str(), nullptr);
    StoreScene scene(context, priv.Get());
    const auto partsOf = [&line](const std::string& request) { return (request.starts_with(line) ? "proxy " : "direct ") + LineOf(request, "Cookie") + " " + LineOf(request, "Cache-Control") + " " + LineOf(request, "Pragma"); };
    RequireText(partsOf(scene.RequestsFor(remote).front()), "proxy - - -");
    RequireText(partsOf(ReloadedRequest(scene, &WKPageReloadFromOrigin)), IsNew() ? "proxy far=1 no-cache no-cache" : "proxy far=1 - -");
    RequireText(partsOf(scene.RequestsFor(remote).front()), "proxy far=1 no-cache no-cache");
    WKPageTerminate(scene.page);
    Require(ReloadedRequest(scene, &WKPageReloadFromOrigin).starts_with(line) && TitleOf(scene) == "Far");
    WKWebsiteDataStoreDisableNetworkProxySettings(priv.Get());
    WKPageReloadFromOrigin(scene.page);
    RequirePart(scene.Wait(), "\nfail CurlErrorDomain 6 ");
}

void TestTunnel() {
    const std::string remote = "https://example.invalid/b.html";
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    SetProxy(priv, server->root.c_str(), nullptr);
    StoreScene scene(context, priv.Get());
    server->ServeTarget("example.invalid:443", {PageOf("<title>No</title>", "Content-Type: text/html\r\n", "403 Forbidden")});
    server->TakeRequests();
    RequirePart(scene.RunURL(remote), IsNew() ? "\nfail CurlErrorDomain 56 " : "\nfail CurlErrorDomain 23 ");
    Require(server->TakeRequests().front().starts_with("CONNECT example.invalid:443 HTTP/1.1\r\n"));
    scene.RunURL("https://far.invalid/");
    Require(server->TakeRequests().front().starts_with("CONNECT far.invalid:443 HTTP/1.1\r\n"));
    server->ServeTarget("example.invalid:443", {PageOf("<title>Name?</title>", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"x\"\r\n", "407 Proxy Authentication Required")});
    const auto events = scene.RunURL(remote);
    if (IsOld()) RequirePart(events, "\nfail CurlErrorDomain 23 ");
    else RequirePart(events, "\nresponse shown");
    server->ServeTarget("example.invalid:443", {{"HTTP/1.1 200 Connection established\r\n\r\n"}});
    const auto broken = scene.RunURL(remote);
    RequirePart(broken, "\nfail CurlErrorDomain 35 ");
    Require((broken.find("\nresponse not shown") == std::string::npos) == IsNew());
}

void TestListeners() {
    server->Serve("tomoved", {RedirectTo("/a.html")});
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore()), configured = ConfiguredStore();
    for (const auto& [dataStore, isPrivate] : {std::pair{priv.Get(), true}, std::pair{configured.Get(), false}}) {
        StoreScene scene(context, dataStore);
        scene.ListenToHistory();
        scene.ListenToDiagnostics();
        const auto events = scene.RunURL("tomoved");
        for (const auto* const part : {"\nnavigated ", "\nredirected ", "\nlog "}) Require((events.find(part) == std::string::npos) == isPrivate);
        RequirePart(events, "\ntitle A of tomoved");
        WKContextSetHistoryClient(context.Get(), nullptr);
    }
}

void TestPrimaryStore() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    WKContextSetPrimaryWebsiteDataStore(context.Get(), priv.Get());
    StoreScene scene(context, nullptr), common(context, WKWebsiteDataStoreGetDefaultDataStore());
    Require(scene.CookiesFor("set1") == "-" && common.CookiesFor("a.html") == (IsOld() ? "-" : "one=1") && scene.CookiesFor("a.html") == "one=1");
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
    Forget(priv.Get());
    const auto host = StringOf("http://127.0.0.1/"), value = StringOf("managed=1");
    if (!IsOld()) {
        RequireText(Stopped([&] { WKContextGetCookieManager(context.Get()); }), "WKContextGetCookieManager: a program for 6.00 or later not implemented");
        RequireText(Stopped([&] { WKCookieManagerSetCookieForHostname(context.Get(), host.Get(), value.Get()); }), "WKCookieManagerSetCookieForHostname: a program for 6.00 or later not implemented");
        RequireText(Stopped([&] { WKCookieManagerSetStorageAccessAPIEnabled(context.Get(), true); }), "WKCookieManagerSetStorageAccessAPIEnabled: a program for 6.00 or later not implemented");
        return;
    }
    const auto* const manager = WKContextGetCookieManager(context.Get());
    Require(manager == WKContextGetCookieManager(context.Get()) && WKGetTypeID(manager) == NKWebKit::TypeID(NKWebKit::ObjectType::CookieManager));
    WKCookieManagerSetStorageAccessAPIEnabled(manager, true);
    WKCookieManagerSetCookieForHostname(manager, host.Get(), value.Get());
    Require(common.CookiesFor("a.html") == "managed=1" && scene.CookiesFor("a.html") == "-");
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
}

template <typename TCalls>
void OnAnotherThread(TCalls&& calls) {
    std::thread(std::forward<TCalls>(calls)).join();
}

void TestCallsOfAnotherThread() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene scene(context, priv.Get());
    Answers answers;
    Require(scene.CookiesFor("set1") == "-");
    OnAnotherThread([&] { answers.Delete(CookieStoreOf(priv)); });
    Require(answers.Now().empty() && answers.Take() == "deleted " && scene.CookiesFor("a.html") == "-");
    OnAnotherThread([&] { Put(priv, "http://127.0.0.1/", "x=1"); });
    Require(scene.CookiesFor("a.html") == "x=1");

    OnAnotherThread([&] { answers.Accept(CookieStoreOf(priv), kNever); });
    answers.Accept(CookieStoreOf(priv), kAlways);
    Require(answers.Take() == "accepted accepted " && scene.CookiesFor("set1") == (IsOld() ? "x=1" : "-"));
    Require(scene.CookiesFor("a.html") == (IsOld() ? "x=1; one=1" : "-"));
    answers.Accept(CookieStoreOf(priv), kNever);
    OnAnotherThread([&] { answers.Accept(CookieStoreOf(priv), kAlways); });
    Require(answers.Take() == "accepted accepted " && scene.CookiesFor("a.html").starts_with("x=1"));
    OnAnotherThread([&] { answers.Accept(CookieStoreOf(priv), kAlways); });
    answers.Delete(CookieStoreOf(priv));
    Require(answers.Take() == "deleted accepted ");

    const std::string remote = "http://example.invalid/b.html";
    server->ServeTarget(remote, {PageOf("<title>Far</title>")});
    OnAnotherThread([&] { SetProxy(priv, server->root.c_str(), nullptr); });
    RequirePart(scene.RunURL(remote), "\nfinish");
    OnAnotherThread([&] { WKWebsiteDataStoreDisableNetworkProxySettings(priv.Get()); });
    RequirePart(scene.RunURL(remote), "\nfail CurlErrorDomain 6 ");

    OnAnotherThread([&] {
        const void* kept;
        {
            const Owned released(WKWebsiteDataStoreCreateNonPersistentDataStore());
            kept = WKRetain(CookieStoreOf(released));
            answers.Delete(kept, "first");
        }
        answers.Delete(kept, "second");
        WKRelease(kept);
    });
    const auto now = answers.Now(), then = answers.Take();
    Require(IsOld() ? now.empty() && then == "first second " : now == "second elsewhere " && then == "first ");
}

void AnswerFirstRequest(bool turns, std::chrono::milliseconds arrival) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (server->TakeRequests().empty()) {
        Require(std::chrono::steady_clock::now() < end);
        if (turns) TurnOnce();
        WaitShortly();
    }
    server->SendRest(arrival);
}

void TestLateAnswers() {
    for (const auto& answer : {PageOf("<title>Late</title>"), RedirectTo("/a.html"), Reply{"none\r\n\r\n"}}) {
        server->Serve("late", {{"", false, answer.text}});
        const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
        StoreScene inside(context, priv.Get()), outside(context, priv.Get());
        server->TakeRequests();
        inside.onStart = [&](Scene& scene) {
            TurnOnce();
            AnswerFirstRequest(false, 50ms);
            static_cast<NetworkScene&>(scene).EndAndLoad("b.html");
            for (int turn = 0; turn < 10; ++turn) TurnOnce();
        };
        inside.LoadURL("late");
        inside.RunUntil({"\nfinish"});
        Require(TitleOf(inside) == "B");
        server->TakeRequests();
        outside.LoadURL("late");
        AnswerFirstRequest(true, 50ms);
        OnAnotherThread([&] { outside.EndAndLoad("b.html"); });
        outside.RunUntil({"\nfinish"});
        Require(TitleOf(outside) == "B" && outside.events.find("\nfail") == std::string::npos);
    }
}

void TestCookiesOfLateAnswers() {
    const auto set = std::string("Content-Type: text/html\r\nSet-Cookie: late=1\r\n");
    const auto page = PageOf("<title>Late</title>", set), redirect = RedirectTo("/a.html", "Set-Cookie: late=1\r\n");
    using End = decltype(&WKPageClose);
    for (const auto& [answer, isReleased] : {std::pair{page, false}, std::pair{page, true}, std::pair{redirect, true}}) {
        server->Serve("late", {{"", false, answer.text}});
        for (const End end : {End(&WKPageTerminate), End(&WKPageClose), End(&WKPageStopLoading), End(nullptr)}) {
            std::string cookies = "-";
            for (auto wait = 10ms; cookies == "-" && wait < 10s; wait *= 4) {
                const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
                StoreScene next(context, priv.Get());
                std::optional<StoreScene> ended(std::in_place, context, priv.Get());
                server->TakeRequests();
                ended->LoadURL("late");
                AnswerFirstRequest(true, wait);
                if (end) end(ended->page);
                if (isReleased) ended.reset();
                cookies = next.CookiesFor("a.html");
            }
            Require(cookies == "late=1");
        }
    }
}

void TestBusyThreads() {
    const Owned context(WKContextCreate()), priv(WKWebsiteDataStoreCreateNonPersistentDataStore());
    StoreScene scene(context, priv.Get()), common(context, nullptr);
    constexpr std::size_t kRounds = 200;
    Answers answers;
    std::atomic<bool> isDone{false};
    std::thread caller([&] {
        for (std::size_t round = 0; round < kRounds; ++round) {
            const Owned made(WKWebsiteDataStoreCreateNonPersistentDataStore()), configured = ConfiguredStore(), shared(WKRetain(priv.Get())), other(WKContextCreate());
            for (const auto* const dataStore : {&made, &configured, &shared}) {
                Put(*dataStore, "http://127.0.0.1/", "busy=" + std::to_string(round));
                answers.Accept(CookieStoreOf(*dataStore), kAlways);
                SetProxy(*dataStore, "ftp://127.0.0.1/", "*");
                WKWebsiteDataStoreSetAdditionalRootCA(dataStore->Get(), StringOf("none").Get());
                WKWebsiteDataStoreEnableDefaultNetworkProxySettings(dataStore->Get());
                answers.Delete(CookieStoreOf(*dataStore));
            }
            WKContextSetPrimaryWebsiteDataStore(other.Get(), made.Get());
        }
        isDone = true;
    });
    while (!isDone) {
        RequirePart(scene.RunURL("set1"), "\nfinish");
        RequirePart(common.RunURL("set2"), "\nfinish");
    }
    caller.join();
    const auto text = answers.Take();
    std::size_t answered = 0;
    for (const auto letter : text) answered += letter == ' ';
    Require(answered == kRounds * 6 && text.find("elsewhere") == std::string::npos);
    Forget(priv.Get());
    Forget(WKWebsiteDataStoreGetDefaultDataStore());
}

void TestFreesOnMainThread() {
    using namespace NKWebKit;
    const auto name = WtfAbi::MakeString(u"kept");
    const auto references = name.impl->refCount;
    auto proxy = std::make_unique<NetworkProcessProxy>();
    for (const std::uint64_t session : {2, 3}) {
        proxy->AddSession({session, false, {}, {}, {}});
        proxy->Send([&name, session](NetworkProcess& process) {
            WebCoreAbi::Cookie cookie;
            cookie.name = name;
            cookie.domain = name;
            process.Session(session)->Cookies().addCookie(cookie, ParseURL("http://kept/").url);
        });
    }
    proxy->Send([](NetworkProcess& process) { process.DidReceiveResponse(4, "http://kept/", {}); });
    RunUntilIdle();
    const auto ofBoth = name.impl->refCount;
    proxy->RemoveSession(3);
    RunUntilIdle();
    const auto held = name.impl->refCount;
    Require(ofBoth > held && held > references);
    OnAnotherThread([&] { proxy = nullptr; });
    Require(name.impl->refCount == held);
    RunUntilIdle();
    Require(name.impl->refCount == references);
}

}  // namespace

int main() {
    const Environment addresses("ANYPS5_DNS_OVERRIDE", "far.invalid=127.0.0.1,proxy.invalid=127.0.0.1");
    RunNetworkTests({&ServeCookies, &TestObjects, &TestStores, &TestSingleWebProcess, &TestAnswers, &TestAcceptPolicy, &TestCookiesOfProgram, &TestMaximumAge, &TestCookiesWithoutName, &TestCookieForAnotherHost, &TestProxy, &TestReloadsOfStores, &TestReloadsInPrimaryStore, &TestReloadsThroughProxy, &TestTunnel, &TestListeners, &TestPrimaryStore, &TestCallsOfAnotherThread, &TestLateAnswers, &TestCookiesOfLateAnswers, &TestBusyThreads, &TestFreesOnMainThread});
}
