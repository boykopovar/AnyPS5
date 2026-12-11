#include "prx/libSceJson/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#include <string>

using namespace SceJson;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "SceJson nesting check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

constexpr int ErrorParse = static_cast<int>(0x80848101);
constexpr std::size_t ThreadStackSize = 1u << 20;
constexpr std::size_t NestingLevels = 20000;

static long liveAllocations = 0;

static void* APS5_VABI TestAllocate(MemAllocator*, std::size_t size, void* userData) {
    Require(userData == &liveAllocations);
    ++liveAllocations;
    return std::malloc(size);
}

static void APS5_VABI TestDeallocate(MemAllocator*, void* pointer, void* userData) {
    Require(userData == &liveAllocations);
    if (pointer != nullptr) --liveAllocations;
    std::free(pointer);
}

static void* const allocatorVtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestDeallocate)};
static MemAllocator allocator {allocatorVtable};

struct ParseJob {
    Value* value;
    const char* text;
    std::size_t size;
    int result;
};

static void* APS5_VABI RunParse(void* argument) {
    auto* job = static_cast<ParseJob*>(argument);
    job->result = _ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(job->value, job->text, job->size);
    return nullptr;
}

struct InputStreamJob {
    Value* value;
    const char* text;
    std::size_t size;
    std::size_t position;
    bool result;
};

static int APS5_VABI ReadCharacter(char& character, void* context) {
    auto* job = static_cast<InputStreamJob*>(context);
    if (job->position == job->size) return 0;
    character = job->text[job->position++];
    return 0;
}

static void* APS5_VABI RunParseValue(void* argument) {
    auto* job = static_cast<InputStreamJob*>(argument);
    InputStream stream {ReadCharacter, job, -1, 0, false};
    job->result = _ZN3sce4Json6Parser10parseValueERNS0_5ValueERNS0_11InputStreamEPS2__nid_no_patch(job->value, &stream, nullptr);
    return nullptr;
}

static void* APS5_VABI RunParseArray(void* argument) {
    auto* job = static_cast<InputStreamJob*>(argument);
    InputStream stream {ReadCharacter, job, -1, 0, false};
    job->result = _ZN3sce4Json6Parser10parseArrayERNS0_5ValueERNS0_11InputStreamEPS2__nid_no_patch(job->value, &stream, nullptr);
    return nullptr;
}

static void* APS5_VABI RunParseObject(void* argument) {
    auto* job = static_cast<InputStreamJob*>(argument);
    InputStream stream {ReadCharacter, job, -1, 0, false};
    job->result = _ZN3sce4Json6Parser11parseObjectERNS0_5ValueERNS0_11InputStreamEPS2__nid_no_patch(job->value, &stream, nullptr);
    return nullptr;
}

static void RunOnThread(void* (*entry)(void*), void* argument) {
    pthread_attr_t attributes;
    Require(pthread_attr_init(&attributes) == 0);
    Require(pthread_attr_setstacksize(&attributes, ThreadStackSize) == 0);
    pthread_t thread;
    Require(pthread_create(&thread, &attributes, entry, argument) == 0);
    Require(pthread_attr_destroy(&attributes) == 0);
    Require(pthread_join(thread, nullptr) == 0);
}

static std::string Repeat(const char* unit, std::size_t count) {
    const std::string pattern = unit;
    std::string text;
    text.reserve(pattern.size() * count);
    for (std::size_t index = 0; index < count; ++index) text.append(pattern);
    return text;
}

static int ParseText(const std::string& text) {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    ParseJob job {&value, text.data(), text.size(), -1};
    RunOnThread(RunParse, &job);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    return job.result;
}

static bool ParseValueText(const std::string& text) {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    InputStreamJob job {&value, text.data(), text.size(), 0, true};
    RunOnThread(RunParseValue, &job);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    return job.result;
}

static bool ParseArrayText(const std::string& text) {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    InputStreamJob job {&value, text.data(), text.size(), 0, true};
    RunOnThread(RunParseArray, &job);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    return job.result;
}

static bool ParseObjectText(const std::string& text) {
    Value value {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&value);
    InputStreamJob job {&value, text.data(), text.size(), 0, true};
    RunOnThread(RunParseObject, &job);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&value);
    return job.result;
}

int main() {
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    InitParameter parameter {&allocator, &liveAllocations, 0};
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter) == 0);

    Require(ParseText("[1,2,3]") == 0);
    Require(ParseText(std::string(NestingLevels, '[')) == ErrorParse);
    Require(ParseText(Repeat("{\"a\":", NestingLevels)) == ErrorParse);
    Require(!ParseValueText(std::string(NestingLevels, '[')));
    Require(!ParseArrayText(std::string(NestingLevels - 1, '[')));
    Require(!ParseObjectText(Repeat("\"a\":{", NestingLevels - 1)));

    Require(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
    _ZN3sce4Json11InitializerD1Ev_nid_no_patch(&initializer);
    Require(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr && liveAllocations == 0);
    return 0;
}
