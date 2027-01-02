#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <set>
#include <source_location>
#include <stdexcept>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using WtfAbi::AtomString;
using WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Document registry check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename TException, typename TFunction>
void RequireThrows(TFunction function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

Dom::Ref<Document> NewDocument() {
    return Html::ParseDocument(u"", false);
}

void TestAllDocuments() {
    const auto first = NewDocument();
    const auto second = NewDocument();
    Require(_ZN7WebCore8Document15allDocumentsMapEv() == &Dom::AllDocumentsMap());
    const DocumentsRange range = _ZN7WebCore8Document12allDocumentsEv();
    Require(range.documents == &Dom::AllDocumentsMap() && range.begin.end == range.end.end && range.end.position == range.end.end);
    std::set<const Document*> documents;
    for (auto* entry = range.begin.position; entry != range.end.position; ++entry) {
        if (!Dom::DocumentsMapTraits::IsEmpty(*entry) && !Dom::DocumentsMapTraits::IsDeleted(*entry)) documents.insert(entry->document);
    }
    Require(documents == std::set<const Document*>{first.Get(), second.Get()});
}

void TestAllDocumentsStartsAtADocument() {
    for (unsigned round = 0; round < 64; ++round) {
        const auto document = NewDocument();
        Require(_ZN7WebCore8Document12allDocumentsEv().begin.position->document == document.Get());
    }
}

void TestOtherWebKits() {
    const auto document = NewDocument();
    for (const std::uint32_t version : {0x03200001u, 0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        RequireThrows<std::runtime_error>([] { _ZN7WebCore8Document15allDocumentsMapEv(); });
        RequireThrows<std::runtime_error>([] { _ZN7WebCore8Document12allDocumentsEv(); });
    }
    ProgramSdkVersion::Set(0x06000000u);
    Require(_ZN7WebCore8Document12allDocumentsEv().begin.position->document == document.Get());
}

struct RecordedTask {
    TaskFunction base;
    int* calls;
    int* deletions;
    ScriptExecutionContext** context;
    Dom::Ref<Document>* release;
};

void APS5_VABI DestroyRecordedTask(TaskFunction*) {
    std::abort();
}

void APS5_VABI DeleteRecordedTask(TaskFunction* self) {
    auto* task = reinterpret_cast<RecordedTask*>(self);
    ++*task->deletions;
    delete task;
}

void APS5_VABI CallRecordedTask(TaskFunction* self, ScriptExecutionContext& context) {
    auto* task = reinterpret_cast<RecordedTask*>(self);
    ++*task->calls;
    *task->context = &context;
    if (!task->release) return;
    Document* const document = task->release->Get();
    const auto identifier = document->context.identifier;
    *task->release = nullptr;
    Require(Dom::DocumentByIdentifier(identifier) == document);
}

constexpr TaskFunctionVtable RecordedTaskVtable{DestroyRecordedTask, DeleteRecordedTask, CallRecordedTask};

void APS5_VABI IgnoreStopTask(WtfAbi::VoidCallableWrapper*) {}

void APS5_VABI StopMainLoop(WtfAbi::VoidCallableWrapper*) {
    WKRunLoopStopMain();
}

constexpr WtfAbi::VoidCallableWrapperVtable StopTaskVtable{IgnoreStopTask, IgnoreStopTask, StopMainLoop};

void RunPostedTasks() {
    static WtfAbi::VoidCallableWrapper stop{&StopTaskVtable};
    WtfAbi::VoidFunction function{&stop};
    _ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE(&function);
    WKRunLoopRunMain();
}

void TestPostTask() {
    _ZN3WTF20initializeMainThreadEv();
    int calls = 0;
    int deletions = 0;
    ScriptExecutionContext* context = nullptr;
    const auto post = [&](Document& document, Dom::Ref<Document>* release = nullptr) {
        WKRunLoopInitializeMain();
        ScriptExecutionContextTask task{&(new RecordedTask{{&RecordedTaskVtable}, &calls, &deletions, &context, release})->base, false};
        _ZN7WebCore8Document8postTaskEONS_22ScriptExecutionContext4TaskE(&document, &task);
        Require(!task.function);
    };
    const auto document = NewDocument();
    post(*document);
    Require(!calls && !deletions);
    RunPostedTasks();
    Require(calls == 1 && deletions == 1 && context == &document->context);

    post(*NewDocument());
    RunPostedTasks();
    Require(calls == 1 && deletions == 2);

    {
        auto released = NewDocument();
        const auto identifier = released->context.identifier;
        post(*released, &released);
        RunPostedTasks();
        Require(calls == 2 && deletions == 3 && !released && !Dom::DocumentByIdentifier(identifier));
    }

    ScriptExecutionContextTask empty{nullptr, false};
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore8Document8postTaskEONS_22ScriptExecutionContext4TaskE(document.Get(), &empty); });

    int object = 0;
    DefaultWeakPtrImpl frame{1, &object};
    post(*document);
    document->frame = &frame;
    RequireThrows<std::runtime_error>([] { RunPostedTasks(); });
    document->frame = nullptr;
    Require(calls == 2);
}

