#include "SceTypes.hpp"
#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 3;
static constexpr int RaisesBesideTheLock = 1000;
static constexpr int InlineSubmissions = 20;
static constexpr std::size_t InlineCommands = 20000;
static constexpr int Flips = 20000;
static constexpr int LongestFlip = 1000;
static constexpr int NoMoreFlips = -1;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr auto LifetimeLimit = std::chrono::seconds(20);
static constexpr auto RepeatLimit = std::chrono::seconds(3);
static constexpr auto Settle = std::chrono::milliseconds(100);
static constexpr std::uint8_t CompareEqual = 0;
static constexpr std::uint64_t Written = 7;

static std::uint64_t label = 0;
static std::uint64_t writtenLabel = Written;
static std::uint32_t submission = 0;
static std::uint32_t finishedSubmission = 0;
static std::uint32_t inlineSubmission = 0;
static std::uint64_t inlineLabel = 0;
static std::uint32_t mapperSubmission = 0;
static std::uint64_t flippedLabel = 0;
static std::uint64_t reachedFlip = 0;
static std::uint32_t flippedSubmission = 0;
static std::atomic<int> flipsStarted{0};
static std::atomic<int> flipsSubmitted{0};
static std::atomic<int> deliveries{0};
static std::atomic<bool> stop{false};
static std::atomic<bool> started{false};
static std::atomic<bool> returned{false};

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

template <class TPredicate>
static void Await(TPredicate predicate, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!predicate()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::yield();
    }
}

static void ExitAfterLifetimeLimit() {
    std::thread([] {
        std::this_thread::sleep_for(LifetimeLimit);
        Check(false, "the test did not end within its time limit");
    }).detach();
}

static void WaitForTheFinished() {
    Check(sceKernelAprWaitCommandBuffer(finishedSubmission) == 0, "wait for a finished command buffer in the handler");
}

static std::atomic<void (*)()> handled{&WaitForTheFinished};

static void APS5_VABI Handler(int, void*) {
    handled.load()();
    deliveries.fetch_add(1);
}

static void* APS5_VABI Waiter(void*) {
    started.store(true);
    Check(sceKernelAprWaitCommandBuffer(submission) == 0, "wait for the command buffer");
    returned.store(true);
    return nullptr;
}

static void* APS5_VABI Repeater(void*) {
    started.store(true);
    while (!stop.load()) Check(sceKernelAprWaitCommandBuffer(finishedSubmission) == 0, "wait for a finished command buffer");
    return nullptr;
}

static Apr::WaitCommand WaitOn(const std::uint64_t& address) {
    Apr::WaitCommand command{};
    command.header = {Apr::Opcode::WaitOnAddress, sizeof(command)};
    command.address = reinterpret_cast<std::uint64_t>(&address);
    command.reference = Written;
    command.mask = ~std::uint64_t{0};
    command.compare = CompareEqual;
    return command;
}

static std::uint32_t SubmitWaitOn(const std::uint64_t& address) {
    const auto command = WaitOn(address);
    alignas(std::uint64_t) std::uint8_t memory[sizeof(command)]{};
    std::memcpy(memory, &command, sizeof(command));
    const Apr::CommandBufferObject buffer{Apr::BufferType::Apr, Apr::HostEncoded, sizeof(command), 1, sizeof(command), memory};
    std::uint32_t id = 0;
    Check(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0, "submit the command buffer");
    return id;
}

static void SubmitSatisfied() {
    auto command = WaitOn(writtenLabel);
    Check(AmmSubmit_nid_no_patch(&command, sizeof(command)) != 0, "submit a satisfied command buffer");
}

static void* APS5_VABI RepeatedSubmitter(void*) {
    started.store(true);
    while (!stop.load()) SubmitSatisfied();
    return nullptr;
}

static void RaiseBeside(PthreadEntry entry, void (*handle)(), const char* missing) {
    deliveries.store(0);
    started.store(false);
    stop.store(false);
    handled.store(handle);
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, entry, nullptr, "repeater") == 0, "create the repeater");
    Await([] { return started.load(); }, "the repeater did not start");
    const auto deadline = std::chrono::steady_clock::now() + RepeatLimit;
    for (int raise = 1; raise <= RaisesBesideTheLock && (raise == 1 || std::chrono::steady_clock::now() < deadline); ++raise) {
        Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise into the repeater");
        Await([&] { return deliveries.load() == raise; }, missing);
    }
    stop.store(true);
    Check(scePthreadJoin(thread, nullptr) == 0, "join the repeater");
}

static bool InlineCommandsRun() {
    return std::atomic_ref<std::uint64_t>(inlineLabel).load() == Written;
}

