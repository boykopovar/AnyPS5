#include "prx/libSceNKWebKit/tests/InspectorTestSupport.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

using namespace InspectorTest;
using NKWebKit::InspectorAbi::CallbackBase;
using NKWebKit::InspectorAbi::ProtocolErrorCode;
using NKWebKit::InspectorAbi::SupplementalBackendDispatcher;
using NKWebKit::InspectorAbi::SupplementalBackendDispatcherVtable;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;

static_assert(std::is_same_v<decltype(&_ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE), void (APS5_VABI*)(BackendDispatcher*, const String&)>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE), void (APS5_VABI*)(BackendDispatcher*, ProtocolErrorCode, const String&)>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE), void (APS5_VABI*)(BackendDispatcher*, const String&, SupplementalBackendDispatcher*)>);
static_assert(std::is_same_v<decltype(&_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv), bool (APS5_VABI*)(const CallbackBase*)>);

void Report(Session& session, ProtocolErrorCode code, const String& message) {
    _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(session.backend, code, message);
}

void SendPending(Session& session) {
    _ZN9Inspector17BackendDispatcher17sendPendingErrorsEv(session.backend);
}

struct Recorder {
    SupplementalBackendDispatcher base;
    Session* session;
    std::vector<std::string> calls;
    int depth{0};

    Recorder(Session& owner, std::string_view domain) : base{}, session(&owner) {
        _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(&base, *owner.backend);
        Require(base.refCount == 1 && base.backendDispatcher == owner.backend);
        base.vtable = &Vtable;
        const String name = Make(domain);
        _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(owner.backend, name, &base);
    }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    ~Recorder() { _ZN9Inspector29SupplementalBackendDispatcherD2Ev(&base); }

    std::string TakeCalls() {
        std::string text;
        for (const std::string& call : std::exchange(calls, {})) text += (text.empty() ? "" : "|") + call;
        return text;
    }

    static void APS5_VABI Unexpected(SupplementalBackendDispatcher*) { Require(false); }
    static void APS5_VABI Receive(SupplementalBackendDispatcher* self, std::int64_t requestId, const String& method, Ref<Object>&& message);
    static const SupplementalBackendDispatcherVtable Vtable;
};

const SupplementalBackendDispatcherVtable Recorder::Vtable = {&Unexpected, &Unexpected, &Receive};

void APS5_VABI Recorder::Receive(SupplementalBackendDispatcher* self, std::int64_t requestId, const String& method, Ref<Object>&& message) {
    Recorder& recorder = *reinterpret_cast<Recorder*>(self);
    Session& session = *recorder.session;
    const std::string name = Read(method.impl);
    Require(message->refCount == 1 && message->valueType == NKWebKit::JsonAbi::ValueType::Object);
    recorder.calls.push_back(std::to_string(requestId) + " " + name + " " + std::to_string(message->order.size));
    if (name == "one") Report(session, ProtocolErrorCode::ServerError, Make("server"));
    if (name == "two") {
        Report(session, ProtocolErrorCode::ParseError, Make("first"));
        Report(session, ProtocolErrorCode::InternalError, Make("second"));
    }
    if (name == "flush") {
        Report(session, ProtocolErrorCode::ServerError, Make("early"));
        SendPending(session);
        Require(!session.backend->errorCount && !session.backend->errors && !session.backend->errorCapacity);
    }
    if (name == "nested" && recorder.depth < 1) {
        ++recorder.depth;
        Report(session, ProtocolErrorCode::ServerError, Make("outer"));
        _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, Make("{\"id\":77,\"method\":\"Fake.nested\"}"));
        --recorder.depth;
        Require(session.backend->currentRequestId.hasValue && session.backend->currentRequestId.value == requestId);
        Report(session, ProtocolErrorCode::ServerError, Make("after"));
    }
    if (name == "broken") _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, Make("{"));
}