void TestMediaCanStartListeners() {
    MediaCanStartListener first{nullptr, nullptr};
    MediaCanStartListener second{nullptr, nullptr};
    {
        const auto document = NewDocument();
        _ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE(document.Get(), &first);
        _ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE(document.Get(), &first);
        _ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE(document.Get(), &second);
        Require(document->mediaCanStartListeners.set.KeyCount() == 2 && first.weakPtrFactory->ptr == &first && first.weakPtrFactory->refCount == 2);
        _ZN7WebCore8Document27removeMediaCanStartListenerERNS_21MediaCanStartListenerE(document.Get(), &first);
        Require(document->mediaCanStartListeners.set.KeyCount() == 1 && first.weakPtrFactory->refCount == 1);
        MediaCanStartListener unknown{nullptr, nullptr};
        _ZN7WebCore8Document27removeMediaCanStartListenerERNS_21MediaCanStartListenerE(document.Get(), &unknown);
        Require(document->mediaCanStartListeners.set.KeyCount() == 1 && !unknown.weakPtrFactory);
    }
    Require(second.weakPtrFactory->refCount == 1);
    ReleaseWeakImpl(first.weakPtrFactory);
    ReleaseWeakImpl(second.weakPtrFactory);
}

struct AskingListener : StringCallback {
    const Document* document;
    int answers;
};

void APS5_VABI IgnoreListener(StringCallback*) {
    std::abort();
}

void APS5_VABI AskDocument(StringCallback* self) {
    auto& listener = static_cast<AskingListener&>(*self);
    Require(WtfAbi::EqualsLiteral(_ZNK7WebCore8Document6domainEv(listener.document).impl, ""));
    ++listener.answers;
}

constexpr StringCallbackVtable AskingListenerVtable{IgnoreListener, IgnoreListener, AskDocument};

void TestDomainAskedByDyingListener() {
    AskingListener listener{{&AskingListenerVtable, nullptr, 1}, nullptr, 0};
    {
        const auto document = NewDocument();
        listener.document = document.Get();
        document->consoleMessageListener = &listener;
    }
    Require(listener.answers == 1);
}

void TestSvgExtensions() {
    for (const std::u16string_view text : {u"<svg></svg>", u"<svg><path d=x /></svg>"}) {
        const auto withSvg = Html::ParseDocument(text, false);
        RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document13svgExtensionsEv(withSvg.Get()); });
        RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document19accessSVGExtensionsEv(withSvg.Get()); });
    }
    Require(!_ZN7WebCore8Document13svgExtensionsEv(Html::ParseDocument(u"<math></math><p>", false).Get()));

    const auto document = NewDocument();
    Require(!_ZN7WebCore8Document13svgExtensionsEv(document.Get()));
    SvgDocumentExtensions* extensions = _ZN7WebCore8Document19accessSVGExtensionsEv(document.Get());
    Require(extensions && _ZN7WebCore8Document13svgExtensionsEv(document.Get()) == extensions);
    Require(_ZN7WebCore8Document19accessSVGExtensionsEv(document.Get()) == extensions);
    Require(extensions->document == document.Get() && extensions->resourcesCache && !extensions->resourcesCache->cache && extensions->areAnimationsPaused);
    const auto framed = NewDocument();
    int object = 0;
    DefaultWeakPtrImpl frame{1, &object};
    framed->frame = &frame;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document19accessSVGExtensionsEv(framed.Get()); });
    framed->frame = nullptr;

    const Dom::ParserEnvironment environment{true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(u"UTF-8"), {}}};
    const auto page = Html::ParseDocument(u"<p>x", environment, {});
    Require(!_ZN7WebCore8Document13svgExtensionsEv(page.Get()));
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document19accessSVGExtensionsEv(page.Get()); });
}

}

int main() {
    ProgramSdkVersion::Set(0x06000000u);
    TestAllDocuments();
    TestAllDocumentsStartsAtADocument();
    TestOtherWebKits();
    TestPostTask();
    TestMediaCanStartListeners();
    TestDomainAskedByDyingListener();
    TestSvgExtensions();
    std::puts("Document registry tests passed");
    return 0;
}
