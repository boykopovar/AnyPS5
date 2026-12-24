#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderPreparation.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::DriverDetail::Driver;
using AgcDriver::DriverDetail::ShaderPreparationTransaction;
using AgcDriver::DriverDetail::ShaderSnapshot;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename TAction>
void ExpectFailure(TAction action, const char* expected) {
    try { action(); }
    catch (const std::exception& error) {
        Require(std::string(error.what()).find(expected) != std::string::npos, error.what());
        return;
    }
    throw std::runtime_error("expected shader preparation failure");
}

class ComputeFixture {
public:
    struct Header {
        Shader shader{};
        std::array<ShaderRegister, 7> registers{};
        ShaderSpecialRegs specials{};
    } header;

    explicit ComputeFixture(std::uint32_t instruction = 0xbf800000u) : code{instruction, 0xbf810000u} {
        const auto address = reinterpret_cast<std::uintptr_t>(code.data());
        header.shader.file_header = 0x34333231u;
        header.shader.version = 0x18;
        header.shader.header_size = sizeof(header);
        header.shader.shader_size = sizeof(code);
        header.shader.code = code.data();
        header.shader.sh_registers = header.registers.data();
        header.shader.num_sh_registers = header.registers.size();
        header.shader.specials = &header.specials;
        header.specials.dispatch_modifier = 0x8000;
        header.registers = {{{0x20c, static_cast<std::uint32_t>(address >> 8u)}, {0x20d, static_cast<std::uint32_t>(address >> 40u)}, {0x207, 1}, {0x208, 1}, {0x209, 1}, {0x212, 0}, {0x213, 0}}};
    }

    ComputeFixture(const ComputeFixture&) = delete;
    ComputeFixture& operator=(const ComputeFixture&) = delete;

    std::uint64_t CodeAddress() const { return reinterpret_cast<std::uintptr_t>(code.data()); }
    std::uint64_t HeaderAddress() const { return reinterpret_cast<std::uintptr_t>(&header.shader); }

private:
    alignas(256) std::array<std::uint32_t, 2> code;
};

std::shared_ptr<const ShaderSnapshot> RegisteredSnapshot(const ComputeFixture& fixture) {
    const auto registry = Driver::Get().RegisteredShaders();
    Require(registry != nullptr, "shader registration published no registry");
    const auto found = registry->find(fixture.CodeAddress());
    Require(found != registry->end(), "shader registration published no snapshot for the program address");
    std::shared_ptr<const ShaderSnapshot> result;
    for (const auto& snapshot : found->second) {
        if (snapshot->headerAddress != fixture.HeaderAddress()) continue;
        Require(result == nullptr, "shader registration published two snapshots for one header");
        result = snapshot;
    }
    Require(result != nullptr, "shader registration published no snapshot for the header");
    return result;
}