const std::string NotJson = ErrorResponse({{-32700, "Message must be in JSON format"}}, "null");
const std::string NotObject = ErrorResponse({{-32600, "Message must be a JSONified object"}}, "null");
const std::string NoId = ErrorResponse({{-32600, "'id' property was not found"}}, "null");
const std::string BadId = ErrorResponse({{-32600, "The type of 'id' property must be integer"}}, "null");
const std::string BadFormat = ErrorResponse({{-32600, "The 'method' property was formatted incorrectly. It should be 'Domain.method'"}}, "1");
const std::string BadMethod = ErrorResponse({{-32600, "The type of 'method' property must be string"}}, "1");

std::string NoMethod(std::string_view id) {
    return ErrorResponse({{-32600, "'method' property wasn't found"}}, id);
}

struct Case {
    const char* message;
    std::string calls;
    std::string response;
};

const Case Cases[] = {
    {"", "", NotJson},
    {" ", "", NotJson},
    {"{", "", NotJson},
    {"{} x", "", NotJson},
    {"{'id':1}", "", NotJson},
    {"null", "", NotObject},
    {"true", "", NotObject},
    {"5", "", NotObject},
    {"\"{}\"", "", NotObject},
    {"[{}]", "", NotObject},
    {"{}", "", NoId},
    {" {} ", "", NoId},
    {"{\"Id\":1}", "", NoId},
    {"{\"id\":null}", "", BadId},
    {"{\"id\":\"1\"}", "", BadId},
    {"{\"id\":true}", "", BadId},
    {"{\"id\":{}}", "", BadId},
    {"{\"id\":[1]}", "", BadId},
    {"{\"id\":1}", "", NoMethod("1")},
    {"{\"id\":1.9}", "", NoMethod("1")},
    {"{\"id\":-7}", "", NoMethod("-7")},
    {"{\"id\":0}", "", NoMethod("0")},
    {"{\"id\":2147483647}", "", NoMethod("2147483647")},
    {"{\"id\":1,\"method\":null}", "", BadMethod},
    {"{\"id\":1,\"method\":5}", "", BadMethod},
    {"{\"id\":1,\"method\":{}}", "", BadMethod},
    {"{\"id\":1,\"method\":\"\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"Fake\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"Fake.\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\".\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\".x\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"Fake.x.y\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"Fake..x\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"Fake.x.\"}", "", BadFormat},
    {"{\"id\":1,\"method\":\"fake.x\"}", "", ErrorResponse({{-32601, "'fake' domain was not found"}}, "1")},
    {"{\"id\":1,\"method\":\"\\u0416.x\"}", "", ErrorResponse({{-32601, "'\\u0416' domain was not found"}}, "1")},
    {"{\"id\":1,\"method\":\"A\\\"b.x\"}", "", ErrorResponse({{-32601, "'A\\\"b' domain was not found"}}, "1")},
    {"{\"id\":1,\"method\":\"Fake.ok\"}", "1 ok 2", "<none>"},
    {"{\"method\":\"Fake.ok\",\"id\":1}", "1 ok 2", "<none>"},
    {"{\"id\":1,\"method\":\"Fake.\\u0416\"}", "1 <416> 2", "<none>"},
    {"{\"id\":1,\"id\":2,\"method\":\"Fake.ok\",\"method\":\"Fake.last\"}", "2 last 2", "<none>"},
    {"{\"id\":1,\"method\":\"Fake.ok\",\"params\":{\"a\":[1]}}", "1 ok 3", "<none>"},
    {"{\"id\":-5,\"method\":\"Fake.one\"}", "-5 one 2", ErrorResponse({{-32000, "server"}}, "-5")},
    {"{\"id\":6,\"method\":\"Fake.two\"}", "6 two 2", ErrorResponse({{-32700, "first"}, {-32603, "second"}}, "6")},
    {"{\"id\":6,\"method\":\"Fake.flush\"}", "6 flush 2", ErrorResponse({{-32000, "early"}}, "6")},
    {"{\"id\":6,\"method\":\"Fake.broken\"}", "6 broken 2", NotJson},
};

struct ParserCase {
    const char* value;
    bool isAccepted;
};

