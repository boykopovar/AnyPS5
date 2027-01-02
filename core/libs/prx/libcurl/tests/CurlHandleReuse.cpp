#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <source_location>
#include <thread>
#include <utility>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Require failed at %s:%u\n", location.file_name(), location.line());
    std::abort();
}

static std::map<void*, std::size_t> sizes;
static void* watched;
static void* freed;
static std::function<void()> whenFreed;
static std::function<void()> beforeNextFree;

static void* Allocate(std::size_t size) {
    if (freed && sizes.at(freed) == size) return std::memset(std::exchange(freed, nullptr), 0, size);
    void* const block = std::calloc(1, size ? size : 1);
    if (block) sizes[block] = size;
    return block;
}

static void* APS5_VABI Malloc(std::size_t size) {
    return Allocate(size);
}

static void* APS5_VABI Calloc(std::size_t count, std::size_t size) {
    return Allocate(count * size);
}

static void APS5_VABI Free(void* block) {
    if (!block) return;
    if (const auto call = std::exchange(beforeNextFree, nullptr)) call();
    if (block == watched) {
        watched = nullptr;
        freed = block;
        std::thread(whenFreed).join();
        if (!freed) return;
        freed = nullptr;
    }
    sizes.erase(block);
    std::free(block);
}

static void* APS5_VABI Realloc(void* block, std::size_t size) {
    void* const copy = Allocate(size);
    if (block && copy) std::memcpy(copy, block, std::min(size, sizes.at(block)));
    Free(block);
    return copy;
}

static char* APS5_VABI Duplicate(const char* text) {
    const auto size = std::strlen(text) + 1;
    return static_cast<char*>(std::memcpy(Allocate(size), text, size));
}

template <typename THandle, typename TMake, typename TRelease>
static THandle* MakeWhileReleasing(THandle* handle, TMake&& make, TRelease&& release) {
    THandle* next = nullptr;
    whenFreed = [&] { next = make(); };
    watched = handle;
    release(handle);
    Require(!watched && next == handle);
    return next;
}

class Worker {
public:
    Worker() : thread([this] { Serve(); }) {}
    ~Worker() {
        Run(nullptr);
        thread.join();
    }
    void Run(std::function<void()> next) {
        std::unique_lock lock(mutex);
        task = std::move(next);
        waiting = true;
        changed.notify_all();
        changed.wait(lock, [this] { return !waiting; });
    }

private:
    void Serve() {
        std::unique_lock lock(mutex);
        for (bool running = true; running;) {
            changed.wait(lock, [this] { return waiting; });
            running = static_cast<bool>(task);
            if (running) task();
            waiting = false;
            changed.notify_all();
        }
    }
    std::mutex mutex;
    std::condition_variable changed;
    std::function<void()> task;
    bool waiting = false;
    std::thread thread;
};

static int messages;

static int APS5_VABI CountMessage(CURL*, std::int32_t, char*, std::size_t, void*) {
    ++messages;
    return 0;
}

static void CountMessages(CURL* easy) {
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_DEBUGFUNCTION, &CountMessage) == CURLE_OK);
}

static void RequireMessages(CURL* easy) {
    messages = 0;
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_VERBOSE, std::int64_t{1}) == CURLE_OK);
    Require(curl_easy_perform_nid_postfix(easy) == CURLE_URL_MALFORMAT);
    Require(messages > 0);
}

static void TestEasy() {
    Worker other;
    auto* const first = curl_easy_init_nid_postfix();
    other.Run([&] { Require(curl_easy_setopt_nid_postfix(first, CURLOPT_NOSIGNAL, std::int64_t{1}) == CURLE_OK); });
    auto* const easy = MakeWhileReleasing(first, [&] {
        auto* const next = curl_easy_init_nid_postfix();
        other.Run([&] { CountMessages(next); });
        return next;
    }, &curl_easy_cleanup_nid_postfix);
    RequireMessages(easy);
    curl_easy_cleanup_nid_postfix(easy);
}