void AwaitIdlePreparations() {
    AgcDriver::DriverDetail::SubmitRegistrationPreparation([] {});
    AgcDriver::DriverDetail::AwaitRegistrationPreparation();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (AgcDriver::DriverDetail::RegistrationPreparationsPending() != std::optional<std::size_t>{0} && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(AgcDriver::DriverDetail::RegistrationPreparationsPending() == std::optional<std::size_t>{0}, "registration preparation pool did not drain");
}

class HeldPreparationWorkers {
public:
    HeldPreparationWorkers() {
        AwaitIdlePreparations();
        const unsigned workers = AgcDriver::DriverDetail::RegistrationPreparationThreads();
        if (workers == 0) throw std::runtime_error("registration preparation pool has no workers");
        for (unsigned index = 0; index < workers; ++index) {
            AgcDriver::DriverDetail::SubmitRegistrationPreparation([state = state] {
                std::unique_lock lock(state->mutex);
                ++state->active;
                state->changed.notify_all();
                state->changed.wait(lock, [&] { return state->released; });
            });
        }
        std::unique_lock lock(state->mutex);
        const bool busy = state->changed.wait_for(lock, std::chrono::seconds(5), [&] { return state->active >= workers; });
        lock.unlock();
        if (!busy) {
            Release();
            throw std::runtime_error("registration preparation workers did not become busy");
        }
    }

    ~HeldPreparationWorkers() { Release(); }

    void Release() {
        {
            std::lock_guard lock(state->mutex);
            state->released = true;
        }
        state->changed.notify_all();
    }

private:
    struct State {
        std::mutex mutex;
        std::condition_variable changed;
        unsigned active = 0;
        bool released = false;
    };
    std::shared_ptr<State> state = std::make_shared<State>();
};

void DeferredOperations() {
    for (unsigned operation = 0; operation < 4; ++operation) {
        ShaderSnapshot snapshot{};
        std::promise<void> created;
        auto started = created.get_future();
        std::promise<void> completed;
        auto finished = completed.get_future();
        std::future<void> worker;
        bool deferred = false;
        bool blocked = false;
        {
            ShaderPreparationTransaction held;
            held.Hold();
            worker = std::async(std::launch::async, [&] {
                ShaderPreparationTransaction transaction;
                created.set_value();
                switch (operation) {
                case 0:
                    static_cast<void>(transaction.Read(snapshot));
                    break;
                case 1:
                    transaction.Edit(snapshot).rectangleRequested = true;
                    break;
                case 2:
                    transaction.Hold();
                    break;
                default: {
                    ShaderPreparationTransaction nested;
                    nested.Hold();
                    nested.Commit();
                    break;
                }
                }
                completed.set_value();
                transaction.Commit();
            });
            deferred = started.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
            blocked = finished.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout;
            held.Commit();
        }
        worker.get();
        Require(deferred, "deferred preparation did not start");
        Require(blocked, "deferred preparation accessed shared state without acquiring the writer");
        Require(snapshot.prepared->rectangleRequested == (operation == 1), "deferred preparation lost its committed edit");
    }
}

void PreparationWhilePublicationBlocked(const ComputeFixture& invalid, const char* expected) {
    ComputeFixture warm;
    warm.header.registers[2].value = 8;
    AgcDriverRegisterShader_nid_postfix(&warm.header.shader);
    std::future<void> worker;
    bool prepared = false;
    {
        ShaderPreparationTransaction held;
        held.Hold();
        worker = std::async(std::launch::async, [&] {
            ExpectFailure([&] { AgcDriverRegisterShader_nid_postfix(&invalid.header.shader); }, expected);
        });
        prepared = worker.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        held.Commit();
    }
    worker.get();
    Require(prepared, "private shader preparation waited for an unrelated publication transaction");
}

void DuplicateWhilePublicationBlocked(const ComputeFixture& invalid, const char* expected) {
    ComputeFixture warm;
    warm.header.registers[2].value = 16;
    AgcDriverRegisterShader_nid_postfix(&warm.header.shader);
    std::promise<void> created;
    auto started = created.get_future();
    std::future<void> duplicate;
    std::future<void> worker;
    bool duplicateStarted = false;
    bool duplicateBlocked = false;
    bool prepared = false;
    {
        ShaderPreparationTransaction held;
        held.Hold();
        duplicate = std::async(std::launch::async, [&] {
            created.set_value();
            AgcDriverRegisterShader_nid_postfix(&warm.header.shader);
        });
        duplicateStarted = started.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        duplicateBlocked = duplicate.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout;
        worker = std::async(std::launch::async, [&] {
            ExpectFailure([&] { AgcDriverRegisterShader_nid_postfix(&invalid.header.shader); }, expected);
        });
        prepared = worker.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        held.Commit();
    }
    duplicate.get();
    worker.get();
    Require(duplicateStarted, "duplicate shader registration did not start while publication was blocked");
    Require(duplicateBlocked, "duplicate shader registration bypassed the publication transaction");
    Require(prepared, "duplicate shader registration held the driver mutex while waiting for publication");
}

void NestedFailure(const ComputeFixture& invalid, const char* expected) {
    ShaderSnapshot pending{};
    {
        ShaderPreparationTransaction transaction;
        transaction.Edit(pending).registeredAbis.push_back({17});
        ExpectFailure([&] { AgcDriverRegisterShader_nid_postfix(&invalid.header.shader); }, expected);
        ExpectFailure([&] { transaction.Commit(); }, "transaction was aborted");
    }
    Require(pending.prepared->registeredAbis.empty(), "caught registration failure published the enclosing preparation transaction");
}

void FailedDuplicateWhilePublicationBlocked() {
    ComputeFixture failing(0xbf910001u);
    std::optional<HeldPreparationWorkers> heldPreparation;
    heldPreparation.emplace();
    AgcDriverRegisterShader_nid_postfix(&failing.header.shader);
    const auto initial = RegisteredSnapshot(failing);
    {
        std::lock_guard lock(initial->prepared->mutex);
        Require(initial->prepared->failure == nullptr && initial->prepared->pending, "the initial registration did not leave its failing preparation pending");
    }
    std::future<void> duplicate;
    {
        ShaderPreparationTransaction held;
        held.Hold();
        std::promise<void> entered;
        auto started = entered.get_future();
        duplicate = std::async(std::launch::async, [&] {
            entered.set_value();
            AgcDriverRegisterShader_nid_postfix(&failing.header.shader);
        });
        Require(started.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "the duplicate registration did not start");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        Require(duplicate.wait_for(std::chrono::seconds(0)) == std::future_status::timeout, "the duplicate registration did not wait for the publication transaction");
        heldPreparation.reset();
        {
            std::unique_lock lock(initial->prepared->mutex);
            const bool settled = initial->prepared->settled.wait_for(lock, std::chrono::seconds(10), [&] { return !initial->prepared->pending; });
            Require(settled && initial->prepared->failure != nullptr, "background preparation of the duplicate did not fail while publication was blocked");
        }
        Require(duplicate.wait_for(std::chrono::seconds(0)) == std::future_status::timeout, "the duplicate registration reused a preparation that failed while it waited");
        held.Commit();
    }
    duplicate.get();
    const auto retried = RegisteredSnapshot(failing);
    Require(retried != initial, "a duplicate with failed preparation was reused instead of prepared again");
    {
        std::unique_lock lock(retried->prepared->mutex);
        const bool settled = retried->prepared->settled.wait_for(lock, std::chrono::seconds(10), [&] { return !retried->prepared->pending; });
        Require(settled, "the retried registration did not finish preparation");
        Require(retried->prepared->failure != nullptr, "the retried registration unexpectedly prepared the failing shader");
    }
}

void ConcurrentNewRegistration(bool synchronous) {
    ComputeFixture fixture;
    fixture.header.registers[2].value = 32;
    std::optional<HeldPreparationWorkers> heldPreparation;
    if (!synchronous) heldPreparation.emplace();
    else AwaitIdlePreparations();
    const auto pendingBefore = AgcDriver::DriverDetail::RegistrationPreparationsPending();
    Require(pendingBefore.has_value(), "registration preparation backlog was unavailable before concurrent registration");
    std::future<void> first;
    std::future<void> second;
    {
        ShaderPreparationTransaction held;
        held.Hold();
        std::promise<void> start;
        const auto started = start.get_future().share();
        std::atomic<unsigned> entered{0};
        try {
            first = std::async(std::launch::async, [&, started] {
                started.wait();
                entered.fetch_add(1, std::memory_order_acq_rel);
                AgcDriverRegisterShader_nid_postfix(&fixture.header.shader);
            });
            second = std::async(std::launch::async, [&, started] {
                started.wait();
                entered.fetch_add(1, std::memory_order_acq_rel);
                AgcDriverRegisterShader_nid_postfix(&fixture.header.shader);
            });
        } catch (...) {
            start.set_value();
            throw;
        }
        start.set_value();
        const auto startDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (entered.load(std::memory_order_acquire) != 2) {
            if (std::chrono::steady_clock::now() >= startDeadline) throw std::runtime_error("concurrent registration threads did not start");
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        Require(first.wait_for(std::chrono::seconds(0)) == std::future_status::timeout && second.wait_for(std::chrono::seconds(0)) == std::future_status::timeout, "a new shader registration published before the held preparation transaction ended");
        held.Commit();
    }
    first.get();
    second.get();
    const auto pendingAfter = AgcDriver::DriverDetail::RegistrationPreparationsPending();
    Require(pendingAfter.has_value(), "registration preparation backlog was unavailable after concurrent registration");
    const auto expectedQueued = synchronous ? std::size_t{0} : std::size_t{1};
    Require(*pendingAfter - *pendingBefore == expectedQueued, "concurrent registration of one new shader queued background work for both copies instead of publishing one");
    heldPreparation.reset();
    AgcDriver::DriverDetail::AwaitRegistrationPreparation();
    const auto snapshot = RegisteredSnapshot(fixture);
    {
        std::lock_guard lock(snapshot->prepared->mutex);
        Require(snapshot->prepared->failure == nullptr, "concurrent registration did not prepare the published shader");
        Require(!snapshot->prepared->entries.empty(), "concurrent registration left the published shader without entries");
    }
}

void ConcurrentRegistrations() {
    std::array<ComputeFixture, 4> fixtures;
    constexpr std::size_t workerCount = 8;
    std::promise<void> start;
    const auto started = start.get_future().share();
    std::vector<std::future<void>> workers;
    workers.reserve(workerCount);
    for (std::size_t index = 0; index < fixtures.size(); ++index) {
        fixtures[index].header.registers[2].value = static_cast<std::uint32_t>(index + 1);
    }
    try {
        for (std::size_t worker = 0; worker < workerCount; ++worker) {
            const auto index = worker % fixtures.size();
            workers.push_back(std::async(std::launch::async, [&, index] {
                started.wait();
                const auto* shader = &fixtures[index].header.shader;
                AgcDriverRegisterShader_nid_postfix(shader);
                AgcDriverResolveShaderAbi_nid_postfix(shader, {}, {});
                AgcDriverRegisterShader_nid_postfix(shader);
            }));
        }
    } catch (...) {
        start.set_value();
        throw;
    }
    start.set_value();
    for (auto& worker : workers) worker.get();
    AgcDriver::DriverDetail::AwaitRegistrationPreparation();
    std::vector<std::uint32_t> commands;
    for (const auto& fixture : fixtures) {
        for (const auto reg : fixture.header.registers) commands.insert(commands.end(), {0xc0017600u, reg.offset, reg.value});
        commands.insert(commands.end(), {0xc0031500u, 1, 1, 1, 0x8041});
    }
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "concurrent registration dispatch submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

}

int main() {
    try {
        DeferredOperations();
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        const bool synchronous = std::getenv("APS5_SYNC_SHADER_PREPARE") != nullptr;
        ComputeFixture invalid(synchronous ? 0xbf910001u : 0xbf800000u);
        if (!synchronous) invalid.header.registers[2].value = 0;
        const auto* expected = synchronous ? "s_sendmsghalt 1 at pc 0 halts the wave" : "COMPUTE_NUM_THREAD_X/Y/Z must be nonzero";
        PreparationWhilePublicationBlocked(invalid, expected);
        DuplicateWhilePublicationBlocked(invalid, expected);
        NestedFailure(invalid, expected);
        if (!synchronous) FailedDuplicateWhilePublicationBlocked();
        ConcurrentNewRegistration(synchronous);
        ConcurrentRegistrations();
        AgcDriverShutdown_nid_postfix();
        std::cout << "concurrent shader registration tests passed (" << (synchronous ? "synchronous" : "asynchronous") << ")\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