const ParserCase ParserCases[] = {
    {"null", true},
    {"nulx", true},
    {"nxll", false},
    {"tru", false},
    {"true", true},
    {"falsy", true},
    {"faxse", false},
    {"-0", true},
    {"-", false},
    {"07", false},
    {"+7", false},
    {".7", false},
    {"7.", false},
    {"7.5", true},
    {"1e5", true},
    {"1E+2", true},
    {"1e", false},
    {"0x10", false},
    {"\"\\x41\\v\\/\\b\\f\\n\\r\\t\\\\\\\"\"", true},
    {"\"\\q\"", false},
    {"\"\\u12\"", false},
    {"\"\\u12G4\"", false},
    {"\"\\x4\"", false},
    {"\"\\ud83d\\ude00\"", true},
    {"\"a\tb\"", true},
    {"\v7", true},
    {"7\f", true},
    {"\0167", false},
    {"\b7", false},
    {"\"open", false},
    {"[1,2,]", false},
    {"[1 2]", false},
    {"[,]", false},
    {"[]", true},
    {"[ 1 , 2 ]", true},
    {"{\"a\":1,}", false},
    {"{\"a\" 1}", false},
    {"{a:1}", false},
    {"{\"\":1}", true},
};

void TestDispatch() {
    for (const bool isWide : {false, true}) {
        Session session;
        Recorder recorder(session, "Fake");
        for (const Case& entry : Cases) {
            context = entry.message;
            const std::string_view text = entry.message;
            const String message = isWide ? MakeWide(std::u16string(text.begin(), text.end())) : Make(text);
            _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, message);
            RequireText(recorder.TakeCalls(), entry.calls);
            RequireText(session.TakeMessage(), entry.response);
            Require(session.backend->refCount == 2 && !session.backend->currentRequestId.hasValue && !session.backend->errorCount);
        }
    }
}

void TestParser() {
    Session session;
    Recorder recorder(session, "Fake");
    for (const ParserCase& entry : ParserCases) {
        context = entry.value;
        const std::string response = session.Dispatch("{\"id\":7,\"method\":\"Fake.ok\",\"p\":" + std::string(entry.value) + "}");
        RequireText(recorder.TakeCalls(), entry.isAccepted ? "7 ok 3" : "");
        RequireText(response, entry.isAccepted ? "<none>" : NotJson);
    }
    for (const auto& [depth, isAccepted] : {std::pair(999, true), std::pair(1000, true), std::pair(1001, false), std::pair(50000, false)}) {
        context = "depth " + std::to_string(depth);
        const std::string response = session.Dispatch("{\"id\":7,\"method\":\"Fake.ok\",\"p\":" + std::string(depth, '[') + std::string(depth, ']') + "}");
        RequireText(recorder.TakeCalls(), isAccepted ? "7 ok 3" : "");
        RequireText(response, isAccepted ? "<none>" : NotJson);
    }
    const std::string domain(200000, 'd');
    context = "long domain";
    RequireText(session.Dispatch("{\"id\":7,\"method\":\"" + domain + ".x\"}"), ErrorResponse({{-32601, "'" + domain + "' domain was not found"}}, "7"));
    const String none;
    _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, none);
    RequireText(session.TakeMessage(), NotJson);
}

void TestProgramVersions() {
    struct IdCase {
        const char* text;
        const char* wide;
        const char* wideReply;
        const char* narrow;
    };
    const IdCase cases[] = {
        {"7", "7", "7", "7"},
        {"-2147483648", "-2147483648", "-2147483648", "-2147483648"},
        {"2147483648", "2147483648", "-2147483648", "-2147483648"},
        {"-2147483649", "-2147483649", "2147483647", "-2147483648"},
        {"4294967301.9", "4294967301", "5", "-2147483648"},
        {"1e19", "-9223372036854775808", "0", "-2147483648"},
    };
    for (const std::uint32_t version : {0U, 0x02300000U, 0x03000000U, 0x04000000U, 0x05000000U, 0x05ffffffU, 0x06000000U, 0x08ffffffU, 0x09000000U, 0x13400000U}) {
        ProgramSdkVersion::Set(version);
        const bool isWide = version && version < 0x06000000;
        Session session;
        Recorder recorder(session, "Fake");
        for (const IdCase& entry : cases) {
            context = std::string(entry.text) + " for SDK version " + std::to_string(version >> 24);
            const std::string reply = isWide ? entry.wideReply : entry.narrow;
            const std::string message = "{\"id\":" + std::string(entry.text);
            RequireText(session.Dispatch(message + "}"), NoMethod(reply));
            RequireText(session.Dispatch(message + ",\"method\":\"Fake.one\"}"), ErrorResponse({{-32000, "server"}}, reply));
            RequireText(recorder.TakeCalls(), std::string(isWide ? entry.wide : entry.narrow) + " one 2");
        }
        RequireText(session.Dispatch("{\"id\":\"7\"}"), BadId);
    }
    ProgramSdkVersion::Set(0);
}

