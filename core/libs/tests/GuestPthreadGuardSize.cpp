#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdlib>
#include <future>

static constexpr int SCE_OK = 0;
static constexpr std::size_t DEFAULT_GUARD_SIZE = 0x4000;
static constexpr std::size_t STALE_GUARD_SIZE = 0x7000;
static constexpr std::size_t CALLER_STACK_SIZE = 1u << 20;
static constexpr std::size_t CALLER_STACK_GUARD_SIZE = 0x2000;

static void Require(bool value) { if (!value) std::abort(); }

static void RequireReportedGuardSize(Pthread thread, std::size_t expected) {
    PthreadAttr posix = nullptr;
    Require(scePthreadAttrInit(&posix) == SCE_OK);
    Require(pthread_attr_setguardsize_nid_postfix(&posix, STALE_GUARD_SIZE) == 0);
    Require(pthread_attr_get_np_nid_postfix(thread, &posix) == 0);
    std::size_t size = 0;
    Require(pthread_attr_getguardsize_nid_postfix(&posix, &size) == 0 && size == expected);
    Require(scePthreadAttrDestroy(&posix) == SCE_OK);

    PthreadAttr sce = nullptr;
    Require(scePthreadAttrInit(&sce) == SCE_OK);
    Require(scePthreadAttrSetguardsize(&sce, STALE_GUARD_SIZE) == SCE_OK);
    Require(scePthreadAttrGet(thread, &sce) == SCE_OK);
    size = 0;
    Require(scePthreadAttrGetguardsize(&sce, &size) == SCE_OK && size == expected);
    Require(scePthreadAttrDestroy(&sce) == SCE_OK);
}

struct Request {
    std::future<void>* released;
    std::size_t expected;
};

static void* APS5_VABI Worker(void* arg) {
    const auto* request = static_cast<Request*>(arg);
    RequireReportedGuardSize(scePthreadSelf(), request->expected);
    request->released->get();
    return nullptr;
}

static void CheckCreatedWith(const std::size_t* requested) {
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    if (requested) Require(pthread_attr_setguardsize_nid_postfix(&attr, *requested) == 0);
    const std::size_t expected = requested ? *requested : DEFAULT_GUARD_SIZE;

    std::promise<void> release;
    auto released = release.get_future();
    Request request{&released, expected};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, requested ? &attr : nullptr, Worker, &request, nullptr) == SCE_OK);
    if (requested) Require(pthread_attr_setguardsize_nid_postfix(&attr, STALE_GUARD_SIZE) == 0);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    RequireReportedGuardSize(thread, expected);
    release.set_value();
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
}

static void CheckCallerSuppliedStack() {
    alignas(16) static unsigned char stack[CALLER_STACK_SIZE];
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    Require(scePthreadAttrSetstack(&attr, stack, sizeof(stack)) == SCE_OK);
    Require(scePthreadAttrSetguardsize(&attr, CALLER_STACK_GUARD_SIZE) == SCE_OK);

    std::promise<void> release;
    auto released = release.get_future();
    Request request{&released, 0};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, &attr, Worker, &request, nullptr) == SCE_OK);
    std::size_t size = 0;
    Require(scePthreadAttrGetguardsize(&attr, &size) == SCE_OK && size == CALLER_STACK_GUARD_SIZE);
    RequireReportedGuardSize(thread, 0);
    release.set_value();
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
}

int main() {
    RequireReportedGuardSize(scePthreadSelf(), DEFAULT_GUARD_SIZE);
    CheckCreatedWith(nullptr);
    for (const std::size_t requested : {std::size_t{0}, std::size_t{1}, std::size_t{0x2000}, std::size_t{0x10000}})
        CheckCreatedWith(&requested);
    CheckCallerSuppliedStack();
}