static void TestMulti() {
    auto* const multi = MakeWhileReleasing(curl_multi_init_nid_postfix(), &curl_multi_init_nid_postfix, &curl_multi_cleanup_nid_postfix);
    Require(curl_multi_setopt_nid_postfix(multi, CURLMOPT_MAXCONNECTS, std::int64_t{4}) == CURLM_OK);
    Require(curl_multi_cleanup_nid_postfix(multi) == CURLM_OK);
}

static std::size_t APS5_VABI ReadNothing(char*, std::size_t, std::size_t, void*) {
    return 0;
}

static void APS5_VABI CountFree(void* count) {
    ++*static_cast<int*>(count);
}

static curl_mime* MakeMime(CURL* easy, int parts, guest_curl_free_callback release, void* argument) {
    auto* const mime = curl_mime_init_nid_postfix(easy);
    for (int i = 0; i < parts; ++i) {
        auto* const part = curl_mime_addpart_nid_postfix(mime);
        Require(curl_mime_data_cb_nid_postfix(part, 0, &ReadNothing, nullptr, release, argument) == CURLE_OK);
    }
    return mime;
}

static void TestMime() {
    auto* const easy = curl_easy_init_nid_postfix();
    int freeCalls = 0;
    int otherCalls = 0;
    auto* const mime = MakeWhileReleasing(MakeMime(easy, 0, nullptr, nullptr), [&] {
        return MakeMime(easy, 1, &CountFree, &freeCalls);
    }, &curl_mime_free_nid_postfix);
    auto* const other = MakeMime(easy, 64, &CountFree, &otherCalls);
    curl_mime_free_nid_postfix(mime);
    Require(freeCalls == 1 && otherCalls == 0);
    curl_mime_free_nid_postfix(other);
    Require(freeCalls == 1 && otherCalls == 64);
    curl_easy_cleanup_nid_postfix(easy);
}

template <typename TSet>
static void TestNested(TSet&& set) {
    auto* const easy = curl_easy_init_nid_postfix();
    int freeCalls = 0;
    int otherCalls = 0;
    auto* const outer = curl_mime_init_nid_postfix(easy);
    auto* const part = curl_mime_addpart_nid_postfix(outer);
    auto* const inner = MakeMime(easy, 0, nullptr, nullptr);
    Require(curl_mime_subparts_nid_postfix(part, inner) == CURLE_OK);
    auto* const mime = MakeWhileReleasing(inner, [&] { return MakeMime(easy, 1, &CountFree, &freeCalls); }, [&](curl_mime*) { set(part); });
    auto* const other = MakeMime(easy, 64, &CountFree, &otherCalls);
    curl_mime_free_nid_postfix(mime);
    Require(freeCalls == 1 && otherCalls == 0);
    curl_mime_free_nid_postfix(other);
    Require(freeCalls == 1 && otherCalls == 64);
    curl_mime_free_nid_postfix(outer);
    curl_easy_cleanup_nid_postfix(easy);
}

static void TestPost() {
    auto* const source = curl_easy_init_nid_postfix();
    int freeCalls = 0;
    int otherCalls = 0;
    curl_mime* mime = nullptr;
    auto* const easy = MakeWhileReleasing(curl_easy_init_nid_postfix(), [&] {
        auto* const next = curl_easy_init_nid_postfix();
        mime = MakeMime(next, 1, &CountFree, &freeCalls);
        Require(curl_easy_setopt_nid_postfix(next, CURLOPT_MIMEPOST, mime) == CURLE_OK);
        return next;
    }, &curl_easy_cleanup_nid_postfix);
    auto* const copy = curl_easy_duphandle_nid_postfix(easy);
    curl_easy_cleanup_nid_postfix(easy);
    curl_mime_free_nid_postfix(mime);
    Require(freeCalls == 1);
    auto* const other = MakeMime(source, 64, &CountFree, &otherCalls);
    curl_easy_cleanup_nid_postfix(copy);
    Require(freeCalls == 2 && otherCalls == 0);
    curl_mime_free_nid_postfix(other);
    Require(freeCalls == 2 && otherCalls == 64);
    curl_easy_cleanup_nid_postfix(source);
}

template <typename TRelease>
static void RequireOwnCallbacks(CURL* easy, const int& calls, int expected, TRelease&& release) {
    int otherCalls = 0;
    curl_mime* other = nullptr;
    beforeNextFree = [&] { other = MakeMime(easy, 64, &CountFree, &otherCalls); };
    release();
    Require(other && calls == expected && otherCalls == 0);
    curl_mime_free_nid_postfix(other);
    Require(calls == expected && otherCalls == 64);
}