static std::vector<Apr::WriteAddressCommand> LongCommands() {
    Apr::WriteAddressCommand command{};
    command.header = {Apr::Opcode::WriteAddress, sizeof(command)};
    command.address = reinterpret_cast<std::uint64_t>(&inlineLabel);
    command.value = Written;
    return std::vector<Apr::WriteAddressCommand>(InlineCommands, command);
}

static void* APS5_VABI InlineSubmitter(void*) {
    auto commands = LongCommands();
    const auto bytes = static_cast<std::uint32_t>(commands.size() * sizeof(commands.front()));
    const Apr::CommandBufferObject buffer{Apr::BufferType::Apr, Apr::HostEncoded, bytes, 1, bytes, reinterpret_cast<std::uint8_t*>(commands.data())};
    std::uint32_t id = 0;
    Check(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0 && id == inlineSubmission, "submit a long command buffer with the next id");
    Await([] { return deliveries.load() == 1; }, "the submitting thread did not run the handler");
    return nullptr;
}

static void* APS5_VABI InlineWaiter(void*) {
    Await(InlineCommandsRun, "the long command buffer did not run");
    Check(sceKernelAprWaitCommandBuffer(inlineSubmission) == 0, "wait for the long command buffer");
    returned.store(true);
    return nullptr;
}

static void WaitForTheInlineWaiter() {
    Await([] { return returned.load(); }, "a handler of the submitting thread kept the wait for its command buffer from ending");
}

static void RaiseWhileASubmissionCompletes() {
    handled.store(&WaitForTheInlineWaiter);
    for (int round = 0; round < InlineSubmissions; ++round) {
        inlineSubmission = SubmitWaitOn(writtenLabel) + 1;
        std::atomic_ref<std::uint64_t>(inlineLabel).store(0);
        returned.store(false);
        deliveries.store(0);
        Pthread waiter = nullptr;
        Pthread submitter = nullptr;
        Check(scePthreadCreate(&waiter, nullptr, InlineWaiter, nullptr, "inline-waiter") == 0, "create the waiter");
        Check(scePthreadCreate(&submitter, nullptr, InlineSubmitter, nullptr, "inline-submitter") == 0, "create the submitter");
        Await(InlineCommandsRun, "the long command buffer did not run");
        Check(sceKernelRaiseException(submitter, SigUsr1) == 0, "raise into the submitting thread");
        Check(scePthreadJoin(submitter, nullptr) == 0, "join the submitter");
        Check(scePthreadJoin(waiter, nullptr) == 0, "join the waiter");
    }
}

static void* APS5_VABI FlippedSubmitter(void*) {
    for (int flip = 1; flip <= Flips; ++flip) {
        Await([&] { return flipsStarted.load() != flip - 1; }, "the label did not flip");
        if (flipsStarted.load() == NoMoreFlips) break;
        struct {
            Apr::WriteAddressCommand reached{};
            Apr::WaitCommand wait = WaitOn(flippedLabel);
        } commands;
        commands.reached.header = {Apr::Opcode::WriteAddress, sizeof(commands.reached)};
        commands.reached.address = reinterpret_cast<std::uint64_t>(&reachedFlip);
        commands.reached.value = static_cast<std::uint64_t>(flip);
        const Apr::CommandBufferObject buffer{Apr::BufferType::Apr, Apr::HostEncoded, sizeof(commands), 2, sizeof(commands), reinterpret_cast<std::uint8_t*>(&commands)};
        Check(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &flippedSubmission) == 0, "submit the command buffer of the flipped label");
        flipsSubmitted.store(flip);
    }
    return nullptr;
}

static int SubmitToTheMapper(void* commands, std::uint32_t bytes) {
    return sceKernelCallIndirectBuffer3(0, commands, bytes, &mapperSubmission);
}

static int SubmitToTheMapperWithResult(void* commands, std::uint32_t bytes) {
    KernelMapperSubmitResult result{};
    return sceKernelCallIndirectBuffer2(0, commands, bytes, &result, &mapperSubmission);
}

static int SubmitToAmm(void* commands, std::uint32_t bytes) {
    return sceAmprAmmSubmitCommandBuffer3(commands, bytes, 0, &mapperSubmission);
}

static int SubmitToAmmWithResult(void* commands, std::uint32_t bytes) {
    AmmSubmitResult result{};
    return sceAmprAmmSubmitCommandBuffer2(commands, bytes, 0, &result, &mapperSubmission);
}

struct MapperSubmit {
    int (*submit)(void*, std::uint32_t);
    const char* missing;
};