void TestNestedDispatch() {
    context = "nested";
    Session session;
    Recorder recorder(session, "Fake");
    _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, Make("{\"id\":6,\"method\":\"Fake.nested\"}"));
    RequireText(recorder.TakeCalls(), "6 nested 2|77 nested 2");
    Require(session.channel.messages.size() == 2);
    RequireText(session.channel.messages[0], ErrorResponse({{-32000, "outer"}}, "77"));
    RequireText(session.channel.messages[1], ErrorResponse({{-32000, "after"}}, "6"));
}

struct LastOwner {
    SupplementalBackendDispatcher base;
    BackendDispatcher* backend;

    static void APS5_VABI Unexpected(SupplementalBackendDispatcher*) { Require(false); }
    static void APS5_VABI Receive(SupplementalBackendDispatcher* self, std::int64_t, const String&, Ref<Object>&&) {
        BackendDispatcher& backend = *reinterpret_cast<LastOwner*>(self)->backend;
        _ZN9Inspector29SupplementalBackendDispatcherD2Ev(self);
        Require(backend.refCount == 2);
        --backend.refCount;
        _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(&backend, ProtocolErrorCode::ServerError, Make("last"));
    }
    static const SupplementalBackendDispatcherVtable Vtable;
};

const SupplementalBackendDispatcherVtable LastOwner::Vtable = {&Unexpected, &Unexpected, &Receive};

void TestLastReference() {
    context = "last reference";
    Channel channel{{ChannelVtable}, {}};
    const FrontendRouterRef router = _ZN9Inspector14FrontendRouter6createEv();
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(router.ptr, &channel.base);
    auto* const backend = static_cast<BackendDispatcher*>(_ZN3WTF16fastZeroedMallocEm(sizeof(BackendDispatcher)));
    backend->refCount = 1;
    backend->frontendRouter = router.ptr;
    ++router.ptr->refCount;
    LastOwner owner{{}, backend};
    _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(&owner.base, *backend);
    owner.base.vtable = &LastOwner::Vtable;
    _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(backend, Make("Fake"), &owner.base);
    _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(backend, Make("{\"id\":5,\"method\":\"Fake.x\"}"));
    Require(router.ptr->refCount == 1 && channel.messages.size() == 1);
    RequireText(channel.messages[0], ErrorResponse({{-32000, "last"}}, "5"));
}