static void TestCallbacksKeptUntilFreed() {
    auto* const easy = curl_easy_init_nid_postfix();
    int calls = 0;
    auto* mime = MakeMime(easy, 2, &CountFree, &calls);
    RequireOwnCallbacks(easy, calls, 2, [&] { curl_mime_free_nid_postfix(mime); });
    mime = MakeMime(easy, 2, &CountFree, &calls);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_MIMEPOST, mime) == CURLE_OK);
    auto* const copy = curl_easy_duphandle_nid_postfix(easy);
    curl_mime_free_nid_postfix(mime);
    RequireOwnCallbacks(easy, calls, 6, [&] { curl_easy_cleanup_nid_postfix(copy); });
    curl_easy_cleanup_nid_postfix(easy);
}

static CURL* closing;
static Worker* closingUser;

static void APS5_VABI UseClosingHandle(void* count) {
    const auto use = [] { Require(curl_easy_setopt_nid_postfix(closing, CURLOPT_NOSIGNAL, std::int64_t{1}) == CURLE_OK); };
    if (closing) use();
    if (closing && closingUser) closingUser->Run(use);
    ++*static_cast<int*>(count);
}

static void TestHandleKnownWhileClosing(Worker* user, CURL* source) {
    auto* const easy = curl_easy_init_nid_postfix();
    int calls = 0;
    auto* const mime = MakeMime(easy, 1, &UseClosingHandle, &calls);
    Require(curl_easy_setopt_nid_postfix(easy, CURLOPT_MIMEPOST, mime) == CURLE_OK);
    closing = curl_easy_duphandle_nid_postfix(easy);
    Require(closing != nullptr);
    closingUser = user;
    auto* const next = MakeWhileReleasing(closing, [&] {
        auto* const made = source ? curl_easy_duphandle_nid_postfix(source) : curl_easy_init_nid_postfix();
        if (user) user->Run([made] { CountMessages(made); });
        return made;
    }, &curl_easy_cleanup_nid_postfix);
    Require(calls == 1);
    closing = nullptr;
    if (!user) CountMessages(next);
    RequireMessages(next);
    curl_easy_cleanup_nid_postfix(next);
    curl_easy_cleanup_nid_postfix(easy);
    curl_mime_free_nid_postfix(mime);
    Require(calls == 2);
}

int main() {
    Require(curl_global_init_mem_nid_postfix(CURL_GLOBAL_DEFAULT, &Malloc, &Free, &Realloc, &Duplicate, &Calloc) == CURLE_OK);
    TestEasy();
    TestMulti();
    TestMime();
    TestNested([](curl_mimepart* part) { Require(curl_mime_data_nid_postfix(part, "x", 1) == CURLE_OK); });
    TestNested([](curl_mimepart* part) { Require(curl_mime_data_cb_nid_postfix(part, 0, nullptr, nullptr, nullptr, nullptr) == CURLE_OK); });
    TestNested([](curl_mimepart* part) { Require(curl_mime_data_cb_nid_postfix(part, 0, &ReadNothing, nullptr, nullptr, nullptr) == CURLE_OK); });
    TestNested([](curl_mimepart* part) { Require(curl_mime_filedata_nid_postfix(part, nullptr) == CURLE_OK); });
    TestNested([](curl_mimepart* part) { curl_mime_filedata_nid_postfix(part, "/app0/missing"); });
    TestNested([](curl_mimepart* part) { Require(curl_mime_subparts_nid_postfix(part, nullptr) == CURLE_OK); });
    TestPost();
    TestCallbacksKeptUntilFreed();
    Worker user;
    auto* const source = curl_easy_init_nid_postfix();
    for (auto* const thread : {static_cast<Worker*>(nullptr), &user}) {
        TestHandleKnownWhileClosing(thread, nullptr);
        TestHandleKnownWhileClosing(thread, source);
    }
    curl_easy_cleanup_nid_postfix(source);
    curl_global_cleanup_nid_postfix();
}