static constexpr std::array<MapperSubmit, 4> MapperSubmits{{
    {&SubmitToTheMapper, "a handler found no id of a submission through sceKernelCallIndirectBuffer3"},
    {&SubmitToTheMapperWithResult, "a handler found no id of a submission through sceKernelCallIndirectBuffer2"},
    {&SubmitToAmm, "a handler found no id of a submission through sceAmprAmmSubmitCommandBuffer3"},
    {&SubmitToAmmWithResult, "a handler found no id of a submission through sceAmprAmmSubmitCommandBuffer2"},
}};
static constexpr int MapperRounds = InlineSubmissions / static_cast<int>(MapperSubmits.size());
static std::atomic<const MapperSubmit*> submitted{&MapperSubmits.front()};

static void* APS5_VABI MapperSubmitter(void*) {
    auto commands = LongCommands();
    Check(submitted.load()->submit(commands.data(), static_cast<std::uint32_t>(commands.size() * sizeof(commands.front()))) == 0, "submit a long command buffer to the mapper");
    Await([] { return deliveries.load() == 1; }, "the thread that submitted to the mapper did not run the handler");
    return nullptr;
}

static void FindTheMapperSubmission() {
    Check(std::atomic_ref<std::uint32_t>(mapperSubmission).load() != 0, submitted.load()->missing);
}

static void RaiseWhileTheMapperSubmits(const MapperSubmit& submit) {
    submitted.store(&submit);
    handled.store(&FindTheMapperSubmission);
    for (int round = 0; round < MapperRounds; ++round) {
        std::atomic_ref<std::uint64_t>(inlineLabel).store(0);
        std::atomic_ref<std::uint32_t>(mapperSubmission).store(0);
        deliveries.store(0);
        Pthread submitter = nullptr;
        Check(scePthreadCreate(&submitter, nullptr, MapperSubmitter, nullptr, "mapper-submitter") == 0, "create the submitter to the mapper");
        Await(InlineCommandsRun, "the long command buffer of the mapper did not run");
        Check(sceKernelRaiseException(submitter, SigUsr1) == 0, "raise into the thread that submits to the mapper");
        Check(scePthreadJoin(submitter, nullptr) == 0, "join the submitter to the mapper");
    }
}

static void ChangeTheLabelBackDuringASubmission() {
    std::atomic_ref<std::uint64_t> value(flippedLabel);
    Pthread submitter = nullptr;
    Check(scePthreadCreate(&submitter, nullptr, FlippedSubmitter, nullptr, "flipped-submitter") == 0, "create the submitter");
    const auto deadline = std::chrono::steady_clock::now() + RepeatLimit;
    for (int flip = 1; flip <= Flips; ++flip) {
        if (flip > 1 && std::chrono::steady_clock::now() >= deadline) {
            flipsStarted.store(NoMoreFlips);
            break;
        }
        value.store(Written);
        flipsStarted.store(flip);
        while (std::atomic_ref<std::uint64_t>(reachedFlip).load() != static_cast<std::uint64_t>(flip)) {}
        for (int read = flip % LongestFlip; read > 0; --read) Check(value.load() == Written, "the label changed by itself");
        value.store(0);
        Await([&] { return flipsSubmitted.load() == flip; }, "a submission waited for a label that had changed back");
        value.store(Written);
        Check(sceKernelAprWaitCommandBuffer(flippedSubmission) == 0, "wait for the command buffer of the flipped label");
    }
    Check(scePthreadJoin(submitter, nullptr) == 0, "join the submitter");
}

int main() {
    ExitAfterLifetimeLimit();
    ChangeTheLabelBackDuringASubmission();
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install the handler");
    finishedSubmission = SubmitWaitOn(writtenLabel);
    submission = SubmitWaitOn(label);
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, Waiter, nullptr, "waiter") == 0, "create");
    Await([] { return started.load(); }, "the waiter did not start");
    std::this_thread::sleep_for(Settle);
    for (int raise = 1; raise <= Raises; ++raise) {
        Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        Await([&] { return deliveries.load() == raise; }, "the handler did not run while the thread waited for a command buffer");
        Check(!returned.load(), "the wait ended before the command buffer had finished");
    }
    std::atomic_ref<std::uint64_t>(label).store(Written);
    Await([] { return returned.load(); }, "the wait did not end after the command buffer had finished");
    Check(scePthreadJoin(thread, nullptr) == 0, "join");
    RaiseBeside(Repeater, WaitForTheFinished, "a handler that waits for a command buffer did not return");
    RaiseBeside(RepeatedSubmitter, SubmitSatisfied, "a handler that submits a command buffer did not return");
    RaiseWhileASubmissionCompletes();
    for (const auto& submit : MapperSubmits) RaiseWhileTheMapperSubmits(submit);
    return 0;
}