void TestErrors() {
    context = "errors";
    Session session;
    Require(!_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(session.backend));
    SendPending(session);
    RequireText(session.TakeMessage(), "{\"error\":{\"code\":-32603,\"message\":\"\",\"data\":[]},\"id\":null}");

    const int numbers[] = {-32700, -32600, -32601, -32602, -32603, -32000};
    for (unsigned code = 0; code < std::size(numbers); ++code) {
        Report(session, static_cast<ProtocolErrorCode>(code), Make("text"));
        Require(_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(session.backend) && session.backend->errorCount == 1);
        SendPending(session);
        Require(!_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(session.backend));
        RequireText(session.TakeMessage(), ErrorResponse({{numbers[code], "text"}}, "null"));
    }

    const std::pair<unsigned, unsigned> capacities[] = {{1, 16}, {16, 16}, {17, 21}, {21, 21}, {22, 27}, {27, 27}, {28, 34}};
    std::vector<ExpectedError> errors;
    unsigned count = 0;
    for (const auto& [target, capacity] : capacities) {
        for (; count < target; ++count) {
            const std::string text = "error " + std::to_string(count);
            Report(session, static_cast<ProtocolErrorCode>(count % 6), Make(text));
            errors.push_back({numbers[count % 6], text});
        }
        Require(session.backend->errorCount == target && session.backend->errorCapacity == capacity);
    }
    SendPending(session);
    RequireText(session.TakeMessage(), ErrorResponse(errors, "null"));

    const String shared = Make("shared");
    const unsigned references = shared.impl->refCount;
    Report(session, ProtocolErrorCode::ServerError, shared);
    Require(shared.impl->refCount == references + 2);
    session.backend->currentRequestId = {12, true};
    SendPending(session);
    Require(shared.impl->refCount == references && !session.backend->currentRequestId.hasValue);
    RequireText(session.TakeMessage(), ErrorResponse({{-32000, "shared"}}, "12"));

    Report(session, ProtocolErrorCode::InvalidParams, MakeWide(u"\u0416\u00e9\t\"\\<"));
    SendPending(session);
    RequireText(session.TakeMessage(), ErrorResponse({{-32602, "\\u0416\\u00E9\\t\\\"\\\\\\u003C"}}, "null"));
}

void TestCallbacks() {
    context = "callbacks";
    Session session;
    const auto makeCallback = [&session](std::int64_t id) {
        ++session.backend->refCount;
        return CallbackBase{1, session.backend, id, false};
    };

    CallbackBase failing = makeCallback(41);
    Require(_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(&failing));
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&failing, Make("why"));
    RequireText(session.TakeMessage(), ErrorResponse({{-32000, "why"}}, "41"));
    Require(failing.alreadySent && !_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(&failing));
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&failing, Make("again"));
    RequireText(session.TakeMessage(), "<none>");
    _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(&failing);
    Require(session.backend->refCount == 1);

    CallbackBase disabled = makeCallback(42);
    _ZN9Inspector17BackendDispatcher12CallbackBase7disableEv(&disabled);
    Require(disabled.alreadySent && !_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(&disabled));
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&disabled, Make("no"));
    RequireText(session.TakeMessage(), "<none>");
    _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(&disabled);
    Require(session.backend->refCount == 1);

    CallbackBase loading = makeCallback(43);
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&loading, Make("a\"b"), Make("text/plain"), 404);
    RequireText(session.TakeMessage(), "{\"result\":{\"content\":\"a\\\"b\",\"mimeType\":\"text/plain\",\"status\":404},\"id\":43}");
    Require(loading.alreadySent);
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&loading, Make("x"), Make("y"), 1);
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&loading, Make("late"));
    RequireText(session.TakeMessage(), "<none>");
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(&loading);

    CallbackBase querying = makeCallback(44);
    _ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD2Ev(&querying);
    querying = makeCallback(45);
    _ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD1Ev(&querying);
    Require(session.backend->refCount == 1);

    Report(session, ProtocolErrorCode::InvalidRequest, Make("earlier"));
    CallbackBase late = makeCallback(46);
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&late, Make("late"));
    RequireText(session.TakeMessage(), ErrorResponse({{-32600, "earlier"}, {-32000, "late"}}, "46"));
    _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(&late);

    CallbackBase nested = makeCallback(47);
    session.backend->currentRequestId = {12, true};
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(&nested, Make("nested"));
    RequireText(session.TakeMessage(), ErrorResponse({{-32000, "nested"}}, "12"));
    Require(!session.backend->currentRequestId.hasValue);
    _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(&nested);
}

void TestActivity() {
    context = "activity";
    Session session(false);
    ++session.backend->refCount;
    CallbackBase callback{1, session.backend, 1, false};
    Require(!_ZNK9Inspector17BackendDispatcher8isActiveEv(session.backend) && !_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(&callback));
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
    Require(_ZNK9Inspector17BackendDispatcher8isActiveEv(session.backend) && _ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(&callback));
    _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
    Require(!_ZNK9Inspector17BackendDispatcher8isActiveEv(session.backend));
    _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(&callback);
}

void TestRegistry() {
    context = "registry";
    Session session;
    std::vector<std::unique_ptr<Recorder>> recorders;
    for (int i = 0; i < 120; ++i) recorders.push_back(std::make_unique<Recorder>(session, "D" + std::to_string(i)));
    Require(session.backend->refCount == 121);
    for (int i = 0; i < 120; ++i) {
        RequireText(session.Dispatch("{\"id\":" + std::to_string(i) + ",\"method\":\"D" + std::to_string(i) + ".ok\"}"), "<none>");
        RequireText(recorders[i]->TakeCalls(), std::to_string(i) + " ok 2");
    }
    RequireText(session.Dispatch("{\"id\":3,\"method\":\"D120.ok\"}"), ErrorResponse({{-32601, "'D120' domain was not found"}}, "3"));
    Recorder replacement(session, "D5");
    RequireText(session.Dispatch("{\"id\":4,\"method\":\"D5.ok\"}"), "<none>");
    RequireText(recorders[5]->TakeCalls(), "");
    RequireText(replacement.TakeCalls(), "4 ok 2");
    _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(session.backend, Make("D6"), nullptr);
    RequireText(session.Dispatch("{\"id\":4,\"method\":\"D6.ok\"}"), ErrorResponse({{-32601, "'D6' domain was not found"}}, "4"));
    recorders.clear();
    Require(session.backend->refCount == 2);
}

void TestLifetime() {
    context = "lifetime";
    const String kept = Make("kept");
    const String domain = Make("Kept");
    const unsigned references = kept.impl->refCount;
    {
        Session session;
        Report(session, ProtocolErrorCode::ServerError, kept);
        SupplementalBackendDispatcher supplemental{};
        _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(&supplemental, *session.backend);
        _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(session.backend, domain, &supplemental);
        Require(kept.impl->refCount == references + 2 && domain.impl->refCount == references + 2);
        supplemental.vtable->completeDestructor(&supplemental);
        Require(session.backend->refCount == 1);
        RequireGuestFault([&] { supplemental.vtable->deletingDestructor(&supplemental); });
        RequireGuestFault([&] { _ZN9Inspector29SupplementalBackendDispatcherD0Ev(&supplemental); });
    }
    Require(kept.impl->refCount == references && domain.impl->refCount == references);
}

void TestDestructors() {
    context = "destructors";
    for (const auto destroy : {&_ZN9Inspector17BackendDispatcherD1Ev, &_ZN9Inspector17BackendDispatcherD2Ev}) {
        const FrontendRouterRef router = _ZN9Inspector14FrontendRouter6createEv();
        BackendDispatcher backend{};
        backend.refCount = 1;
        backend.frontendRouter = router.ptr;
        ++router.ptr->refCount;
        _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(&backend, ProtocolErrorCode::ServerError, Make("unsent"));
        _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(&backend, Make("Fake"), nullptr);
        destroy(&backend);
        Require(router.ptr->refCount == 1 && !backend.frontendRouter && !backend.dispatchers && !backend.errors);
    }
}

void TestNullObjects() {
    context = "null";
    Session session;
    const String text = Make("x");
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector17BackendDispatcher8isActiveEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector17BackendDispatcher12CallbackBase7disableEv(nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(nullptr, text); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector17BackendDispatcherD2Ev(nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(nullptr, text); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector17BackendDispatcher17sendPendingErrorsEv(nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(nullptr, *session.backend); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector29SupplementalBackendDispatcherD2Ev(nullptr); });
    const String none;
    RequireThrows<std::invalid_argument>([&] { _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(session.backend, none, nullptr); });
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({
        &TestDispatch,
        &TestParser,
        &TestProgramVersions,
        &TestNestedDispatch,
        &TestLastReference,
        &TestErrors,
        &TestCallbacks,
        &TestActivity,
        &TestRegistry,
        &TestLifetime,
        &TestDestructors,
        &TestNullObjects,
    });
    std::puts("Inspector::BackendDispatcher: all checks passed");
    return 0;
}
