#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Cb/include/Registers.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/DcbDraw/include/DrawIndexed.hpp"
#include "prx/libSceAgc/DcbDraw/include/DrawNonIndexed.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"
#include "prx/libSceAgc/DcbFlow/include/Sync.hpp"
#include "prx/libSceAgc/Patch/include/Nop.hpp"
#include "prx/libSceAgc/Patch/include/Rewind.hpp"
#include "prx/libSceAgc/Predication/include/Predication.hpp"
#include "prx/libSceAgcDriver/include/AgcDriver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawRegisterKey.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/Submission.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::shared_ptr<DispatchVariant> Variant(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::uint32_t> words, bool share) {
        auto variant = std::make_shared<DispatchVariant>();
        variant->runs.assign(runs.begin(), runs.end());
        variant->words.assign(words.begin(), words.end());
        variant->compiled = std::make_shared<ShaderRecompiler::RecompileResult>();
        if (share) ShareCapturedWords(*variant);
        return variant;
    }

    static bool Insert(std::uint64_t key, const std::shared_ptr<DispatchVariant>& variant) {
        std::vector<std::shared_ptr<DispatchVariant>> fresh{variant};
        auto& driver = Driver::Get();
        driver.insertDrawEntry(key, fresh, nullptr);
        std::lock_guard lock(driver.drawCacheMutex);
        return driver.drawCache.contains(key);
    }

    static bool Has(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.drawCacheMutex);
        return driver.drawCache.contains(key);
    }

    static void Erase(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.drawCacheMutex);
        if (const auto found = driver.drawCache.find(key); found != driver.drawCache.end()) {
            const auto entry = found->second;
            driver.eraseDrawEntry(key, entry);
        }
    }

    static void Clear() {
        auto& driver = Driver::Get();
        std::vector<std::uint64_t> keys;
        {
            std::lock_guard lock(driver.drawCacheMutex);
            for (const auto& [key, entry] : driver.drawCache) keys.push_back(key);
        }
        for (const auto key : keys) Erase(key);
    }

    static std::uint64_t Bytes() {
        return Driver::Get().DrawCacheSize().variantBytes;
    }

    static std::shared_ptr<DispatchVariant> DispatchVariantOver(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::uint32_t> words, bool share = true) {
        auto variant = std::make_shared<DispatchVariant>();
        variant->runs.assign(runs.begin(), runs.end());
        variant->words.assign(words.begin(), words.end());
        variant->compiled = std::make_shared<ShaderRecompiler::RecompileResult>();
        if (share) Driver::ShareDispatchWords(*variant);
        return variant;
    }

    static bool InsertDispatch(std::uint64_t key, std::shared_ptr<DispatchVariant> variant) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.dispatchCacheMutex);
        std::shared_ptr<DispatchVariant> attached;
        driver.storeDispatchVariant(key, std::move(variant), nullptr, attached);
        return driver.dispatchCache.contains(key);
    }

    static bool HasDispatch(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.dispatchCacheMutex);
        return driver.dispatchCache.contains(key);
    }

    static void EraseDispatch(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.dispatchCacheMutex);
        if (const auto found = driver.dispatchCache.find(key); found != driver.dispatchCache.end()) driver.eraseDispatchEntry(found);
    }

    static void ClearDispatch() {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.dispatchCacheMutex);
        while (!driver.dispatchCache.empty()) driver.eraseDispatchEntry(driver.dispatchCache.begin());
    }

    static std::uint64_t DispatchBytes() {
        return Driver::Get().DispatchCacheSize().variantBytes;
    }

    static std::vector<ShaderRecompiler::MemoryRegion> Regions(const DispatchVariant& variant) {
        std::vector<ShaderRecompiler::MemoryRegion> regions;
        Driver::Get().appendEntryRegions(variant, regions);
        return regions;
    }

    static EntryOutcome Validate(const DispatchVariant& variant) {
        const auto regions = Regions(variant);
        std::uint64_t imagesFlushed = 0, runsSynced = 0;
        std::optional<SampledReadScope> sampling;
        return Driver::Get().validateVariant(0x1000, 0, variant, regions, imagesFlushed, runsSynced, sampling);
    }
};

}

namespace {

std::chrono::steady_clock::time_point mainStart;

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

template<typename TAction>
void expectFailure(TAction action, const char* text) {
    try { action(); }
    catch (const std::runtime_error& error) {
        check(std::string(error.what()).find(text) != std::string::npos, error.what());
        return;
    }
    throw std::runtime_error("expected PM4 rejection");
}

std::vector<std::uint32_t> makePacket(std::uint32_t opcode, std::initializer_list<std::uint32_t> payload, std::uint32_t flags = 0) {
    std::vector<std::uint32_t> result{0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u) | flags};
    result.insert(result.end(), payload);
    return result;
}

std::uint32_t low(const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer)); }
std::uint32_t high(const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer) >> 32u); }

void execute(AgcDriver::QueueState& state, const std::vector<std::uint32_t>& packet) {
    AgcDriver::DriverDetail::RegisterStateKey(state);
    AgcDriver::Pm4::Validate(packet, 0);
    AgcDriver::Pm4::Execute(packet, state);
    check(AgcDriver::DriverDetail::RegisterStateKey(state) == AgcDriver::DriverDetail::RegisterStateKey(state, false, false), "PM4 changed registers without updating their fingerprint");
}

void testCatalog() {
    std::set<std::uint32_t> values;
    for (const auto& opcode : AgcDriver::Pm4::Opcodes) {
        check(values.insert(opcode.value).second, "duplicate PM4 opcode");
        const auto packet = makePacket(opcode.value, {0});
        check(AgcDriver::Pm4::Name(packet[0]) == opcode.name && AgcDriver::Pm4::KnownName(packet[0]) == opcode.name, "opcode name mismatch");
        const auto reason = AgcDriver::Pm4::UnsupportedReason(packet[0]);
        if (!reason.empty()) expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0); }, std::string(reason).c_str());
    }
    check(values.size() == 58, "reference opcode catalog is incomplete");
    check(AgcDriver::Pm4::Name(makePacket(0x3a, {0})[0]) == "DRAW_INDEX_MULTI_INST", "opcode 0x3a is not DRAW_INDEX_MULTI_INST");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0xff, {0}), 0); }, "not known");
    check(AgcDriver::Pm4::KnownName(makePacket(0xff, {0})[0]).empty() && AgcDriver::Pm4::Name(makePacket(0xff, {0})[0]) == "UNKNOWN_0xff", "an unknown opcode is named");
    const std::array<std::pair<std::uint32_t, const char*>, 11> custom{{
        {5, "DRAW_RESET"}, {6, "WAIT_FLIP_DONE"}, {9, "DISPATCH_RESET"}, {11, "PUSH_MARKER"},
        {12, "POP_MARKER"}, {20, "ACQUIRE_MEM_CUSTOM"}, {21, "WRITE_DATA_CUSTOM"}, {23, "FLIP"},
        {24, "RELEASE_MEM_CUSTOM"}, {25, "DMA_DATA_CUSTOM"}, {26, "CONTEXT_STATE"}
    }};
    for (const auto& [id, name] : custom) {
        const auto header = makePacket(0x10, {0}, id << 2)[0];
        check(AgcDriver::Pm4::Name(header) == name && AgcDriver::Pm4::KnownName(header) == name, "custom opcode name mismatch");
    }
}

void testLodStatsSkipped() {
    alignas(64) std::array<std::uint32_t, 16> stats;
    stats.fill(0xa5a5a5a5u);
    const auto before = stats;
    const auto packet = makePacket(0x8e, {sizeof(stats), low(stats.data()), high(stats.data()), 0x10051004u});
    check(packet[0] == 0xc0038e00u, "the LOD statistics header is not the one sceAgcDcbGetLodStats emits");
    AgcDriver::QueueState state;
    execute(state, packet);
    check(stats == before, "the LOD statistics packet wrote its buffer");
    check(state.markers.empty() && state.indexBase == 0 && !state.indexBufferSize && state.instanceCount == 1 && state.predication.operation == 0 && !state.savedContext && state.constantRam.empty(), "the LOD statistics packet reached queue state");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x8e, {sizeof(stats), low(stats.data()) | 0x20u, high(stats.data()), 0}), 0); }, "LOD statistics");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x8e, {sizeof(stats), low(stats.data()), high(stats.data()), 0x40000000u}), 0); }, "LOD statistics");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x8e, {sizeof(stats), low(stats.data()), high(stats.data())}), 0); }, "packet size");
}

void testPrimeUtcl2() {
    AgcDriver::QueueState state;
    state.context[0x318u] = 0x12345678u;
    state.shader[0x240u] = 0xabcdef01u;
    state.markers.emplace_back("before prime");
    for (const auto control : {0u, 15u, 0x40000000u, 0x4000000fu}) {
        const auto packet = makePacket(0x5d, {control, 0xffffc000u, 0x1122u, 0x3fffu});
        AgcDriver::Pm4::Validate(packet, 0);
        AgcDriver::Pm4::Execute(packet, state);
        check(state.context.at(0x318u) == 0x12345678u && state.shader.at(0x240u) == 0xabcdef01u && state.markers.size() == 1, "translation prefetch changed queue state");
    }
}

void testNopPad() {
    check(AgcDriver::Pm4::PacketWords(0xffff1000u) == 1, "the one-dword NOP is not one dword");
    for (const auto queue : {0u, 0x20u}) AgcDriver::Pm4::Validate(std::vector<std::uint32_t>{0xffff1000u}, queue);
    expectFailure([] { AgcDriver::Pm4::Validate(std::vector<std::uint32_t>{0xffff1000u, 0}, 0); }, "filler size");
    check(AgcDriver::Pm4::PacketWords(0xffff1002u) == 0x4001, "a NOP with count 0x3fff and header flags is not sized by its count");
    for (const std::uint32_t count : {1u, 2u, 5u}) {
        std::array<std::uint32_t, 8> words{};
        CommandBuffer buffer{};
        buffer.bottom = buffer.cursor_up = words.data();
        buffer.top = buffer.cursor_down = words.data() + words.size();
        sceAgcSetPacketPredication(sceAgcCbNop_nid_postfix(&buffer, count), 1);
        const std::vector<std::uint32_t> packet(words.data(), buffer.cursor_up);
        check((packet[0] & 1u) != 0 && AgcDriver::Pm4::PacketWords(packet[0]) == count, "a predicated NOP has another size than its builder wrote");
        for (const auto queue : {0u, 0x20u}) AgcDriver::Pm4::Validate(packet, queue);
        AgcDriver::QueueState state;
        execute(state, packet);
    }
    {
        alignas(4) std::uint32_t condition = 0;
        std::array<std::uint32_t, 8> words{};
        CommandBuffer buffer{};
        buffer.bottom = buffer.cursor_up = words.data();
        buffer.top = buffer.cursor_down = words.data() + words.size();
        auto* emptyCondExec = sceAgcDcbCondExec(&buffer, &condition, 0);
        const std::array<std::uint32_t, 4> condPayload{emptyCondExec[1], emptyCondExec[2], emptyCondExec[3], emptyCondExec[4]};
        check(sceAgcSetNop(emptyCondExec) == 0 && emptyCondExec[0] == 0xc0031000u && buffer.cursor_up == words.data() + 5,
            "an empty COND_EXEC was not turned into a five-dword NOP in place");
        check(emptyCondExec[1] == 0u && std::equal(condPayload.begin() + 1, condPayload.end(), emptyCondExec + 2),
            "the patched NOP has unexpected payload words");
        const std::vector<std::uint32_t> packet(words.data(), buffer.cursor_up);
        for (const auto queue : {0u, 0x20u}) AgcDriver::Pm4::Validate(packet, queue);
        AgcDriver::QueueState state;
        execute(state, packet);
    }
    for (const auto emitCondExec : {sceAgcDcbCondExec, sceAgcAcbCondExec}) {
        for (const auto address : {std::uintptr_t{0x1068740000ull}, std::uintptr_t{0x1068750000ull}, std::uintptr_t{0x106875fffcull}, std::uintptr_t{0x1068760000ull}}) {
            std::array<std::uint32_t, 5> words{};
            CommandBuffer buffer{};
            buffer.bottom = buffer.cursor_up = words.data();
            buffer.top = buffer.cursor_down = words.data() + words.size();
            const auto* condition = reinterpret_cast<const volatile std::uint32_t*>(address);
            auto* pkt = emitCondExec(&buffer, condition, 0);
            check(pkt == words.data() && pkt[1] == static_cast<std::uint32_t>(address), "COND_EXEC encoded an unexpected address");
            check(sceAgcSetNop(pkt) == 0 && pkt[0] == 0xc0031000u && pkt[1] == 0u, "the patched NOP has an unexpected header or marker word");
            AgcDriver::Pm4::Validate({pkt, 5}, 0);
            AgcDriver::Pm4::Validate({pkt, 5}, 0x20);
            AgcDriver::QueueState queue;
            AgcDriver::Pm4::Execute({pkt, 5}, queue);
        }
    }
    AgcDriver::Pm4::Validate(makePacket(0x10, {0}), 0);
    std::vector<std::uint32_t> largest(0x4000, 0);
    largest[0] = 0xfffe1000u;
    check(AgcDriver::Pm4::PacketWords(largest[0]) == largest.size(), "the largest counted NOP is not sized by its count");
    AgcDriver::Pm4::Validate(largest, 0);
}

void testWorkloadNopPayloadsIgnored() {
    AgcDriver::QueueState state;
    for (const auto& packet : {
        makePacket(0x10, {1, 0x18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}),
        makePacket(0x10, {1, 33, 0xffffffffu, 0xfffffffdu, 0, 0, 0, 0, 0, 0, 0}),
        makePacket(0x10, {1, 0, 0, 0, 0, 0, 0, 0}),
    }) execute(state, packet);
    check(state.markers.empty() && state.indexBase == 0 && !state.indexBufferSize && state.indexType == 0 &&
        state.instanceCount == 1 && state.predication.operation == 0 && state.predication.address == 0 &&
        state.shader.begin() == state.shader.end() && !state.savedContext && state.constantRam.empty(),
        "a workload NOP payload reached queue state");
}

void testRegisters() {
    AgcDriver::QueueState state;
    execute(state, makePacket(0x79, {0x242, 4}));
    check(state.userConfig.at(0x242) == 4, "primitive type register write was lost");
    execute(state, makePacket(0x79, {0x242, 6}));
    check(state.userConfig.at(0x242) == 6, "primitive type register update was lost");
    const std::array<std::uint32_t, 3> indirectOpcodes{0x9f, 0x63, 0x64};
    for (auto opcode : indirectOpcodes) {
        std::array<std::uint32_t, 6> pairs{0x10, 41, 0x11, 42, 0x10, 43};
        auto packet = makePacket(opcode, {low(pairs.data()), high(pairs.data()), 0x80000000, 3});
        execute(state, packet);
        const auto& registers = opcode == 0x9f ? state.context : opcode == 0x63 ? state.shader : state.userConfig;
        check(registers.at(0x10) == 43 && registers.at(0x11) == 42, "indirect register order or bank lost");
        pairs[0] = 0x12;
        pairs[4] = 0xffffffffu;
        execute(state, packet);
        check(registers.at(0x12) == 41 && registers.at(0x11) == 42, "the 0xffffffff register sentinel entry was not skipped");
        std::array<std::uint32_t, 2> values{0x11223344, 0x55667788};
        execute(state, makePacket(opcode, {low(values.data()), high(values.data()), 0x0a, 2}));
        check(registers.at(0x0a) == 0x11223344 && registers.at(0x0b) == 0x55667788, "consecutive indirect registers lost");
        expectFailure([&] { execute(state, makePacket(opcode, {low(values.data()), high(values.data()), 0xffff, 2})); }, "indirect-register");
        expectFailure([&] { execute(state, makePacket(opcode, {low(values.data()), high(values.data()), 0x4000000a, 2})); }, "indirect-register");
        packet[1] = 0x1000;
        packet[2] = 0;
        expectFailure([&] { execute(state, packet); }, "guest");
        packet[3] = 0x10000;
        expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0); }, "control");
    }
    execute(state, makePacket(0x69, {0x11, 50, 51}));
    check(state.context.at(0x11) == 50 && state.context.at(0x12) == 51, "direct registers not sequential");
    execute(state, makePacket(0x69, {0xffffffffu, 52, 53}));
    check(state.context.at(0x11) == 50 && state.context.at(0x12) == 51, "a direct register packet with the 0xffffffff sentinel wrote a register");
    execute(state, makePacket(0x7a, {0x10, 60}));
    check(state.userConfig.at(0x10) == 60, "uconfig index zero failed");
    execute(state, makePacket(0x7a, {0x20000243, 0x441}));
    check(state.indexType == 1 && state.userConfig.at(0x243) == 0x441, "indexed VGT_INDEX_TYPE write lost state");
    execute(state, makePacket(0x7a, {0x10000242, 0x11}));
    check(state.userConfig.at(0x242) == 0x11, "indexed VGT_PRIMITIVE_TYPE write lost state");
    expectFailure([&] { execute(state, makePacket(0x7a, {0x10000010, 1})); }, "bank selection");
    expectFailure([&] { execute(state, makePacket(0x7a, {0x10000243, 1})); }, "bank selection");
    expectFailure([&] { execute(state, makePacket(0x7a, {0x20000242, 1})); }, "bank selection");
    execute(state, makePacket(0x28, {0x80000000, 0x80000000}));
    execute(state, makePacket(0x28, {0, 0}));
    execute(state, makePacket(0x28, {0, 0x80018001u}));
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x28, {0, 0x80018003u}), 0); }, "shadowing");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x28, {0x80000001, 0x80000000}), 0); }, "shadowing");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x28, {0x80000000, 0x80000002}), 0); }, "shadowing");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x28, {0x80000000, 0x80000000}), 0x20); }, "compute queue");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x28, {0x80000000}), 0); }, "packet size");
    expectFailure([&] { execute(state, makePacket(0x69, {0xffff, 1, 2})); }, "overflow");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x9f, {0, 0, 0x80000000, 0}), 0x20); }, "compute");
}

std::string validationMessage(const std::vector<std::uint32_t>& packet, std::uint32_t queue) {
    try { AgcDriver::Pm4::Validate(packet, queue); }
    catch (const std::runtime_error& error) { return error.what(); }
    return {};
}

void testValidationMessages() {
    for (std::uint32_t opcode = 0; opcode < 256; ++opcode) {
        for (std::uint32_t flags = 0; flags < 256; ++flags) {
            auto packet = makePacket(opcode, {0, 0, 0, 0, 0, 0, 0, 0, 0}, flags);
            const auto reason = std::string(AgcDriver::Pm4::UnsupportedReason(packet[0]));
            const bool predicatedNested = opcode == 0x3f && (flags & 1u) != 0;
            if (reason.empty() || predicatedNested) continue;
            check(validationMessage(packet, 0) == reason, "an unsupported opcode is not rejected with its reason");
            check(validationMessage(packet, 0x20) == reason, "an unsupported opcode is not rejected with its reason on a compute queue");
        }
    }
    for (const auto opcode : {0x69u, 0x76u, 0x79u, 0x7au}) {
        check(validationMessage(makePacket(opcode, {0x10, 1}), 0).empty(), "a register write was rejected");
        check(validationMessage(makePacket(opcode, {0x10, 1, 2}, 6), 0).empty(), "a register write with the filter and shader type flags was rejected");
        check(validationMessage(makePacket(opcode, {0x10, 1}, 7), 0).empty(), "a predicated register write was rejected");
        check(validationMessage(makePacket(opcode, {0x10, 1}, 8), 0) == "PM4 header flags 0x8 are not implemented", "register write header flags message changed");
        check(validationMessage(makePacket(opcode, {0x10, 1}, 0xf6), 0) == "PM4 header flags 0xf6 are not implemented", "register write header flags message changed");
        check(validationMessage(makePacket(opcode, {0x10}), 0).empty(), "a register write without values was rejected");
        check(validationMessage(makePacket(opcode, {0xffffffffu, 1}), 0) == (opcode == 0x7a ? "indexed register bank selection is not implemented" : ""), "register sentinel message changed");
        check(validationMessage(makePacket(opcode, {0x1000000f, 1}), 0) == (opcode == 0x7a ? "indexed register bank selection is not implemented" : ""), "a register bank selector message changed");
        check(validationMessage(makePacket(opcode, {0x8000, 1, 2, 3}), 0).empty(), "a register write was rejected");
        check(validationMessage(makePacket(opcode, {0xffff, 1, 2}), 0) == "register range overflow", "register range overflow message changed");
        check(validationMessage(makePacket(opcode, {0x20000, 1}), 0).find("extended register semantics are not implemented (offset dword 0x00020000)") == 0, "extended register message changed");
        const auto compute = validationMessage(makePacket(opcode, {0x10, 1}), 0x20);
        check(compute == (opcode == 0x76 ? "" : "graphics packet in compute queue"), "compute queue register write message changed");
    }
    for (const auto opcode : {0x69u, 0x76u, 0x79u, 0x7au}) {
        for (std::uint32_t flags = 0; flags < 256u; ++flags) {
            std::string expected;
            if ((flags & ~7u) != 0) {
                char text[64];
                std::snprintf(text, sizeof(text), "PM4 header flags 0x%x are not implemented", flags);
                expected = text;
            }
            check(validationMessage(makePacket(opcode, {0x10, 1, 2}, flags), 0) == expected, "a register write accepts header flags beyond the predicate, shader type and filter bits, or rejects one of them");
        }
    }
    check(validationMessage(makePacket(0x10, {0}), 0).empty() && validationMessage(makePacket(0x10, {0x1234, 5, 6}), 0x20).empty(), "a plain NOP was rejected");
    for (const auto queue : {0u, 0x20u}) {
        for (const auto payload : {0x68750000u, 0x687500ffu, 0x68755220u, 0x6875ffffu}) check(validationMessage(makePacket(0x10, {payload, 1}), queue).empty(), "a NOP whose payload starts with the typed user-data tag was rejected");
        std::vector<std::uint32_t> padding(64, 0x68755220u);
        padding[0] = 0xc03e1000u;
        check(validationMessage(padding, queue).empty(), "a 64-dword NOP whose payload starts with the typed user-data tag was rejected");
        for (const auto flip : {0x68750777u, 0x68750778u}) check(validationMessage(makePacket(0x10, {flip}), queue) == "legacy flip markers are not implemented", "the legacy flip marker message changed");
    }
    check(validationMessage(makePacket(0x10, {0x68740000u}), 0).empty(), "a NOP close to the typed user-data tag was rejected");
    check(validationMessage(makePacket(0x10, {0}, 3), 0) == "unsupported NOP header flags", "the NOP header flags message changed");
    check(validationMessage(makePacket(0x10, {0, 0, 0, 0, 0}, 0x5d), 0) == "unsupported NOP header flags", "a predicated flip was accepted as a NOP");
    check(validationMessage(makePacket(0x10, {0, 0, 0}, 0x19), 0) == "unsupported NOP header flags", "a predicated rendering wait was accepted as a NOP");
    check(validationMessage(makePacket(0x10, {0}, 2), 0) == "unsupported NOP header flags", "the NOP header flags message changed");
    check(validationMessage(makePacket(0x10, {0}, 4), 0) == "custom packet has no implemented contract in the reference dispatch table", "an unknown custom NOP message changed");
    check(validationMessage(makePacket(0x7a, {0x10000010, 1}), 0) == "indexed register bank selection is not implemented", "indexed bank message changed");
    check(validationMessage(makePacket(0x7a, {0x20000243, 1}), 0).empty(), "an indexed index type write was rejected");
    check(validationMessage(makePacket(0x79, {0x342, 4}, 1), 0x20).empty(), "a tag marker was rejected on a compute queue");
    check(validationMessage(makePacket(0x79, {0x342}, 1), 0).empty(), "a write of no values at the tag register was rejected");
    check(validationMessage(makePacket(0x79, {0x342, 4}, 0), 0).empty(), "an unpredicated write of the tag register was rejected");
}

void testContextRegRmw() {
    AgcDriver::QueueState state;
    execute(state, makePacket(0x69, {0x202, 0x12345678}));
    const auto before = AgcDriver::DriverDetail::RegisterStateKey(state);
    execute(state, {0xc0025100, 0x202, 0x00ff00ff, 0x005500aa});
    check(state.context.at(0x202) == 0x125556aa, "CONTEXT_REG_RMW lost preserved or replaced bits");
    check(AgcDriver::DriverDetail::RegisterStateKey(state) != before, "CONTEXT_REG_RMW did not change the fingerprint");
    execute(state, makePacket(0x69, {0x202, 0x12345678}));
    execute(state, makePacket(0x51, {0x202, 0x00ff00ff, 0xff55ffaa}));
    check(state.context.at(0x202) == 0x125556aa, "CONTEXT_REG_RMW used data outside the mask");
    alignas(4) std::uint32_t readback = 0;
    execute(state, makePacket(0x40, {0x00100200, 0xa202, 0, low(&readback), high(&readback)}));
    check(readback == 0x125556aa, "COPY_DATA did not read the CONTEXT_REG_RMW value");
    execute(state, makePacket(0x51, {0x202, 0, 0xffffffffu}));
    check(state.context.at(0x202) == 0x125556aa, "zero-mask CONTEXT_REG_RMW changed the register");
    execute(state, makePacket(0x51, {0x202, 0xffffffffu, 0xabcdef01}));
    check(state.context.at(0x202) == 0xabcdef01, "full-mask CONTEXT_REG_RMW did not replace the register");
    for (const auto& packet : {makePacket(0x51, {0x202, 0}), makePacket(0x51, {0x202, 0, 0, 0})})
        expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0); }, "packet size");
    expectFailure([&] { execute(state, makePacket(0x51, {0xffff, 0, 0})); }, "no known value");
    expectFailure([&] { execute(state, makePacket(0x51, {0xffff, 0xffffffffu, 1})); }, "no known value");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x51, {0x202, 0, 0}), 0x20); }, "compute queue");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x51, {0x10000, 0, 0}), 0); }, "reserved offset");
    AgcDriver::QueueState reset;
    check(!reset.context.empty(), "context reset state is empty");
    const auto [offset, value] = *reset.context.begin();
    execute(reset, makePacket(0x51, {offset, 0xff, 0x5a}));
    check(reset.context.at(offset) == ((value & ~0xffu) | 0x5au), "CONTEXT_REG_RMW did not read a defined reset value");
}

void testRegisterFile() {
    AgcDriver::Registers registers{{0x300, 3}, {0x10, 1}, {0x41, 2}};
    check(registers.size() == 3 && !registers.contains(0x11) && registers.at(0x41) == 2, "register file lookup");
    check(registers.find(0x12) == registers.end() && registers.find(0x10)->second == 1, "register file find");
    check(!registers.emplace(0x10, 9).second && registers.at(0x10) == 1, "register file emplace replaced a value");
    check(registers.insert_or_assign(0x10, 7).second == false && registers.at(0x10) == 7, "register file assignment");
    check(registers.lower_bound(0x11)->first == 0x41 && registers.upper_bound(0x41)->first == 0x300 && registers.lower_bound(0x301) == registers.end(), "register file bounds");
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    for (const auto& [offset, value] : registers) order.emplace_back(offset, value);
    check(order == std::vector<std::pair<std::uint32_t, std::uint32_t>>{{0x10, 7}, {0x41, 2}, {0x300, 3}}, "register file order");
    std::vector<std::pair<std::uint32_t, std::uint32_t>> visited;
    registers.ForEach([&](std::uint32_t offset, std::uint32_t value) { visited.emplace_back(offset, value); });
    check(visited == order, "register file visit order");
    auto copy = registers;
    copy[0x7000] = 5;
    check(copy.size() == 4 && registers.size() == 3 && !registers.contains(0x7000) && !(copy == registers), "register file copy");
    check(copy.erase(0x7000) == 1 && copy.erase(0x7000) == 0 && copy == registers, "register file erase");
    visited.clear();
    copy.ForEach([&](std::uint32_t offset, std::uint32_t value) { visited.emplace_back(offset, value); });
    check(visited == order, "register file visited an erased register");
    bool threw = false;
    try {
        static_cast<void>(registers.at(0x42));
    } catch (const std::out_of_range&) {
        threw = true;
    }
    check(threw, "register file read an unset register");
}

void testContextAndBases() {
    AgcDriver::QueueState state;
    check(state.context.at(0x1b6) == 0, "the starting context changed SPI_PS_IN_CONTROL");
    check(state.context.contains(0x280) && state.context.at(0x280) == 0x00080008u && state.context.contains(0x281) && state.context.at(0x281) == 0xffff0000u, "initial point context differs from the SDK defaults");
    check(state.context.contains(0x282) && state.context.at(0x282) == 8u, "initial PA_SU_LINE_CNTL differs from the SDK default of a one-pixel width");
    execute(state, makePacket(0x69, {0x280, 0x00180018u, 0x00400008u}));
    check(state.context.at(0x280) == 0x00180018u && state.context.at(0x281) == 0x00400008u, "explicit point size and limits were not stored");
    execute(state, makePacket(0x69, {0x282, 0x10u}));
    check(state.context.at(0x282) == 0x10u, "an explicit line width was not stored");
    for (const auto offset : {0x010u, 0x011u, 0x10bu, 0x10cu, 0x10du}) execute(state, makePacket(0x69, {offset, 0xffffffffu}));
    execute(state, makePacket(0x12, {0}));
    for (const auto offset : {0x010u, 0x011u, 0x10bu, 0x10cu, 0x10du}) check(state.context.at(offset) == 0, "CLEAR_STATE did not restore depth and stencil defaults");
    check(state.context.at(0x280) == 0x00080008u && state.context.at(0x281) == 0xffff0000u, "CLEAR_STATE did not restore point size and limits");
    check(state.context.contains(0x282) && state.context.at(0x282) == 8u, "CLEAR_STATE did not restore the line width");
    check(state.context.at(0x1b6) == 2u, "CLEAR_STATE did not leave SPI_PS_IN_CONTROL at its clear-state NUM_INTERP of 2");
    execute(state, makePacket(0x69, {0x10, 17}));
    execute(state, makePacket(0x76, {0x20c, 2}));
    execute(state, makePacket(0x10, {3, 0}, 0x68));
    check(state.context == AgcDriver::ClearStateContextRegisters() && state.context.at(0x1b6) == 2u && state.shader.at(0x20c) == 2, "push-clear reset wrong state");
    expectFailure([&] { execute(state, makePacket(0x10, {1, 0}, 0x68)); }, "already pushed");
    execute(state, makePacket(0x69, {0x10, 19}));
    execute(state, makePacket(0x69, {0x280, 0x00100010u, 0x00800010u}));
    execute(state, makePacket(0x69, {0x282, 0x20u}));
    execute(state, makePacket(0x10, {2, 0}, 0x68));
    check(state.context.at(0x282) == 8u, "context pop did not restore the saved line width");
    check(state.context.at(0x280) == 0x00080008u && state.context.at(0x281) == 0xffff0000u, "context pop did not restore saved point size and limits");
    check(state.context.at(0x10) == 17, "pop did not restore context");
    expectFailure([&] { execute(state, makePacket(0x10, {2, 0}, 0x68)); }, "not been pushed");
    execute(state, makePacket(0x69, {0x10, 23}));
    execute(state, makePacket(0x12, {1}));
    check(state.savedContext.has_value() && state.context.at(0x10) == 23, "CLEAR_STATE push changed the context or did not save it");
    expectFailure([&] { execute(state, makePacket(0x12, {1})); }, "already pushed");
    execute(state, makePacket(0x69, {0x10, 29}));
    execute(state, makePacket(0x12, {2}));
    check(!state.savedContext.has_value() && state.context.at(0x10) == 23, "CLEAR_STATE pop did not restore the pushed context");
    expectFailure([&] { execute(state, makePacket(0x12, {2})); }, "not been pushed");
    execute(state, makePacket(0x12, {3}));
    check(state.savedContext.has_value() && state.context == AgcDriver::ClearStateContextRegisters(), "CLEAR_STATE push-clear did not save and clear the context");
    execute(state, makePacket(0x12, {2}));
    check(state.context.at(0x10) == 23, "pop after CLEAR_STATE push-clear did not restore the context");
    for (const auto command : {4u, 0xfu}) expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x12, {command}), 0); }, "commands above 3");
    alignas(8) std::array<std::uint32_t, 4> arguments{7, 8, 9, 0};
    execute(state, makePacket(0x11, {1, low(arguments.data()), high(arguments.data())}, 2));
    auto packet = makePacket(0x16, {0, 0x8041});
    AgcDriver::Pm4::Validate(packet, 0);
    auto resolved = AgcDriver::Pm4::ResolveDispatch(packet, state);
    check(resolved == std::array<std::uint32_t, 5>{0xc0031500, 7, 8, 9, 0x8041}, "base-relative dispatch arguments changed");
    packet = makePacket(0x16, {low(arguments.data()), high(arguments.data()), 0x41});
    AgcDriver::Pm4::Validate(packet, 0x20);
    check(AgcDriver::Pm4::ResolveDispatch(packet, state)[3] == 9, "absolute indirect dispatch arguments changed");
    AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x2041}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0xa041}), 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x4041}), 0); }, "dispatch modifiers");
    AgcDriver::Pm4::Validate(makePacket(0x15, {0x280, 1, 1, 0x2045}, 2), 0);
    AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0x2045}, 2), 0);
    AgcDriver::Pm4::Validate(makePacket(0x15, {0xc0, 1, 1, 0x2047}, 2), 0);
    AgcDriver::Pm4::Validate(makePacket(0x15, {0xc0, 1, 1, 0x2007}, 2), 0);
    AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0x2005}, 2), 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x40}), 0); }, "dispatch modifiers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0x2047}, 2), 0); }, "indirect dispatch modifiers");
    using Threads = std::array<std::uint32_t, 3>;
    check(AgcDriver::Pm4::PartialGroupThreads({0xc0, 1, 1}, {0x00400040, 0x00010001, 0x00010001}) == Threads{}, "complete last groups reported partial threads");
    check(AgcDriver::Pm4::PartialGroupThreads({3, 2, 1}, {0x00100040, 0x00080008, 0x00010001}) == Threads{144, 16, 1}, "partial last group threads lost");
    check(AgcDriver::Pm4::PartialGroupThreads({0, 1, 1}, {0x00100040, 0x00010001, 0x00010001}) == Threads{}, "an empty dispatch reported partial threads");
    expectFailure([] { static_cast<void>(AgcDriver::Pm4::PartialGroupThreads({1, 1, 1}, {0x00000040, 0x00010001, 0x00010001})); }, "partial group size");
    expectFailure([] { static_cast<void>(AgcDriver::Pm4::PartialGroupThreads({1, 1, 1}, {0x00410040, 0x00010001, 0x00010001})); }, "partial group size");
    expectFailure([] { static_cast<void>(AgcDriver::Pm4::PartialGroupThreads({1, 0, 1}, {0x00100040, 0x00010001, 0x00000001})); }, "partial group size");
    expectFailure([] { static_cast<void>(AgcDriver::Pm4::PartialGroupThreads({0x10002, 1, 1}, {0x0001ffff, 0x00010001, 0x00010001})); }, "exceeds 32 bits");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x2063}, 2), 0); }, "dispatch modifiers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x41}, 4), 0); }, "header flags");
    AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x49}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0x49}), 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x15, {1, 1, 1, 0x51}), 0); }, "dispatch modifiers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x16, {0, 0x51}), 0); }, "indirect dispatch modifiers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x26, {0x1001, 1}), 0); }, "unsupported index base alignment or address bits");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x26, {0x1000, 0x10000}), 0); }, "unsupported index base alignment or address bits");
    execute(state, makePacket(0x13, {32}));
    execute(state, makePacket(0x26, {0x1000, 1}));
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x2a, {4}), 0); }, "unsupported index-type swap mode");
    execute(state, makePacket(0x2a, {1}));
    execute(state, makePacket(0x2f, {3}));
    check(state.indexBufferSize == 32 && state.indexBase == 0x100001000ull && state.indexType == 1 && state.instanceCount == 3, "draw setup state lost");
    execute(state, makePacket(0x2a, {0x400}));
    check(state.indexType == 0, "index type modifiers were not masked");
    execute(state, makePacket(0x10, {0x00636261}, 0x2c));
    check(state.markers.back() == "abc", "marker text lost");
    execute(state, makePacket(0x10, {0}, 0x30));
    execute(state, makePacket(0x10, {0}, 0x30));
    check(state.markers.empty(), "an unbalanced marker pop changed the marker stack");
    execute(state, makePacket(0x10, {0}, 0x24));
    check(state.shader.empty() && state.context == AgcDriver::InitialContextRegisters() && state.dispatchIndirectBase == 0 && state.indexBase == 0 && !state.savedContext, "dispatch reset retained state");
}

void testAutoDraw() {
    check(AgcDriver::Pm4::AccessesMemory(0xc0012d00u), "auto draw must synchronize guest memory");
    AgcDriver::QueueState state;
    state.instanceCount = 4;
    state.indexBase = 1;
    state.indexType = 0xffffffffu;
    state.userConfig[0x24a] = 7;
    for (const auto flags : {2u, 0x22u}) {
        const auto draw = AgcDriver::Pm4::ResolveDraw(makePacket(0x2d, {3, flags}), state);
        check(!draw.indexed && draw.indexAddress == 0 && draw.indexSize == 0, "auto draw used the index buffer");
        check(draw.indexCount == 3 && draw.instanceCount == 4 && draw.firstVertex == 7 && draw.firstInstance == 0 && draw.flags == (flags & 0x20u), "auto draw parameters mismatch");
    }
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2d, {3, 2}), 0x20); }, "compute queue");
    for (const auto flags : {0u, 1u, 3u, 0x20u, 0x42u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x2d, {3, flags}), 0); }, "auto draw flags");
    }
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2d, {3}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2d, {3, 2, 0}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2d, {3, 2}, 2), 0); }, "header flags");
    state.userConfig[0x24a] = std::numeric_limits<std::uint32_t>::max();
    check(AgcDriver::Pm4::ResolveDraw(makePacket(0x2d, {1, 2}), state).firstVertex == std::numeric_limits<std::uint32_t>::max(), "last vertex rejected");
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(makePacket(0x2d, {2, 2}), state); }, "vertex range overflow");
    check(AgcDriver::Pm4::ResolveDraw(makePacket(0x2d, {0, 2}), state).indexCount == 0, "empty auto draw rejected");
    state.userConfig.erase(0x24a);
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(makePacket(0x2d, {1, 2}), state); }, "GE_INDX_OFFSET");
}

void testGcnIndexOffset() {
    struct GcnGuest {
        GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(true); }
        ~GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(false); }
    };
    AgcDriver::QueueState state;
    alignas(4) std::array<std::uint32_t, 8> indices{};
    const auto address = reinterpret_cast<std::uintptr_t>(indices.data());
    state.indexBase = address;
    state.indexType = 0;
    state.userConfig[0x24a] = 9;
    const auto autoDraw = makePacket(0x2d, {3, 2});
    const auto offsetDraw = makePacket(0x35, {4, 2, 4, 0});
    const auto explicitDraw = makePacket(0x27, {4, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 4, 0});
    const auto firstVertices = [&](std::uint32_t expected) {
        return AgcDriver::Pm4::ResolveDraw(autoDraw, state).firstVertex == expected && AgcDriver::Pm4::ResolveDraw(offsetDraw, state).firstVertex == expected && AgcDriver::Pm4::ResolveDraw(explicitDraw, state).firstVertex == expected;
    };
    {
        const GcnGuest gcn;
        check(firstVertices(0), "a PS4 draw without VGT_INDX_OFFSET took a base vertex");
        state.context[0x102] = 80;
        check(firstVertices(80), "a PS4 draw ignored VGT_INDX_OFFSET");
        execute(state, makePacket(0x68, {0x8102, 640}));
        check(firstVertices(640), "a PS4 config packet did not write VGT_INDX_OFFSET");
        execute(state, makePacket(0x68, {0x83fe, 1, 2}));
        check(state.context.at(0x3fe) == 1 && state.context.at(0x3ff) == 2, "a PS4 config packet did not write sequential context registers");
        for (const auto& rejected : {makePacket(0x68, {0x102, 1}), makePacket(0x68, {0x7fff, 1, 2}), makePacket(0x68, {0x83ff, 1, 2}), makePacket(0x68, {0x8400, 1})}) {
            expectFailure([&] { execute(state, rejected); }, "SET_CONFIG_REG outside the PS4 context registers is not implemented");
        }
        execute(state, makePacket(0x2f, {0}));
        check(AgcDriver::Pm4::ResolveDraw(explicitDraw, state).instanceCount == 1, "a PS4 draw with zero instances was not drawn once");
    }
    check(firstVertices(9), "a PS5 draw read the PS4 VGT_INDX_OFFSET");
    expectFailure([&] { execute(state, makePacket(0x68, {0x8102, 7})); }, "SET_CONFIG_REG outside the PS4 context registers is not implemented");
    execute(state, makePacket(0x2f, {0}));
    check(state.instanceCount == 0, "a PS5 draw with zero instances was drawn");
}

void testIndexedDraw() {
    AgcDriver::QueueState state;
    alignas(4) std::array<std::uint32_t, 8> indices{};
    state.indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
    state.instanceCount = 3;
    const auto packet = makePacket(0x35, {4, 2, 4, 0x20});
    for (std::uint32_t type = 0; type < 3; ++type) {
        state.indexType = type;
        const auto draw = AgcDriver::Pm4::ResolveDraw(packet, state);
        const auto size = type == 0 ? 2u : type == 1 ? 4u : 1u;
        check(draw.indexAddress == state.indexBase + 2 * size && draw.indexSize == size && draw.indexCount == 4 && draw.instanceCount == 3 && draw.flags == 0x20, "indexed draw state mismatch");
    }
    state.indexType = 0;
    check(AgcDriver::Pm4::ResolveDraw(packet, state).firstVertex == 0, "indexed draw invented a base vertex");
    state.userConfig[0x24a] = 0xd4d4;
    const auto offsetDraw = AgcDriver::Pm4::ResolveDraw(packet, state);
    check(offsetDraw.indexed && offsetDraw.firstVertex == 0xd4d4, "DRAW_INDEX_OFFSET_2 ignored GE_INDX_OFFSET");
    const auto address = reinterpret_cast<std::uintptr_t>(indices.data());
    const auto explicitDraw = AgcDriver::Pm4::ResolveDraw(makePacket(0x27, {4, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 4, 0}), state);
    check(explicitDraw.indexed && explicitDraw.firstVertex == 0xd4d4 && explicitDraw.indexAddress == address, "DRAW_INDEX_2 ignored GE_INDX_OFFSET");
    const auto clippedOffsetDraw = AgcDriver::Pm4::ResolveDraw(makePacket(0x35, {3, 2, 6, 0}), state);
    check(clippedOffsetDraw.indexAddress == state.indexBase + 4 && clippedOffsetDraw.indexCount == 6 && clippedOffsetDraw.GuestIndexCount() == 3, "DRAW_INDEX_OFFSET_2 did not keep INDEX_COUNT with a MAX_SIZE read limit");
    const auto clippedExplicitDraw = AgcDriver::Pm4::ResolveDraw(makePacket(0x27, {2, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 5, 0}), state);
    check(clippedExplicitDraw.indexAddress == address && clippedExplicitDraw.indexCount == 5 && clippedExplicitDraw.GuestIndexCount() == 2, "DRAW_INDEX_2 did not keep INDEX_COUNT with a MAX_SIZE read limit");
    check(clippedExplicitDraw.PatchIndexCount(5) == 5 && clippedExplicitDraw.PatchIndexCount(2) == 2 && clippedExplicitDraw.PatchIndexCount(3) == 2, "a patch draw past MAX_SIZE with a partial patch in INDEX_COUNT did not keep only the indices inside MAX_SIZE");
    const auto emptyLimitDraw = AgcDriver::Pm4::ResolveDraw(makePacket(0x35, {0, 0, 4, 0}), state);
    check(emptyLimitDraw.indexCount == 4 && emptyLimitDraw.GuestIndexCount() == 0, "DRAW_INDEX_OFFSET_2 with MAX_SIZE 0 read indices");
    state.userConfig.erase(0x24a);
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "GE_INDX_OFFSET");
    state.userConfig[0x24a] = 0;
    expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0x20); }, "compute queue");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x35, {4, 0, 4, 1}), 0); }, "draw flags");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x35, {4, 0, 4}), 0); }, "packet size");
    state.indexType = 3;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "index type");
    state.indexType = 1;
    state.indexBase += 1;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "misaligned index base");
    state.indexBase = std::numeric_limits<std::uint64_t>::max() - 3;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "index address overflow");
    state.indexType = 2;
    state.indexBase = std::numeric_limits<std::uint64_t>::max() - 4;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "address range overflow");
    state.indexBase = 0x1000;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "guest");
}

void testIndirectDrawRange() {
    AgcDriver::QueueState state;
    alignas(4) std::array<std::uint32_t, 1> indices{};
    state.indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
    state.indexBufferSize = 1;
    state.indexType = 1;
    state.userConfig[0x24a] = 0;
    for (const auto opcode : {0x24u, 0x25u, 0x2cu, 0x38u}) {
        const bool indexed = opcode == 0x25 || opcode == 0x38;
        const bool multi = opcode == 0x2c || opcode == 0x38;
        const std::uint32_t recordBytes = indexed ? 20u : 16u;
        const std::uint32_t initiator = indexed ? 0u : 2u;
        state.drawIndirectBase = std::numeric_limits<std::uint64_t>::max() - 3;
        const auto wrapping = multi ? makePacket(opcode, {0, 0x280, 0x280, 0x280, 1, 0, 0, recordBytes, initiator})
                                    : makePacket(opcode, {0, 0x280, 0x280, initiator});
        expectFailure([&] { AgcDriver::Pm4::ResolveDraw(wrapping, state); }, "record range overflow");
        for (const auto count : {1u, 3u, std::numeric_limits<std::uint32_t>::max()}) {
            if (!multi && count != 1) continue;
            for (const auto stride : {recordBytes, 64u, 0xfffffffcu}) {
                if (!multi && stride != recordBytes) continue;
                const auto packet = multi ? makePacket(opcode, {0, 0x280, 0x280, 0x280, count, 0, 0, stride, initiator})
                                          : makePacket(opcode, {0, 0x280, 0x280, initiator});
                const auto bytes = static_cast<std::uint64_t>(count - 1) * stride + recordBytes;
                state.drawIndirectBase = (std::numeric_limits<std::uint64_t>::max() - bytes) & ~std::uint64_t{3};
                const auto draw = AgcDriver::Pm4::ResolveDraw(packet, state);
                check(draw.indirect.has_value() && draw.indirect->RangeBytes() == bytes, "indirect draw rejected or changed a fitting record range");
                state.drawIndirectBase += 4;
                expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "record range overflow");
            }
        }
        state.drawIndirectBase = std::numeric_limits<std::uint64_t>::max() - 3;
        if (multi) {
            const auto empty = makePacket(opcode, {0, 0x280, 0x280, 0x280, 0, 0, 0, recordBytes, initiator});
            const auto draw = AgcDriver::Pm4::ResolveDraw(empty, state);
            check(draw.indirect.has_value() && draw.indirect->RangeBytes() == 0, "empty indirect draw consumed a record");
        }
    }
}

void testIndirectDraw() {
    check(AgcDriver::Pm4::AccessesMemory(0xc0032400u) && AgcDriver::Pm4::AccessesMemory(0xc0083800u), "indirect draws must synchronize guest memory");
    check(AgcDriver::Pm4::UnsupportedReason(0xc0032400u).empty() && AgcDriver::Pm4::UnsupportedReason(0xc0082c00u).empty(), "indirect draws are rejected");
    AgcDriver::QueueState state;
    state.userConfig[0x24a] = 5;
    const auto packet = makePacket(0x24, {0, 0x280, 0x8e, 2});
    AgcDriver::Pm4::Validate(packet, 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0x20); }, "compute queue");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {2, 0x280, 0x8e, 2}), 0); }, "misaligned indirect draw offset");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x10280, 0x8e, 2}), 0); }, "start-index location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x200, 0x8e, 2}), 0); }, "register location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x280, 0x8e, 0}), 0); }, "initiator");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x25, {0, 0x280, 0x8e, 2}), 0); }, "initiator");
    AgcDriver::Pm4::Validate(makePacket(0x25, {0, 0x00940280u, 0x10000280u, 0}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x25, {0, 0x00210280u, 0x10000280u, 0}), 0); }, "invalid indirect draw register location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x25, {0, 0x00940280u, 0x20000280u, 0}), 0); }, "unsupported start-index control bits");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x25, {0, 0x00940280u, 0x10000280u, 2}), 0); }, "unsupported indirect draw initiator");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x280, 0x8e}), 0); }, "packet size");
    AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x8c, 0x280, 0x8d | (1u << 31u), 3, 0, 0, 16, 2}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x280, 0x8e, 0x280 | (1u << 27u), 3, 0, 0, 16, 2}), 0); }, "control bits");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x280, 0x8e, 0x280, 3, 0, 0, 12, 2}), 0); }, "stride");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x280, 0x8e, 0x280, 3, 0, 0, 16, 0}), 0); }, "stride");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x280, 0x8e, 0x280 | (1u << 30u), 3, 0, 0, 16, 2}), 0); }, "count address");
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(packet, state); }, "base has not been set");
    execute(state, makePacket(0x11, {1, 0x5d87fc40, 0x10}));
    auto draw = AgcDriver::Pm4::ResolveDraw(packet, state);
    check(draw.indirect.has_value() && draw.indirect->arguments == 0x105d87fc40ull && draw.indirect->opcode == 0x24 && draw.indirect->recordBytes == 16 && draw.indirect->stride == 16 && draw.indirect->count == 1 && !draw.indirect->countIndirect, "indirect draw arguments mismatch");
    check(draw.indirect->baseVertexLocation == 0x280 && draw.indirect->startInstanceLocation == 0x8e && draw.indirect->drawIndexLocation == 0x280 && !draw.indirect->drawIndexEnabled && draw.indirect->indxOffset == 5 && draw.firstVertex == 5 && !draw.indexed && draw.indexCount == 0 && draw.instanceCount == 0, "indirect draw locations mismatch");
    check(draw.indirect->RangeBytes() == 16 && draw.indirect->VertexDwordOffset() == 8 && draw.indirect->InstanceDwordOffset() == 12, "indirect draw record geometry mismatch");
    check(AgcDriver::Pm4::ResolveDraw(makePacket(0x24, {0x60, 0x280, 0x8e, 2}), state).indirect->arguments == 0x105d87fca0ull, "indirect draw offset not applied");
    AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x8d, 0, 2}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x11, {1, 0x10400014, 0x40}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x11, {1, 0x10400012, 0x40}), 0); }, "alignment");
    const auto unused = AgcDriver::Pm4::ResolveDraw(makePacket(0x24, {0, 0x8d, 0, 2}), state);
    check(unused.indirect->baseVertexLocation == 0x8d && unused.indirect->startInstanceLocation == 0x280, "an indirect draw location 0 did not mean no register");
    const auto unusedMulti = AgcDriver::Pm4::ResolveDraw(makePacket(0x2c, {0x20, 0x8c, 0, 0, 3, 0, 0, 32, 0x22}), state);
    check(unusedMulti.indirect->startInstanceLocation == 0x280 && unusedMulti.indirect->drawIndexLocation == 0x280, "a multi indirect draw location 0 did not mean no register");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x8d, 0x200, 2}), 0); }, "invalid indirect draw register location");
    const auto multi = AgcDriver::Pm4::ResolveDraw(makePacket(0x2c, {0x20, 0x8c, 0x280, 0x8d | (1u << 31u), 3, 0, 0, 32, 0x22}), state);
    check(multi.indirect->count == 3 && multi.indirect->stride == 32 && multi.indirect->drawIndexEnabled && multi.indirect->drawIndexLocation == 0x8d && !multi.indirect->countIndirect && multi.flags == 0x20 && multi.indirect->RangeBytes() == 80, "indirect multi-draw mismatch");
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state); }, "index base");
    alignas(4) std::array<std::uint16_t, 8> indices{};
    state.indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
    state.indexType = 0;
    state.indexBufferSize.reset();
    const auto unlimited = AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state);
    check(unlimited.indexed && unlimited.indirect && !unlimited.indirect->indexLimitKnown && unlimited.indexCount == 0 && unlimited.indexAddress == state.indexBase && unlimited.indexSize == 2 && unlimited.indirect->recordBytes == 20, "an indexed indirect draw without INDEX_BUFFER_SIZE did not resolve with an unknown limit");
    const auto unlimitedMulti = AgcDriver::Pm4::ResolveDraw(makePacket(0x38, {0, 0x8c, 0x280, 0x280, 3, 0, 0, 20, 0}), state);
    check(unlimitedMulti.indirect && !unlimitedMulti.indirect->indexLimitKnown && unlimitedMulti.indirect->count == 3 && unlimitedMulti.indirect->stride == 20, "a multi indexed indirect draw without INDEX_BUFFER_SIZE did not resolve with an unknown limit");
    execute(state, makePacket(0x13, {0}));
    check(state.indexBufferSize.has_value() && *state.indexBufferSize == 0, "INDEX_BUFFER_SIZE of zero was not recorded as written");
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state); }, "INDEX_BUFFER_SIZE");
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(makePacket(0x38, {0, 0x8c, 0x280, 0x280, 3, 0, 0, 20, 0}), state); }, "INDEX_BUFFER_SIZE");
    state.indexBufferSize = 8;
    check(AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state).indirect->indexLimitKnown, "a written INDEX_BUFFER_SIZE resolved with an unknown limit");
    const auto indexed = AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state);
    check(indexed.indexed && indexed.indexAddress == state.indexBase && indexed.indexCount == 8 && indexed.indexSize == 2 && indexed.indirect->recordBytes == 20 && indexed.indirect->stride == 20 && indexed.firstVertex == 0 && indexed.indirect->indxOffset == 0, "indexed indirect draw mismatch");
    check(indexed.indirect->VertexDwordOffset() == 12 && indexed.indirect->InstanceDwordOffset() == 16, "indexed record geometry mismatch");
    const auto startIndexed = AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x00940280u, 0x10000280u, 0}), state);
    check(startIndexed.indirect->startIndexLocation == 0x94u && startIndexed.indirect->startIndexEnabled, "the indexed draw's start-index register and enable did not decode");
    check(indexed.indirect->startIndexLocation == 0x280u && !indexed.indirect->startIndexEnabled, "an indexed indirect draw without the start-index enable decoded a start-index write");
    alignas(16) std::array<std::uint32_t, 10> records{3, 2, 7, 9, 4, 1, 5, 6, 0, 0};
    state.drawIndirectBase = reinterpret_cast<std::uintptr_t>(records.data());
    const auto local = AgcDriver::Pm4::ResolveDraw(makePacket(0x2c, {0, 0x280, 0x280, 0x280, 2, 0, 0, 16, 2}), state);
    const auto first = AgcDriver::Pm4::ReadDrawArguments(*local.indirect, 0);
    const auto second = AgcDriver::Pm4::ReadDrawArguments(*local.indirect, 1);
    check(first.count == 3 && first.instances == 2 && first.firstVertexOrIndex == 7 && first.vertexOffset == 0 && first.firstInstance == 9, "non-indexed record layout mismatch");
    check(second.count == 4 && second.instances == 1 && second.firstVertexOrIndex == 5 && second.firstInstance == 6, "second record mismatch");
    expectFailure([&] { AgcDriver::Pm4::ReadDrawArguments(*local.indirect, 2); }, "record index");
    records = {3, 2, 7, 9, 11, 0, 0, 0, 0, 0};
    const auto indexedRecord = AgcDriver::Pm4::ReadDrawArguments(*AgcDriver::Pm4::ResolveDraw(makePacket(0x25, {0, 0x8c, 0x280, 0}), state).indirect, 0);
    check(indexedRecord.count == 3 && indexedRecord.instances == 2 && indexedRecord.firstVertexOrIndex == 7 && indexedRecord.vertexOffset == 9 && indexedRecord.firstInstance == 11, "indexed record layout mismatch");
    alignas(4) std::uint32_t countValue = 2;
    const auto counted = AgcDriver::Pm4::ResolveDraw(makePacket(0x2c, {0, 0x280, 0x280, 0x280 | (1u << 30u), 5, low(&countValue), high(&countValue), 16, 2}), state);
    check(counted.indirect->countIndirect && counted.indirect->count == 5 && counted.indirect->countAddress == reinterpret_cast<std::uintptr_t>(&countValue) && AgcDriver::Pm4::ReadDrawCount(*counted.indirect) == 2, "indirect draw count mismatch");
    expectFailure([&] { AgcDriver::Pm4::ReadDrawCount(*local.indirect); }, "count address");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x280, 0x280, 0x280 | (1u << 30u), 5, low(&countValue), 0x10000, 16, 2}), 0); }, "invalid indirect draw count address");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x280, 0x280, 0x280 | (1u << 30u), 5, low(&countValue), 0x10000, 20, 0}), 0); }, "invalid indirect draw count address");
}

void testMultiDrawStartIndex() {
    alignas(4) std::array<std::uint16_t, 8> indices{};
    alignas(16) std::array<std::uint32_t, 15> records{3, 1, 4, 11, 12, 3, 1, 1, 13, 14, 3, 1, 5, 15, 16};
    AgcDriver::QueueState state;
    state.indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
    state.indexBufferSize = static_cast<std::uint32_t>(indices.size());
    state.indexType = 0;
    state.drawIndirectBase = reinterpret_cast<std::uintptr_t>(records.data());
    const auto build = [&](std::uint64_t modifier) {
        std::array<std::uint32_t, 16> words{};
        CommandBuffer buffer{};
        buffer.bottom = buffer.cursor_up = words.data();
        buffer.top = buffer.cursor_down = words.data() + words.size();
        sceAgcDcbDrawIndexIndirectMulti(&buffer, 0, 0, 3, nullptr, 20, modifier);
        return std::vector<std::uint32_t>(words.begin() + 3, words.begin() + 13);
    };
    const auto packet = build(2);
    const auto message = validationMessage(packet, 0);
    if (!message.empty()) throw std::runtime_error("a built indexed multi draw that names a start-index register was refused: " + message);
    const auto draw = AgcDriver::Pm4::ResolveDraw(packet, state);
    check(draw.indirect->startIndexEnabled && draw.indirect->startIndexLocation == 0x8cu, "an indexed multi draw did not decode its start-index register");
    check(draw.indirect->baseVertexLocation == 0x280u && draw.indirect->startInstanceLocation == 0x280u && draw.indirect->drawIndexLocation == 0x280u && !draw.indirect->drawIndexEnabled && !draw.indirect->countIndirect && draw.indirect->count == 3, "a start-index register changed the other fields of an indexed multi draw");
    for (std::uint32_t record = 0; record < 3; ++record) check(AgcDriver::Pm4::ReadDrawArguments(*draw.indirect, record).firstVertexOrIndex == records[record * 5 + 2], "an indexed multi draw read the wrong start index");
    const auto plain = AgcDriver::Pm4::ResolveDraw(build(0), state);
    check(!plain.indirect->startIndexEnabled && plain.indirect->startIndexLocation == 0x280u, "an indexed multi draw without modifier bit 1 decoded a start-index write");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x00210280u, 0x280, 0x10000280u, 3, 0, 0, 20, 0}), 0); }, "register location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x008c0280u, 0x10000280u, 0x280, 3, 0, 0, 20, 0}), 0); }, "start-index location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x008c0280u, 0x280, 0x20000280u, 3, 0, 0, 20, 0}), 0); }, "control bits");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x008c0280u, 0x280, 0x280, 3, 0, 0, 16, 2}), 0); }, "start-index location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x2c, {0, 0x280, 0x280, 0x10000280u, 3, 0, 0, 16, 2}), 0); }, "control bits");
    ShaderRecompiler::SetGcnGuestShaders(true);
    struct Restore {
        ~Restore() { ShaderRecompiler::SetGcnGuestShaders(false); }
    } restore;
    AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x4c, 0x280, 0x280, 3, 0, 0, 20, 0}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x008c0280u, 0x280, 0x280, 3, 0, 0, 20, 0}), 0); }, "start-index location");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x38, {0, 0x280, 0x280, 0x10000280u, 3, 0, 0, 20, 0}), 0); }, "control bits");
}

void testMultiDrawUnusedFields() {
    alignas(4) std::array<std::uint32_t, 1> indices{};
    AgcDriver::QueueState state;
    state.userConfig[0x24a] = 0;
    state.indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
    state.indexBufferSize = 1;
    state.indexType = 1;
    state.drawIndirectBase = 0x10000;
    alignas(4) const std::uint32_t recordCount = 1;
    for (const bool indexed : {false, true}) {
        const std::uint32_t recordBytes = indexed ? 20u : 16u;
        const auto resolve = [&](std::uint32_t countIndirect, std::uint32_t count, const void* countAddress, std::uint32_t stride) {
            std::array<std::uint32_t, 16> words{};
            CommandBuffer buffer{};
            buffer.bottom = buffer.cursor_up = words.data();
            buffer.top = buffer.cursor_down = words.data() + words.size();
            const auto* built = indexed ? sceAgcDcbDrawIndexIndirectMulti(&buffer, 0x20, countIndirect, count, countAddress, stride, 0)
                                        : sceAgcDcbDrawIndirectMulti(&buffer, 0x20, countIndirect, count, countAddress, stride, 0);
            const auto draw = std::span<const std::uint32_t>(built, words.size()).subspan(3, 10);
            try {
                return AgcDriver::Pm4::ResolveDraw(draw, state).indirect;
            } catch (const std::exception& error) {
                throw std::runtime_error(std::string("a built multi draw was refused for a field it does not use: ") + error.what());
            }
        };
        const auto direct = resolve(0, 3, &recordCount, 32);
        check(!direct->countIndirect && direct->countAddress == 0 && direct->count == 3 && direct->stride == 32 && direct->RangeBytes() == 64 + recordBytes, "a multi draw with a direct count used its count address");
        for (const auto stride : {0u, 2u, 12u}) {
            const auto single = resolve(0, 1, nullptr, stride);
            check(single->count == 1 && single->stride == recordBytes && single->RangeBytes() == recordBytes, "a multi draw of one record used its stride");
            check(resolve(0, 0, nullptr, stride)->RangeBytes() == 0, "a multi draw of no record used its stride");
            const auto counted = resolve(1, 1, &recordCount, stride);
            check(counted->countIndirect && counted->countAddress == reinterpret_cast<std::uintptr_t>(&recordCount) && counted->stride == recordBytes, "a counted multi draw of at most one record used its stride");
        }
    }
    for (const auto opcode : {0x2cu, 0x38u}) {
        const std::uint32_t initiator = opcode == 0x2c ? 2u : 0u;
        for (const auto stride : {0u, 12u, 34u}) expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(opcode, {0, 0x280, 0x280, 0x280, 2, 0, 0, stride, initiator}), 0); }, "stride");
    }
}

void testEmptyRegisterRange() {
    AgcDriver::QueueState state;
    execute(state, makePacket(0x76, {0x8c, 5}));
    execute(state, makePacket(0x79, {0x24f, 7}));
    const auto shader = state.shader;
    const auto userConfig = state.userConfig;
    for (const auto build : {sceAgcCbSetShRegisterRangeDirect, sceAgcCbSetUcRegisterRangeDirect}) {
        const bool isShader = build == sceAgcCbSetShRegisterRangeDirect;
        std::array<std::uint32_t, 4> words{};
        CommandBuffer buffer{};
        buffer.bottom = buffer.cursor_up = words.data();
        buffer.top = buffer.cursor_down = words.data() + words.size();
        build(&buffer, isShader ? 0x8c : 0x24f, nullptr, 0);
        const std::vector<std::uint32_t> packet(words.data(), buffer.cursor_up);
        check(packet.size() == 2, "an empty register range is not two dwords");
        const auto message = validationMessage(packet, 0);
        if (!message.empty()) throw std::runtime_error("a built register range without values was refused: " + message);
        execute(state, packet);
    }
    check(state.shader == shader && state.userConfig == userConfig, "an empty register range changed a register");
}

bool sameDraw(const AgcDriver::Pm4::DrawParameters& left, const AgcDriver::Pm4::DrawParameters& right) {
    return left.indexAddress == right.indexAddress && left.indexCount == right.indexCount && left.indexSize == right.indexSize && left.instanceCount == right.instanceCount &&
        left.flags == right.flags && left.indexed == right.indexed && left.firstVertex == right.firstVertex && left.indirect.has_value() == right.indirect.has_value();
}

void testIndexAttributesIndirect() {
    check(AgcDriver::Pm4::Name(0xc0029100u) == "INDEX_ATTRIBUTES_INDIRECT" && AgcDriver::Pm4::UnsupportedReason(0xc0029100u).empty(), "INDEX_ATTRIBUTES_INDIRECT is not executed");
    check(AgcDriver::Pm4::AccessesMemory(0xc0029100u), "INDEX_ATTRIBUTES_INDIRECT must synchronize guest memory");
    alignas(4) static std::array<std::uint16_t, 32> indices{};
    const auto indexAddress = reinterpret_cast<std::uintptr_t>(indices.data()) + 4;
    alignas(16) static std::array<std::uint32_t, 12> records{};
    records.fill(0xdeadbeefu);
    records[4] = static_cast<std::uint32_t>(indexAddress);
    records[5] = static_cast<std::uint32_t>(indexAddress >> 32u);
    records[6] = 12;
    records[7] = 1;
    const auto packetFor = [](const void* base, std::uint32_t index) { return makePacket(0x91, {low(base), high(base), index}); };
    const auto packet = packetFor(records.data(), 1);
    AgcDriver::QueueState loaded;
    loaded.indexBase = 0x1234;
    loaded.indexBufferSize = 77;
    loaded.indexType = 2;
    execute(loaded, packet);
    check(loaded.indexBase == indexAddress && loaded.indexBufferSize == 12 && loaded.indexType == 1, "INDEX_ATTRIBUTES_INDIRECT did not load INDEX_BASE, INDEX_BUFFER_SIZE and INDEX_TYPE from its record");
    AgcDriver::QueueState direct;
    execute(direct, makePacket(0x26, {static_cast<std::uint32_t>(indexAddress), static_cast<std::uint32_t>(indexAddress >> 32u)}));
    execute(direct, makePacket(0x13, {12}));
    execute(direct, makePacket(0x2a, {1}));
    const auto offsetDraw = makePacket(0x35, {12, 1, 5, 0});
    const auto fromRecord = AgcDriver::Pm4::ResolveDraw(offsetDraw, loaded);
    check(sameDraw(fromRecord, AgcDriver::Pm4::ResolveDraw(offsetDraw, direct)) && fromRecord.indexAddress == indexAddress + 4 && fromRecord.indexSize == 4 && fromRecord.indexCount == 5, "an indexed draw after INDEX_ATTRIBUTES_INDIRECT differs from the same draw after the direct packets");
    execute(loaded, makePacket(0x11, {1, low(records.data()), high(records.data())}));
    execute(direct, makePacket(0x11, {1, low(records.data()), high(records.data())}));
    const auto indirectDraw = makePacket(0x25, {0, 0x8c, 0x280, 0});
    const auto indirectFromRecord = AgcDriver::Pm4::ResolveDraw(indirectDraw, loaded);
    check(sameDraw(indirectFromRecord, AgcDriver::Pm4::ResolveDraw(indirectDraw, direct)) && indirectFromRecord.indexAddress == indexAddress && indirectFromRecord.indexCount == 12 && indirectFromRecord.indexSize == 4, "an indexed indirect draw after INDEX_ATTRIBUTES_INDIRECT differs from the same draw after the direct packets");
    records[6] = 0x7fffffffu;
    execute(loaded, packet);
    const auto largeIndirect = AgcDriver::Pm4::ResolveDraw(indirectDraw, loaded);
    check(largeIndirect.indexAddress == indexAddress && largeIndirect.indexCount == records[6] && largeIndirect.indexSize == 4, "an indirect draw did not preserve its declared index limit for record resolution");
    loaded.indexBase = std::numeric_limits<std::uint64_t>::max() - 3u;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(indirectDraw, loaded); }, "index range size overflow");
    loaded.indexBase = indexAddress + 1u;
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(indirectDraw, loaded); }, "misaligned index base");
    loaded.indexBase = indexAddress;
    records[6] = 12;

    static std::size_t flushed = 0;
    flushed = 0;
    struct FlushHookReset {
        ~FlushHookReset() { AgcDriver::GuestMemory::SetFlushHook(nullptr); }
    } reset;
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t address, std::size_t bytes) {
        check(address == reinterpret_cast<std::uintptr_t>(records.data() + 4) && bytes == 16, "INDEX_ATTRIBUTES_INDIRECT synchronized an unrelated range");
        records[6] = 9;
        ++flushed;
    });
    execute(loaded, packet);
    check(flushed == 1 && loaded.indexBufferSize == 9, "INDEX_ATTRIBUTES_INDIRECT read its record before the GPU work that writes it");
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    records[6] = 12;

    const auto unchanged = [&](const std::vector<std::uint32_t>& rejected, const char* text) {
        AgcDriver::QueueState state;
        state.indexBase = 0x40;
        state.indexBufferSize = 3;
        state.indexType = 2;
        expectFailure([&] { execute(state, rejected); }, text);
        check(state.indexBase == 0x40 && state.indexBufferSize == 3 && state.indexType == 2, "a rejected INDEX_ATTRIBUTES_INDIRECT changed the index state");
    };
    unchanged(makePacket(0x91, {low(records.data()) | 1u, high(records.data()), 1}), "indirect mode");
    unchanged(makePacket(0x91, {low(records.data()) | 4u, high(records.data()), 1}), "16-byte aligned");
    unchanged(makePacket(0x91, {low(records.data()), high(records.data()), 0x10001u}), "reserved attribute index bits");
    unchanged(makePacket(0x91, {low(records.data()), high(records.data())}), "packet size");
    unchanged(packetFor(nullptr, 0), "null or misaligned");
    unchanged(packetFor(reinterpret_cast<const void*>(0x1000), 0), "guest");
    unchanged(makePacket(0x91, {0xfffffff0u, 0xffffffffu, 1}), "record address overflow");
    expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0x20); }, "compute queue");
    records[7] = 4;
    unchanged(packet, "has index type 0x4");
    char named[64];
    std::snprintf(named, sizeof(named), "record at 0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(records.data() + 4)));
    unchanged(packet, named);
    records[7] = 3;
    execute(loaded, packet);
    expectFailure([&] { AgcDriver::Pm4::ResolveDraw(offsetDraw, loaded); }, "unsupported index type");
    records[7] = 1;
}

void testMemory() {
    AgcDriver::QueueState state;
    std::array<std::uint32_t, 4> data{0, 0, 0, 0};
    execute(state, makePacket(0x37, {0x100, low(data.data()), high(data.data()), 11, 12}));
    check(data[0] == 11 && data[1] == 12, "WRITE_DATA increment failed");
    execute(state, makePacket(0x37, {0x10100, low(data.data()), high(data.data()), 21, 22}));
    check(data[0] == 22 && data[1] == 12, "WRITE_DATA fixed destination failed");
    execute(state, makePacket(0x37, {0x40000100, low(data.data()), high(data.data()), 41, 42}));
    check(data[0] == 41 && data[1] == 42, "WRITE_DATA from the PFP failed");
    execute(state, makePacket(0x37, {0x04100200, low(data.data()), high(data.data()), 61, 62}));
    check(data[0] == 61 && data[1] == 62, "WRITE_DATA with a cache policy failed");
    execute(state, makePacket(0x37, {0x40100500, low(data.data()), high(data.data()), 81, 82}));
    check(data[0] == 81 && data[1] == 82, "WRITE_DATA to memory from the graphics queue failed");
    execute(state, makePacket(0x37, {0x06100300, low(data.data()), high(data.data()), 91, 92}));
    check(data[0] == 91 && data[1] == 92, "WRITE_DATA with destination 3 did not write memory");
    const auto fence = makePacket(0x37, {0x06100300, low(data.data()), high(data.data()), 0});
    const auto fenceLabel = AgcDriver::Pm4::DecodeLabelWrite(fence);
    check(fenceLabel.has_value() && fenceLabel->address == reinterpret_cast<std::uint64_t>(data.data()), "WRITE_DATA with destination 3 did not resolve as a label");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x100000, low(data.data()), high(data.data()), 1}), 0); }, "register destination");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x400, low(data.data()), high(data.data()), 1}), 0); }, "reserved WRITE_DATA destination");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x600, low(data.data()), high(data.data()), 1}), 0); }, "invalid WRITE_DATA destination");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0xf00, low(data.data()), high(data.data()), 1}), 0); }, "invalid WRITE_DATA destination");
    check(!AgcDriver::Pm4::DecodeLabelWrite(makePacket(0x37, {0x400, low(data.data()), high(data.data()), 1})).has_value(), "reserved WRITE_DATA destination decoded as label");
    check(!AgcDriver::Pm4::DecodeLabelWrite(makePacket(0x37, {0x600, low(data.data()), high(data.data()), 1})).has_value(), "invalid WRITE_DATA destination decoded as label");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x08000100, low(data.data()), high(data.data()), 71}), 0); }, "reserved");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x80000100, low(data.data()), high(data.data()), 51}), 0); }, "engine");
    execute(state, makePacket(0x83, {0xbff8, 2, low(data.data()), high(data.data())}));
    check(data[0] == 0 && data[1] == 0, "unwritten constant RAM is not zero");
    execute(state, makePacket(0x81, {4, 31, 32}));
    execute(state, makePacket(0x83, {4, 2, low(data.data()), high(data.data())}));
    check(data[0] == 31 && data[1] == 32, "constant RAM round trip failed");
    auto copied = state;
    execute(copied, makePacket(0x83, {0, 3, low(data.data()), high(data.data())}));
    check(data[0] == 0 && data[1] == 31 && data[2] == 32, "a copied queue state lost its constant RAM");
    expectFailure([&] { execute(state, makePacket(0x81, {0xbffc, 1, 2})); }, "overflow");
}

void testImmediateHighDword() {
    AgcDriver::QueueState state;
    constexpr std::uint64_t immediate = 0x89abcdef01234567ull;
    alignas(8) std::array<std::uint32_t, 4> data{};
    const auto run = [&](const auto& build) {
        std::array<std::uint32_t, 8> words{};
        CommandBuffer buffer{};
        buffer.bottom = buffer.cursor_up = words.data();
        buffer.top = buffer.cursor_down = words.data() + words.size();
        data = {1, 2, 3, 4};
        build(&buffer);
        const std::vector<std::uint32_t> packet(words.data(), buffer.cursor_up);
        const auto message = validationMessage(packet, 0);
        if (!message.empty()) throw std::runtime_error("a built packet with an immediate above 32 bits was refused: " + message);
        const auto resolved = AgcDriver::Pm4::ResolveStore(packet, state, 64);
        check(resolved.has_value() && data == std::array<std::uint32_t, 4>{1, 2, 3, 4}, "an immediate store did not resolve before it ran");
        execute(state, packet);
        check(std::memcmp(resolved->Bytes().data(), data.data(), resolved->Bytes().size()) == 0, "an immediate store resolved to other bytes than it writes");
        return AgcDriver::Pm4::DecodeStores(packet);
    };
    for (const bool compute : {false, true}) {
        for (const std::uint8_t twoDwords : {0, 1}) {
            const auto stores = run([&](CommandBuffer* buffer) {
                const auto target = reinterpret_cast<std::uint64_t>(data.data());
                if (compute) sceAgcAcbCopyData(buffer, 2, 0, target, 5, 0, immediate, twoDwords, 1);
                else sceAgcDcbCopyData(buffer, 4, 0, target, 10, 0, immediate, twoDwords, 1);
            });
            const std::uint32_t second = twoDwords != 0 ? 0x89abcdefu : 2u;
            check(data == std::array<std::uint32_t, 4>{0x01234567u, second, 3, 4}, "COPY_DATA wrote other bytes than its immediate");
            check(stores.size() == 1 && stores[0].bytes == (twoDwords != 0 ? 8u : 4u) && stores[0].data.size() == stores[0].bytes && std::memcmp(stores[0].data.data(), data.data(), stores[0].data.size()) == 0, "COPY_DATA decoded other bytes than its immediate");
        }
        run([&](CommandBuffer* buffer) {
            const auto target = reinterpret_cast<std::uint64_t>(data.data());
            if (compute) sceAgcAcbDmaData(buffer, 0, 0, target, 2, 0, immediate, 12, 0, 1);
            else sceAgcDcbDmaData(buffer, 0, 0, 0, target, 2, 0, immediate, 12, 0, 1, 1);
        });
        check(data == std::array<std::uint32_t, 4>{0x01234567u, 0x01234567u, 0x01234567u, 4}, "DMA_DATA did not repeat the low dword of its immediate");
    }
}

void testDmaGdsAddressControls() {
    using namespace AgcDriver::Pm4;
    AgcDriver::QueueState state;
    alignas(8) std::array<std::uint32_t, 4> source{0x12345678, 0xabcdef01, 0x87654321, 0x10203040};
    alignas(8) std::array<std::uint32_t, 4> destination{};
    const auto packet = [](std::uint32_t selectors, std::uint64_t sourceAddress, std::uint64_t destinationAddress, std::uint32_t controls) {
        return makePacket(0x50, {selectors, static_cast<std::uint32_t>(sourceAddress), static_cast<std::uint32_t>(sourceAddress >> 32u), static_cast<std::uint32_t>(destinationAddress), static_cast<std::uint32_t>(destinationAddress >> 32u), controls | 16u});
    };
    const auto sourceAddress = reinterpret_cast<std::uintptr_t>(source.data());
    const auto destinationAddress = reinterpret_cast<std::uintptr_t>(destination.data());
    const auto compareStores = [&](const auto& encoded, const auto& plain) {
        Validate(encoded, 0);
        const auto resolved = ResolveStore(encoded, state, 64);
        const auto baseline = ResolveStore(plain, state, 64);
        check(resolved.has_value() && baseline.has_value() && resolved->address == baseline->address && resolved->Bytes().size() == 16 && baseline->Bytes().size() == 16 && std::memcmp(resolved->Bytes().data(), baseline->Bytes().data(), 16) == 0, "GDS address controls changed ResolveStore");
        const auto decoded = DecodeStores(encoded);
        const auto expected = DecodeStores(plain);
        check(decoded.size() == expected.size(), "GDS address controls changed DecodeStores count");
        if (!decoded.empty()) check(decoded[0].address == expected[0].address && decoded[0].bytes == expected[0].bytes && decoded[0].value == expected[0].value, "GDS address controls changed DecodeStores");
    };
    const auto toGds = packet(0x60100000, sourceAddress, 0x300, 0x28000000);
    compareStores(toGds, packet(0x60100000, sourceAddress, 0x300, 0));
    check(DecodeStores(toGds).empty(), "GDS destination decoded as a guest memory store");
    execute(state, toGds);
    const auto fromGds = packet(0x20000000, 0x300, destinationAddress, 0x14000000);
    compareStores(fromGds, packet(0x20000000, 0x300, destinationAddress, 0));
    execute(state, fromGds);
    check(destination == source, "DMA_DATA controlled GDS round trip did not advance every word");
    const auto betweenGds = packet(0x20100000, 0x300, 0xfff0, 0x3c000000);
    compareStores(betweenGds, packet(0x20100000, 0x300, 0xfff0, 0));
    execute(state, betweenGds);
    destination = {};
    execute(state, packet(0x20000000, 0xfff0, destinationAddress, 0x14000000));
    check(destination == source, "DMA_DATA controlled GDS copy did not advance every word");
    const auto fill = packet(0x40100000, 0x5eed1234, 0x400, 0x28000000);
    compareStores(fill, packet(0x40100000, 0x5eed1234, 0x400, 0));
    execute(state, fill);
    execute(state, packet(0x20000000, 0x400, destinationAddress, 0x14000000));
    check(std::all_of(destination.begin(), destination.end(), [](auto word) { return word == 0x5eed1234; }), "DMA_DATA controlled GDS immediate fill failed");
    for (const auto offset : {0xfff4ull, 0x10001ull, 0x100000300ull}) {
        expectFailure([&] { Validate(packet(0x60100000, sourceAddress, offset, 0x28000000), 0); }, "DMA_DATA GDS destination range exceeds the GDS");
        expectFailure([&] { Validate(packet(0x20000000, offset, destinationAddress, 0x14000000), 0); }, "DMA_DATA GDS source range exceeds the GDS");
    }
    for (std::uint32_t selector = 0; selector < 4; ++selector) {
        for (const auto controls : {4u, 8u, 12u}) {
            if (selector == 1 && controls == 12) continue;
            expectFailure([&] { Validate(packet(selector << 29u, 0x300, destinationAddress, ((controls & 4u) << 24u) | ((controls & 8u) << 25u)), 0); }, "DMA_DATA register source is not implemented");
            expectFailure([&] { Validate(packet(0x60000000 | (selector << 20u), sourceAddress, 0x300, ((controls & 4u) << 25u) | ((controls & 8u) << 26u)), 0); }, "DMA_DATA register destination is not implemented");
        }
    }
}

void testCopies() {
    AgcDriver::QueueState state;
    alignas(8) std::array<std::uint32_t, 4> source{11, 12, 13, 14};
    alignas(8) std::array<std::uint32_t, 4> destination{};
    execute(state, makePacket(0x40, {0x10101, low(source.data()), high(source.data()), low(destination.data()), high(destination.data())}));
    check(destination[0] == 11 && destination[1] == 12 && destination[2] == 0, "64-bit COPY_DATA failed");
    execute(state, makePacket(0x40, {0x105, 0x12345678, 0, low(destination.data()), high(destination.data())}));
    check(destination[0] == 0x12345678, "immediate COPY_DATA failed");
    execute(state, makePacket(0x40, {0x505, 0x7654321, 0, low(destination.data()), high(destination.data())}));
    check(destination[0] == 0x7654321, "immediate COPY_DATA to DST_SEL 5 memory failed");
    alignas(8) std::array<std::uint64_t, 1> stamp{};
    execute(state, makePacket(0x40, {0x110509, 0, 0, low(stamp.data()), high(stamp.data())}));
    check(stamp[0] != 0, "GPU timestamp COPY_DATA to DST_SEL 5 memory failed");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x605, 1, 0, 0, 0}), 0); }, "invalid COPY_DATA destination");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0xf05, 1, 0, 0, 0}), 0); }, "invalid COPY_DATA destination");
    check(!AgcDriver::Pm4::ResolveStore(makePacket(0x40, {0x305, 1, 0, low(destination.data()), high(destination.data())}), state, 64).has_value(), "GDS COPY_DATA resolved as memory store");
    check(!AgcDriver::Pm4::ResolveStore(makePacket(0x40, {0x405, 1, 0, low(destination.data()), high(destination.data())}), state, 64).has_value(), "performance-counter COPY_DATA resolved as memory store");
    check(!AgcDriver::Pm4::ResolveStore(makePacket(0x40, {0x605, 1, 0, low(destination.data()), high(destination.data())}), state, 64).has_value(), "invalid destination COPY_DATA resolved as memory store");
    check(AgcDriver::Pm4::DecodeStores(makePacket(0x40, {0x305, 1, 0, low(destination.data()), high(destination.data())})).empty(), "GDS COPY_DATA decoded as memory store");
    check(AgcDriver::Pm4::DecodeStores(makePacket(0x40, {0x405, 1, 0, low(destination.data()), high(destination.data())})).empty(), "performance-counter COPY_DATA decoded as memory store");
    check(AgcDriver::Pm4::DecodeStores(makePacket(0x40, {0x605, 1, 0, low(destination.data()), high(destination.data())})).empty(), "invalid destination COPY_DATA decoded as memory store");
    const auto copyToGds = makePacket(0x40, {0x305, 0x89abcdef, 0, 0x20, 0});
    check(!AgcDriver::Pm4::ResolveStore(copyToGds, state, 64).has_value(), "COPY_DATA to GDS resolved as a memory store");
    execute(state, copyToGds);
    destination = {};
    const auto copyFromGds = makePacket(0x40, {0x203, 0x20, 0, low(destination.data()), high(destination.data())});
    const auto copyFromGdsStore = AgcDriver::Pm4::ResolveStore(copyFromGds, state, 64);
    check(copyFromGdsStore.has_value() && copyFromGdsStore->Bytes().size() == 4, "COPY_DATA from GDS did not resolve its source bytes");
    execute(state, copyFromGds);
    check(destination[0] == 0x89abcdef, "COPY_DATA GDS round trip failed");
    alignas(8) std::array<std::uint32_t, 2> gdsWords{0x11223344, 0x55667788};
    execute(state, makePacket(0x40, {0x10301, low(gdsWords.data()), high(gdsWords.data()), 0x20, 0}));
    destination = {};
    execute(state, makePacket(0x40, {0x10203, 0x20, 0, low(destination.data()), high(destination.data())}));
    check(destination[0] == 0x11223344 && destination[1] == 0x55667788, "64-bit COPY_DATA GDS round trip failed");
    expectFailure([&] { execute(state, makePacket(0x40, {0x10301, low(gdsWords.data()), high(gdsWords.data()), 0xfffc, 0})); }, "exceeds the GDS");
    expectFailure([&] { execute(state, makePacket(0x40, {0x10203, 0xfffc, 0, low(destination.data()), high(destination.data())})); }, "exceeds the GDS");
    alignas(8) std::array<std::uint32_t, 2> clearValues{0x55, 0x3f800000};
    execute(state, makePacket(0x40, {0x10001, low(clearValues.data()), high(clearValues.data()), 0xa00a, 0}));
    check(state.context.at(0x0a) == 0x55 && state.context.at(0x0b) == 0x3f800000, "COPY_DATA to two context registers failed");
    execute(state, makePacket(0x40, {0x1, low(&clearValues[1]), high(&clearValues[1]), 0xa323, 0}));
    check(state.context.at(0x323) == 0x3f800000 && !state.context.contains(0x324), "COPY_DATA to one context register failed");
    check(!AgcDriver::Pm4::ResolveStore(makePacket(0x40, {0x1, low(clearValues.data()), high(clearValues.data()), 0xa00c, 0}), state, 64).has_value(), "COPY_DATA to a register resolved as a memory store");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x5, 7, 0, 0xa00a, 0}), 0); }, "to a register from a register, GDS, immediate");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1, low(clearValues.data()), high(clearValues.data()), 0x2e40, 0}), 0); }, "outside the context registers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x10001, low(clearValues.data()), high(clearValues.data()), 0xa3ff, 0}), 0); }, "outside the context registers");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1, low(clearValues.data()) + 2, high(clearValues.data()), 0xa00a, 0}), 0); }, "misaligned COPY_DATA source");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1, low(clearValues.data()), high(clearValues.data()), 0x10000u, 0}), 0); }, "COPY_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x10001, low(clearValues.data()), high(clearValues.data()), 0xffffu, 0}), 0); }, "COPY_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1, low(clearValues.data()), high(clearValues.data()), 0xffffffffu, 0}), 0); }, "COPY_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1, low(clearValues.data()), high(clearValues.data()), 0xa000u, 1}), 0); }, "COPY_DATA register destination outside the register space");
    alignas(8) std::array<std::uint64_t, 2> clock{};
    const auto clockCopy = [&](std::uint64_t* target) { return makePacket(0x40, {0x06016209, 0, 0, low(target), high(target)}); };
    execute(state, clockCopy(&clock[0]));
    execute(state, clockCopy(&clock[1]));
    check(clock[0] != 0 && clock[1] >= clock[0], "GPU clock COPY_DATA failed");
    alignas(8) std::array<std::uint32_t, 2> clock32{0, 0xdeadbeef};
    execute(state, makePacket(0x40, {0x06006209, 0, 0, low(clock32.data()), high(clock32.data())}));
    check(clock32[0] != 0 && clock32[1] == 0xdeadbeef, "32-bit GPU clock COPY_DATA did not write only the low half");
    const auto clockStore =AgcDriver::Pm4::ResolveStore(clockCopy(&clock[0]), state, 64);
    check(clockStore.has_value() && clockStore->Bytes().size() == 8, "GPU clock COPY_DATA did not resolve as an 8-byte store");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x40, {0x1020a, 0, 0, low(&clock[0]), high(&clock[0])}), 0); }, "reference-clock");
    alignas(8) std::array<std::uint32_t, 2> fromRegister{0xdeadbeef, 0xdeadbeef};
    const auto registerCopy = [&](std::uint32_t control, std::uint32_t offset) { return makePacket(0x40, {control, offset, 0, low(fromRegister.data()), high(fromRegister.data())}); };
    execute(state, makePacket(0x76, {0x20c, 0x02754800, 0x2}));
    execute(state, registerCopy(0x00100200, 0x2e0c));
    check(fromRegister[0] == 0x02754800 && fromRegister[1] == 0xdeadbeef, "COPY_DATA from a shader register failed");
    execute(state, registerCopy(0x00110200, 0x2e0c));
    check(fromRegister[0] == 0x02754800 && fromRegister[1] == 0x2, "64-bit COPY_DATA from two shader registers failed");
    execute(state, makePacket(0x69, {0x10, 0xabc}));
    execute(state, registerCopy(0x00100200, 0xa010));
    check(fromRegister[0] == 0xabc, "COPY_DATA from a context register failed");
    check(!AgcDriver::Pm4::ResolveStore(registerCopy(0x00100200, 0x2e0c), state, 64).has_value(), "COPY_DATA from a register resolved before its turn");
    AgcDriver::Pm4::NoteDispatchRegisters(makePacket(0x15, {4, 2, 1, 0x8041}), state);
    execute(state, registerCopy(0x00100200, 0x2e00));
    check(fromRegister[0] == 0x8041, "COPY_DATA did not read the last dispatch initiator");
    execute(state, registerCopy(0x00100200, 0x2e01));
    check(fromRegister[0] == 4, "COPY_DATA did not read the last direct dispatch's group count");
    AgcDriver::Pm4::NoteDispatchRegisters(makePacket(0x16, {0, 0x8001}), state);
    execute(state, registerCopy(0x00100200, 0x2e00));
    check(fromRegister[0] == 0x8001, "COPY_DATA did not read the last indirect dispatch initiator");
    expectFailure([&] { execute(state, registerCopy(0x00100200, 0x2e01)); }, "has no known value");
    expectFailure([&] { execute(state, registerCopy(0x00100200, 0x2e3f)); }, "has no known value");
    expectFailure([&] { AgcDriver::Pm4::Validate(registerCopy(0x00100200, 0x1000), 0); }, "outside the shader, context and user config");
    expectFailure([&] { AgcDriver::Pm4::Validate(registerCopy(0x00110200, 0x2fff), 0); }, "outside the shader, context and user config");
    execute(state, makePacket(0x50, {0x60000000, low(source.data()), high(source.data()), low(destination.data()), high(destination.data()), 16}));
    check(source == destination, "DMA_DATA copy failed");
    execute(state, makePacket(0x50, {0x40000000, 0x44332211, 0, low(destination.data()), high(destination.data()), 6}));
    check(destination[0] == 0x44332211 && destination[1] == 0x00002211, "DMA_DATA byte fill failed");
    constexpr std::uint32_t cachePolicies = (1u << 13u) | (2u << 25u);
    std::size_t flexibleBefore = 0;
    check(sceKernelAvailableFlexibleMemorySize(&flexibleBefore) == 0, "cannot query flexible memory");
    const auto toGds = makePacket(0x50, {0x60100000 | cachePolicies, low(source.data()), high(source.data()), 0x100, 0, 16});
    const auto gdsStore = AgcDriver::Pm4::ResolveStore(toGds, state, 64);
    check(gdsStore.has_value() && gdsStore->address == AgcDriver::Pm4::GdsAddress() + 0x100 && gdsStore->Bytes().size() == 16 && std::memcmp(gdsStore->Bytes().data(), source.data(), 16) == 0, "DMA_DATA to GDS did not resolve as a store at its GDS offset");
    const auto gdsFill = AgcDriver::Pm4::ResolveStore(makePacket(0x50, {0x40100000, 0x5eed1234, 0, 0x200, 0, 8}), state, 64);
    check(gdsFill.has_value() && gdsFill->address == AgcDriver::Pm4::GdsAddress() + 0x200 && gdsFill->Bytes().size() == 8 && gdsFill->Bytes()[0] == std::byte{0x34} && gdsFill->Bytes()[7] == std::byte{0x5e}, "an immediate DMA_DATA fill of GDS did not resolve as a store at its GDS offset");
    execute(state, toGds);
    std::size_t flexibleAfter = 0;
    check(sceKernelAvailableFlexibleMemorySize(&flexibleAfter) == 0 && flexibleAfter == flexibleBefore, "the GDS was charged to the flexible memory budget");
    execute(state, makePacket(0x50, {0x20100000, 0x104, 0, 0xfff8, 0, 8}));
    destination = {};
    execute(state, makePacket(0x50, {0x20000000 | cachePolicies, 0xfff8, 0, low(destination.data()), high(destination.data()), 8}));
    check(destination[0] == 12 && destination[1] == 13 && destination[2] == 0, "DMA_DATA GDS to GDS round trip failed");
    const auto fromGds = makePacket(0x50, {0x20000000, 0x100, 0, low(destination.data()), high(destination.data()), 16});
    const auto store = AgcDriver::Pm4::ResolveStore(fromGds, state, 64);
    check(store.has_value() && store->Bytes().size() == 16 && std::memcmp(store->Bytes().data(), source.data(), 16) == 0, "DMA_DATA from GDS did not resolve its source bytes");
    destination = {};
    execute(state, fromGds);
    check(source == destination, "DMA_DATA GDS round trip failed");
    expectFailure([&] { execute(state, makePacket(0x50, {0x60100000, low(source.data()), high(source.data()), 0xfffc, 0, 8})); }, "exceeds the GDS");
    expectFailure([&] { execute(state, makePacket(0x50, {0x20000000, 0, 1, low(destination.data()), high(destination.data()), 4})); }, "exceeds the GDS");
    destination = {};
    const auto prefetch = makePacket(0x50, {0x60200000, low(source.data()), high(source.data()), low(source.data()), high(source.data()), 0x80000010});
    const auto prefetchStore = AgcDriver::Pm4::ResolveStore(prefetch, state, 64);
    check(prefetchStore.has_value() && prefetchStore->Bytes().empty(), "a DMA_DATA prefetch resolved as a memory store");
    check(!AgcDriver::Pm4::DecodeMemoryCopy(prefetch).has_value(), "a DMA_DATA prefetch decoded as a copy");
    execute(state, prefetch);
    check(source[0] == 11 && source[1] == 12 && destination[0] == 0, "a DMA_DATA prefetch wrote memory");
    expectFailure([&] { execute(state, makePacket(0x50, {0x40200000, 1, 0, 0, 0, 4})); }, "prefetch of a register");
    expectFailure([&] { execute(state, makePacket(0x50, {0x60200000, low(source.data()), high(source.data()), 0, 0, 4 | (1u << 27u)})); }, "register destination");
    expectFailure([&] { execute(state, makePacket(0x50, {0x60000000 | (1u << 15u), low(source.data()), high(source.data()), low(destination.data()), high(destination.data()), 4})); }, "reserved fields");
    expectFailure([&] { execute(state, makePacket(0x37, {0x100, 0x1000, 0, 1})); }, "guest");
#ifdef _WIN32
    auto* memory = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    check(memory != nullptr, "VirtualAlloc failed");
    DWORD previous = 0;
    check(VirtualProtect(memory, 4096, PAGE_READONLY, &previous) != 0, "VirtualProtect failed");
    try {
        expectFailure([&] { execute(state, makePacket(0x37, {0x100, low(memory), high(memory), 1})); }, "write permission");
    } catch (...) { VirtualFree(memory, 0, MEM_RELEASE); throw; }
    check(VirtualFree(memory, 0, MEM_RELEASE) != 0, "VirtualFree failed");
#endif
}

void testTraceRegisterWrites() {
    AgcDriver::QueueState state;
    const auto repeated = makePacket(0x37, {0x06010000u, 0xc343u, 0u, 0x1234u, 0x5678u});
    check(!AgcDriver::Pm4::DecodeLabelWrite(repeated), "trace register payload was decoded as a guest memory label");
    execute(state, repeated);
    check(state.userConfig.at(0x343u) == 0x5678u, "one-address trace write did not retain the last register value");
    execute(state, makePacket(0x37, {0x06000000u, 0xc340u, 0u, 1u, 2u, 3u}));
    check(state.userConfig.at(0x340u) == 1u && state.userConfig.at(0x341u) == 2u && state.userConfig.at(0x342u) == 3u, "sequential trace write did not advance the register address");
    execute(state, makePacket(0x37, {0x06010000u, 0xc347u, 0u, 4u, 5u}));
    check(state.userConfig.at(0x347u) == 5u, "one-address trace write crossed the register range");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x06000000u, 0x10000u, 0u, 1u}), 0); }, "WRITE_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x06000000u, 0xffffu, 0u, 1u, 2u}), 0); }, "WRITE_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x06000000u, 0xffffffffu, 0u, 1u}), 0); }, "WRITE_DATA register destination outside the register space");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x37, {0x06000000u, 0xc340u, 1u, 1u}), 0); }, "WRITE_DATA register destination outside the register space");
    for (const auto& invalid : {makePacket(0x37, {0x06000000u, 0xc347u, 0u, 1u, 2u}), makePacket(0x37, {0x06010000u, 0xc348u, 0u, 1u}), makePacket(0x37, {0x06010000u, 0xc343u, 1u, 1u})}) {
        expectFailure([&] { execute(state, invalid); }, "register destination outside");
    }
}

void testTagMarkers() {
    for (const auto flags : {0u, 1u, 4u}) {
        const auto tag = makePacket(0x79, {0x342u, 0xc6000005u}, flags);
        check(AgcDriver::Pm4::IsTagMarker(tag), "a tag write to 0x342 was not a tag marker");
        AgcDriver::Pm4::Validate(tag, 0x20u);
        AgcDriver::QueueState state;
        execute(state, tag);
        check(!state.userConfig.contains(0x342u), "a tag marker wrote register state");
    }
    check(!AgcDriver::Pm4::IsTagMarker(makePacket(0x79, {0x343u, 0xc6000005u}, 4)), "a write to another register was a tag marker");
    for (const auto prefix : {0xce000000u, 0xce200003u, 0xce208142u}) {
        AgcDriver::QueueState reset;
        execute(reset, makePacket(0x26, {0x1000, 1}));
        execute(reset, makePacket(0x2f, {3}));
        execute(reset, makePacket(0x10, {0x00636261}, 0x2c));
        execute(reset, makePacket(0x79, {0x342u, (prefix & 0xcf600000u) | 0x800000u}, 4));
        check(reset.indexBase == 0x100001000ull && reset.instanceCount == 3 && !reset.markers.empty(), "a queue reset suffix tag cleared queue state");
        execute(reset, makePacket(0x79, {0x342u, prefix}, 4));
        check(reset.indexBase == 0 && reset.instanceCount != 3 && reset.markers.empty() && reset.context == AgcDriver::InitialContextRegisters(),
              "a queue reset tag left queue state in place");
    }
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x79, {0x343u, 0xc6000005u}), 0x20u); }, "graphics packet in compute queue");
}

void testRegisterWriteDataDoesNotDrain() {
    const auto bumps = [](std::initializer_list<std::vector<std::uint32_t>> packets) {
        std::vector<std::uint32_t> commands;
        for (const auto& packet : packets) commands.insert(commands.end(), packet.begin(), packet.end());
        std::uint64_t fewest = std::numeric_limits<std::uint64_t>::max();
        for (int attempt = 0; attempt < 4; ++attempt) {
            AgcDriverWaitIdle_nid_postfix();
            const auto before = AgcDriver::GuestMemory::CollectEpochBumps();
            Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
            check(sceAgcDriverSubmitDcb(&packet) == 0, "WRITE_DATA submission failed");
            AgcDriverWaitIdle_nid_postfix();
            fewest = std::min(fewest, AgcDriver::GuestMemory::CollectEpochBumps() - before);
        }
        return fewest;
    };
    const auto marker = makePacket(0x79, {0x342u, 0xc1011882u, 0x6d617266u}, 4);
    const auto baseline = bumps({marker, makePacket(0x10, {0u, 0u, 0u, 0u})});
    check(bumps({marker, makePacket(0x37, {0x06010000u, 0xc343u, 0u, 0x00000065u}, 4)}) == baseline, "a tag marker followed by a register WRITE_DATA drained the device");
    check(bumps({makePacket(0x37, {0x06000000u, 0xc340u, 0u, 1u}, 4), makePacket(0x37, {0x06000000u, 0xc341u, 0u, 2u}, 4)}) == bumps({makePacket(0x10, {0u, 0u, 0u, 0u}), makePacket(0x10, {0u, 0u, 0u, 0u})}), "register WRITE_DATA packets drained the device");
}

void testUserDataWriters() {
    constexpr std::uint32_t untouched = 0xa5a5a5a5u;
    const std::uint8_t bytes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    std::uint32_t commands[16];
    const auto run = [&](std::uint32_t written, std::initializer_list<std::uint32_t> expected, const char* reason) {
        check(written == expected.size() && std::equal(expected.begin(), expected.end(), commands) && commands[written] == untouched, reason);
        AgcDriver::QueueState state;
        for (std::uint32_t offset = 0; offset < written;) {
            const auto length = ((commands[offset] >> 16u) & 0x3fffu) + 2u;
            execute(state, std::vector<std::uint32_t>(commands + offset, commands + offset + length));
            offset += length;
        }
        if (written > 4) check(state.userConfig.at(0x343u) == commands[written - 1], "user data payload did not reach the last user data register");
    };
    std::fill(std::begin(commands), std::end(commands), untouched);
    run(sceAgcDriverUserDataWritePopMarker(commands, 0), {0xc0017904u, 0x342u, 0xc2000000u}, "draw queue pop marker");
    run(sceAgcDriverUserDataWritePopMarker(commands, 1), {0xc0017900u, 0x342u, 0xc2000000u}, "compute queue pop marker");
    run(sceAgcDriverUserDataWritePacket(commands, 1, 0x12345678u, bytes, 0), {0xc0017900u, 0x342u, 0x12345678u}, "user data packet without bytes");
    run(sceAgcDriverUserDataWritePacket(commands, 1, 0x12345678u, nullptr, 9), {0xc0017900u, 0x342u, 0x12345678u}, "user data packet without a source");
    run(sceAgcDriverUserDataWritePacket(commands, 1, 0x12345678u, bytes, 2), {0xc0027900u, 0x342u, 0x12345678u, 0x00000201u}, "user data packet with an inline dword");
    std::fill(std::begin(commands), std::end(commands), untouched);
    run(sceAgcDriverUserDataWritePacket(commands, 1, 0x12345678u, bytes, 9),
        {0xc0027900u, 0x342u, 0x12345678u, 0x04030201u, 0xc0043700u, 0x06010000u, 0xc343u, 0u, 0x08070605u, 0x00000009u}, "user data packet with a payload");
    std::fill(std::begin(commands), std::end(commands), untouched);
    run(sceAgcDriverUserDataWritePushMarker(commands, 0, "frame", 6, 0x11223344u),
        {0xc0027904u, 0x342u, 0xc1011882u, 0x6d617266u, 0xc0033704u, 0x06010000u, 0xc343u, 0u, 0x00000065u}, "push marker");
    std::fill(std::begin(commands), std::end(commands), untouched);
    run(sceAgcDriverUserDataWriteSetMarker(commands, 1, "frame", 6, 0xffffffffu),
        {0xc0027900u, 0x342u, 0xc0017fffu, 0x6d617266u, 0xc0033700u, 0x06010000u, 0xc343u, 0u, 0x00000065u}, "set marker");
    std::uint32_t target = 0;
    AgcDriver::QueueState state;
    expectFailure([&] { execute(state, makePacket(0x37, {0x500u, low(&target), high(&target), 1u}, 4u)); }, "header flags 0x4");
}

void testMemoryCopyDecode() {
    using AgcDriver::Pm4::DecodeMemoryCopy;
    constexpr std::uint64_t source = 0x1120000000ull, destination = 0x403d7b400ull;
    const auto packet = [&](std::uint32_t control, std::uint64_t from, std::uint64_t to, std::uint32_t command) {
        return makePacket(0x50, {control, static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(from >> 32u), static_cast<std::uint32_t>(to), static_cast<std::uint32_t>(to >> 32u), command});
    };
    const auto copy = DecodeMemoryCopy(packet(0x60000000, source, destination, 0xbdd800));
    check(copy.has_value() && copy->source == source && copy->destination == destination && copy->bytes == 0xbdd800, "a memory-to-memory DMA_DATA did not decode as a copy");
    check(DecodeMemoryCopy(packet(0x00000000, source, destination, 64)).has_value(), "a DMA_DATA with memory selectors 0 did not decode as a copy");
    check(!DecodeMemoryCopy(packet(0x40000000, 0x44332211, destination, 64)).has_value(), "an immediate fill decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60100000, source, 0x100, 64)).has_value(), "a DMA_DATA to the GDS decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x20000000, 0x100, destination, 64)).has_value(), "a DMA_DATA from the GDS decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, destination, 64 | (1u << 26u))).has_value(), "a register source decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, destination, 64 | (1u << 27u))).has_value(), "a register destination decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, destination, 64 | (1u << 28u))).has_value(), "a non-incrementing source decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, destination, 64 | (1u << 29u))).has_value(), "a non-incrementing destination decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, destination, 0)).has_value(), "an empty DMA_DATA decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source, source + 32, 64)).has_value(), "overlapping ranges decoded as a copy");
    check(!DecodeMemoryCopy(packet(0x60000000, source + 32, source, 64)).has_value(), "overlapping ranges below the source decoded as a copy");
    check(DecodeMemoryCopy(packet(0x60000000, source, source + 64, 64)).has_value(), "adjacent ranges did not decode as a copy");
    check(!DecodeMemoryCopy(makePacket(0x40, {0x10101, 0, 0, 0, 0})).has_value(), "a COPY_DATA decoded as a DMA_DATA copy");
}

void testMemorySynchronization() {
    struct MemoryState {
        std::uint32_t source = 0;
        std::uint32_t destination = 0;
        bool read = false;
        bool written = false;
    };
    static MemoryState memory;
    memory = {};
    AgcDriver::QueueState state;
    struct FlushHookReset {
        ~FlushHookReset() { AgcDriver::GuestMemory::SetFlushHook(nullptr); }
    } reset;
    const auto resolve = [](std::uint64_t address, std::size_t bytes) {
        check(bytes == sizeof(std::uint32_t), "memory transfer resolved an unrelated range");
        if (address == reinterpret_cast<std::uintptr_t>(&memory.destination)) {
            memory.written = true;
        } else {
            check(address == reinterpret_cast<std::uintptr_t>(&memory.source), "memory transfer resolved an unrelated source");
            memory.source = 42;
            memory.read = true;
        }
    };
    AgcDriver::GuestMemory::SetFlushHook(resolve);
    execute(state, makePacket(0x37, {0x100, low(&memory.destination), high(&memory.destination), 17}));
    check(memory.written && !memory.read && memory.destination == 17, "WRITE_DATA did not synchronize its destination");
    for (const auto opcode : {0x40u, 0x50u}) {
        memory = {};
        const auto packet = opcode == 0x40
            ? makePacket(opcode, {0x101, low(&memory.source), high(&memory.source), low(&memory.destination), high(&memory.destination)})
            : makePacket(opcode, {0x60000000, low(&memory.source), high(&memory.source), low(&memory.destination), high(&memory.destination), 4});
        execute(state, packet);
        check(memory.read && memory.written && memory.destination == 42, "memory copy used stale data before range synchronization");
    }
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t, std::size_t) {
        throw std::runtime_error("range synchronization failed");
    });
    expectFailure([&] { execute(state, makePacket(0x37, {0x100, low(&memory.destination), high(&memory.destination), 99})); }, "range synchronization failed");
    check(memory.destination == 42, "failed synchronization changed the destination");
}

void testLabelLoadWidths() {
    alignas(8) static std::array<std::uint32_t, 2> label{0x15u, 0x2au};
    const auto address = reinterpret_cast<std::uint64_t>(label.data());
    check(AgcDriver::Pm4::LoadLabel(address + 4, 8) == 0x0000002a00000015ull, "an 8-byte label load at a 4-byte-aligned address does not read the 8-byte-aligned label below it");
    check(AgcDriver::Pm4::LoadLabel(address + 6, 4) == 0x2au, "a 4-byte label load at an unaligned address does not read the 4-byte-aligned label below it");
    for (const std::size_t bytes : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{16}}) {
        bool rejected = false;
        try { static_cast<void>(AgcDriver::Pm4::LoadLabel(address, bytes)); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "a label load of a width other than 4 or 8 bytes was not rejected");
    }
}

void testLabelReadRejections() {
    alignas(8) static std::array<std::uint32_t, 4> label{0x15u, 0x2au, 0x3fu, 0x54u};
    const auto address = reinterpret_cast<std::uint64_t>(label.data());
    struct FlushHookReset {
        ~FlushHookReset() { AgcDriver::GuestMemory::SetFlushHook(nullptr); }
    } reset;
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t, std::size_t) { throw std::runtime_error("a rejected label read flushed GPU writes"); });
    const auto rejected = [](std::uint64_t at, std::size_t bytes) {
        try {
            static_cast<void>(AgcDriver::GuestMemory::ReadLabel(at, bytes));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    for (const std::size_t bytes : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{16}}) check(rejected(address, bytes), "a label read of a width other than 4 or 8 bytes was not rejected before it touched memory");
    check(rejected(address + 2, 4), "a 4-byte label read at a 2-byte-aligned address was not rejected before it touched memory");
    check(rejected(address + 4, 8), "an 8-byte label read at a 4-byte-aligned address was not rejected before it touched memory");
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    check(AgcDriver::GuestMemory::ReadLabel(address + 4, 4) == 0x2au, "a 4-byte label read at its own address read another word");
    check(AgcDriver::GuestMemory::ReadLabel(address + 8, 8) == 0x000000540000003full, "an 8-byte label read at its own address read other words");
}

void testWrittenLabelPolledAcrossThreads() {
    struct alignas(8) Shared {
        std::uint32_t label = 0;
        std::uint32_t payload = 0;
    };
    static Shared shared;
    std::atomic_ref<std::uint32_t>(shared.label).store(0, std::memory_order_relaxed);
    std::thread writer([] {
        AgcDriver::QueueState state;
        shared.payload = 7;
        execute(state, makePacket(0x37, {0x100, low(&shared.label), high(&shared.label), 1}));
    });
    while (std::atomic_ref<std::uint32_t>(shared.label).load(std::memory_order_acquire) != 1) std::this_thread::yield();
    const auto seen = shared.payload;
    writer.join();
    check(seen == 7, "a label written by WRITE_DATA was seen before the data written ahead of it");
}

template <std::size_t Words>
void testWriteDataPublishesEachDword() {
    struct alignas(8) Shared {
        std::array<std::uint32_t, 4> label{};
        std::uint32_t payload = 0;
    };
    static Shared shared;
    for (std::uint32_t round = 1; round <= 32; ++round) {
        for (auto& word : shared.label) std::atomic_ref<std::uint32_t>(word).store(0, std::memory_order_relaxed);
        std::thread writer([round] {
            AgcDriver::QueueState state;
            shared.payload = round;
            const auto* const label = shared.label.data();
            if constexpr (Words == 2) execute(state, makePacket(0x37, {0x100, low(label), high(label), round, round}));
            else execute(state, makePacket(0x37, {0x100, low(label), high(label), round, round, round}));
        });
        const auto polled = reinterpret_cast<std::uint64_t>(&shared.label[Words - 1]);
        while (AgcDriver::Pm4::LoadLabel(polled, sizeof(std::uint32_t)) != round) std::this_thread::yield();
        const auto seen = shared.payload;
        writer.join();
        check(seen == round, "the last dword of a multi-dword WRITE_DATA was seen before the data written ahead of it");
    }
}

static_assert(AgcDriver::GuestMemory::LabelStoreWidth(8, 8) == 8 && AgcDriver::GuestMemory::LabelStoreWidth(4, 8) == 4 && AgcDriver::GuestMemory::LabelStoreWidth(8, 4) == 4);
static_assert(AgcDriver::GuestMemory::LabelStoreWidth(2, 4) == 0 && AgcDriver::GuestMemory::LabelStoreWidth(0, 2) == 0 && AgcDriver::GuestMemory::LabelStoreWidth(0, 16) == 0);

template <std::size_t Width>
void testLabelWrittenWithAlignmentOne() {
    struct alignas(8) Shared {
        std::array<std::uint32_t, 6> payload{};
        std::uint64_t label = 0;
        std::uint64_t tail = 0;
    };
    static Shared shared;
    const auto label = reinterpret_cast<std::uint64_t>(&shared.label);
    const std::array<std::uint64_t, 2> reset{};
    AgcDriver::GuestMemory::Write(label, std::as_bytes(std::span(reset)), 1);
    std::thread writer([label] {
        const std::array<std::uint32_t, 6> payload{1, 2, 3, 4, 5, 6};
        AgcDriver::GuestMemory::Write(reinterpret_cast<std::uint64_t>(shared.payload.data()), std::as_bytes(std::span(payload)), 1);
        const std::uint64_t value = 1;
        AgcDriver::GuestMemory::Write(label, std::as_bytes(std::span(&value, 1)).first(Width), 1);
    });
    while (AgcDriver::Pm4::LoadLabel(label, Width) != 1) std::this_thread::yield();
    const auto seen = shared.payload;
    writer.join();
    check(seen == std::array<std::uint32_t, 6>{1, 2, 3, 4, 5, 6}, "a label written with alignment 1 was seen before the data written ahead of it");
}

void testConditionalValidation() {
    alignas(4) static std::uint32_t condition = 0;
    const auto valid = makePacket(0x22, {low(&condition), high(&condition), 0, 0x3fff});
    check(AgcDriver::Pm4::UnsupportedReason(valid[0]).empty() && AgcDriver::Pm4::AccessesMemory(valid[0]), "COND_EXEC is rejected or does not synchronize guest memory");
    AgcDriver::Pm4::Validate(valid, 0);
    AgcDriver::Pm4::Validate(valid, 0x20);
    check(AgcDriver::Pm4::ConditionalWords(valid) == 0x3fff, "COND_EXEC count decoded wrong");
    check(AgcDriver::Pm4::ConditionalWords(makePacket(0x22, {low(&condition), high(&condition), 0, 0})) == 0, "empty COND_EXEC range decoded wrong");
    AgcDriver::Pm4::Validate(makePacket(0x22, {low(&condition), high(&condition), 3u << 25u, 5}), 0x20);
    const auto invalidWord = [&](std::size_t word, std::uint32_t value, std::uint32_t queue, const char* text) {
        auto packet = valid;
        packet[word] = value;
        expectFailure([&] { AgcDriver::Pm4::Validate(packet, queue); }, text);
    };
    invalidWord(1, low(&condition) | 1u, 0, "reserved address bits");
    invalidWord(1, low(&condition) | 2u, 0x20, "reserved address bits");
    invalidWord(2, 0x10000u, 0, "above 48");
    invalidWord(3, 3u << 25u, 0, "reserved control fields");
    invalidWord(3, 1u, 0x20, "reserved control fields");
    invalidWord(3, 1u << 27u, 0x20, "reserved control fields");
    invalidWord(4, 0x4000u, 0, "reserved count bits");
    invalidWord(4, 0x80000005u, 0x20, "reserved count bits");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x22, {0, 0, 0}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x22, {0, 0, 0, 0, 0}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x22, {0, 0, 0, 0}, 1), 0); }, "header flags");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x22, {0, 0, 0, 0}, 2), 0x20); }, "header flags");
    expectFailure([] { AgcDriver::Pm4::ConditionalWords(makePacket(0x37, {0x100, 0, 0, 0})); }, "expected COND_EXEC");
    AgcDriver::QueueState state;
    expectFailure([&] { AgcDriver::Pm4::Execute(valid, state); }, "driver execution");
}

void testConditionReadSynchronization() {
    alignas(4) static std::uint32_t condition = 0;
    static std::size_t flushed = 0;
    condition = 0;
    flushed = 0;
    struct FlushHookReset {
        ~FlushHookReset() { AgcDriver::GuestMemory::SetFlushHook(nullptr); }
    } reset;
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t address, std::size_t bytes) {
        check(address == reinterpret_cast<std::uintptr_t>(&condition) && bytes == sizeof(condition), "COND_EXEC synchronized an unrelated range");
        condition = 0x80;
        ++flushed;
    });
    const auto packet = makePacket(0x22, {low(&condition), high(&condition), 0, 5});
    check(AgcDriver::Pm4::ReadCondition(packet) == 0x80 && flushed == 1, "COND_EXEC read its condition before the GPU work that writes it");
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t, std::size_t) {
        throw std::runtime_error("condition synchronization failed");
    });
    expectFailure([&] { AgcDriver::Pm4::ReadCondition(packet); }, "condition synchronization failed");
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    expectFailure([] { AgcDriver::Pm4::ReadCondition(makePacket(0x22, {0x1000, 0, 0, 5})); }, "guest");
}

void testWriteChangedKeepsUntouchedBytes() {
    alignas(256) static std::uint8_t guest[256];
    std::memset(guest, 0, sizeof(guest));
    std::vector<std::byte> original(sizeof(guest)), current(sizeof(guest));
    current[3] = std::byte{7};
    guest[100] = 0x55;
    AgcDriver::GuestMemory::WriteChanged(reinterpret_cast<std::uintptr_t>(guest), current, original);
    check(guest[3] == 7 && guest[100] == 0x55, "write-back rolled back a byte the GPU did not change");
}

void testWriteChangedStoresExactlyTheChangedRuns() {
    alignas(256) static std::uint8_t guest[1024 + 13];
    std::vector<std::byte> original(sizeof(guest)), current(sizeof(guest));
    std::uint32_t seed = 12345;
    const auto next = [&] { return seed = seed * 1103515245u + 12345u, seed >> 16u; };
    for (std::size_t i = 0; i < sizeof(guest);) {
        const auto length = 1 + next() % 40;
        const bool changed = next() % 2 == 0;
        for (std::size_t j = i; j < std::min(sizeof(guest), i + length); ++j) {
            original[j] = static_cast<std::byte>(next());
            current[j] = changed && next() % 9 != 0 ? static_cast<std::byte>(static_cast<std::uint8_t>(original[j]) ^ (1u + next() % 255u)) : original[j];
        }
        i += length;
    }
    for (std::size_t i = 0; i < sizeof(guest); ++i) guest[i] = static_cast<std::uint8_t>(0xa0u ^ i);
    AgcDriver::GuestMemory::WriteChanged(reinterpret_cast<std::uintptr_t>(guest), current, original);
    for (std::size_t i = 0; i < sizeof(guest); ++i) {
        const auto expected = current[i] != original[i] ? static_cast<std::uint8_t>(current[i]) : static_cast<std::uint8_t>(0xa0u ^ i);
        check(guest[i] == expected, "write-back stored a byte the GPU did not change or missed one it did");
    }
}

void testWriteChangedKeepingGuestKeepsCpuWrites() {
    alignas(256) static std::uint8_t guest[1024 + 13];
    std::vector<std::byte> original(sizeof(guest)), current(sizeof(guest));
    std::uint32_t seed = 777;
    const auto next = [&] { return seed = seed * 1103515245u + 12345u, seed >> 16u; };
    std::vector<std::uint8_t> cpu(sizeof(guest));
    for (std::size_t i = 0; i < sizeof(guest); ++i) {
        original[i] = static_cast<std::byte>(next());
        const auto kind = next() % 4;
        current[i] = kind >= 2 ? static_cast<std::byte>(static_cast<std::uint8_t>(original[i]) ^ (1u + next() % 255u)) : original[i];
        cpu[i] = kind % 2 == 1 ? static_cast<std::uint8_t>(static_cast<std::uint8_t>(original[i]) ^ (1u + next() % 255u)) : static_cast<std::uint8_t>(original[i]);
        guest[i] = cpu[i];
    }
    AgcDriver::GuestMemory::WriteChangedKeepingGuest(reinterpret_cast<std::uintptr_t>(guest), current, original);
    for (std::size_t i = 0; i < sizeof(guest); ++i) {
        const auto expected = cpu[i] != static_cast<std::uint8_t>(original[i]) ? cpu[i] : static_cast<std::uint8_t>(current[i]);
        check(guest[i] == expected, "write-back overwrote a byte the CPU changed since the upload, or skipped one it did not");
    }
    for (std::size_t i = 0; i < sizeof(guest); ++i) guest[i] = static_cast<std::uint8_t>(original[i]);
    AgcDriver::GuestMemory::WriteChangedKeepingGuest(reinterpret_cast<std::uintptr_t>(guest), current, original);
    for (std::size_t i = 0; i < sizeof(guest); ++i) check(guest[i] == static_cast<std::uint8_t>(current[i]), "write-back skipped a changed byte although the guest still held the upload");
}

void testWriteChangedCommittedLeavesCpuPages() {
    constexpr std::size_t Page = 4096, Lead = 3, Size = 3 * Page + 13;
    alignas(Page) static std::uint8_t guest[(Size + 7) & ~std::size_t{7}];
    std::vector<std::byte> original(Size), current(Size);
    for (std::size_t i = 0; i < Size; ++i) {
        original[i] = static_cast<std::byte>(i * 7u);
        current[i] = i % 3 == 0 ? original[i] : static_cast<std::byte>(i * 7u + 1u);
        guest[i] = static_cast<std::uint8_t>(original[i]);
    }
    const auto begin = reinterpret_cast<std::uintptr_t>(guest);
    guest[0] ^= 1u;
    guest[Page + 5] ^= 1u;
    const std::vector<std::uint8_t> cpu(guest, guest + Size);
    const auto left = AgcDriver::GuestMemory::WriteChangedCommitted(begin + Lead, std::span(current).subspan(Lead), std::span(original).subspan(Lead));
    check(left.size() == 1 && left.front() == std::pair<std::uint64_t, std::uint64_t>{begin + Page, begin + 2 * Page}, "an image write-back did not name exactly the page the CPU changed");
    for (std::size_t i = 0; i < Size; ++i) check(guest[i] == (i < Lead || i / Page == 1 ? cpu[i] : static_cast<std::uint8_t>(current[i])), "an image write-back did not store exactly the pages the CPU left alone");
}

void testWriteChangedCommittedDuringCpuWrites() {
    constexpr std::uint64_t Old = 0x309764a70u;
    static std::array<std::uint64_t, 1u << 17> guest;
    std::vector<std::uint64_t> original(guest.size(), Old), current(guest.size(), 0x7fffeeeeddddccccu);
    for (int round = 0; round < 8; ++round) {
        guest.fill(Old);
        std::atomic<bool> started{false};
        std::thread cpu([&] {
            started.store(true, std::memory_order_release);
            for (std::size_t i = guest.size(); i-- != 0;) std::atomic_ref(guest[i]).store(Old + 0x100u * (1u + i % 7u), std::memory_order_relaxed);
        });
        while (!started.load(std::memory_order_acquire)) {}
        static_cast<void>(AgcDriver::GuestMemory::WriteChangedCommitted(reinterpret_cast<std::uintptr_t>(guest.data()), std::as_bytes(std::span(current)), std::as_bytes(std::span(original))));
        cpu.join();
        for (std::size_t i = 0; i < guest.size(); ++i) check(guest[i] == Old + 0x100u * (1u + i % 7u), "an image write-back tore or replaced a pointer the CPU wrote meanwhile");
    }
}

void testWriteChangedCommittedStopsAtUnchangedWord(std::size_t unchanged) {
    constexpr std::uint64_t Old = 1, New = 2, Cpu = 3;
    alignas(4096) static std::array<std::uint64_t, 512> guest;
    std::vector<std::uint64_t> original(guest.size(), Old), current(guest.size(), New);
    const std::size_t begin = guest.size() - 2 * unchanged;
    std::fill_n(current.begin() + static_cast<std::ptrdiff_t>(begin), unchanged, Old);
    const std::size_t written = begin + unchanged / 2;
    unsigned ahead = 0;
    for (int round = 0; round < 2000; ++round) {
        guest.fill(Old);
        std::atomic<bool> started{false};
        bool writtenFirst = false;
        std::thread cpu([&] {
            started.store(true, std::memory_order_release);
            while (std::atomic_ref(guest[0]).load() == Old) {}
            static_cast<void>(std::atomic_ref(guest[written]).exchange(Cpu));
            writtenFirst = std::atomic_ref(guest[begin - 1]).load() == Old;
        });
        while (!started.load(std::memory_order_acquire)) {}
        const auto address = reinterpret_cast<std::uintptr_t>(guest.data());
        const auto left = AgcDriver::GuestMemory::WriteChangedCommitted(address, std::as_bytes(std::span(current)), std::as_bytes(std::span(original)));
        cpu.join();
        check(guest[written] == Cpu, "an image write-back replaced a word the GPU did not change");
        if (!writtenFirst) continue;
        ++ahead;
        check(guest[begin + unchanged] == Old, "an image write-back went on after a word the CPU changed and the GPU did not");
        check(left.size() == 1 && left.front() == std::pair<std::uint64_t, std::uint64_t>{address, address + sizeof(guest)}, "an image write-back did not name a page in which the CPU changed a word the GPU did not");
    }
    std::printf("image write-back: the CPU wrote one of %zu unchanged words ahead of the store in %u of 2000 rounds\n", unchanged, ahead);
    check(ahead != 0 || std::thread::hardware_concurrency() < 2, "the CPU never wrote an unchanged word ahead of an image write-back, so this case tested nothing");
}

void testWriteChangedCommittedKeepsWordAtEdge(std::size_t stored, std::uint64_t cpuWord) {
    constexpr std::uint64_t Old = 0x309764a70, New = 0x1111111111111111;
    alignas(4096) static std::array<std::uint64_t, 512> guest;
    const std::vector<std::uint64_t> original(guest.size(), Old), current(guest.size(), New);
    const std::size_t bytes = sizeof(guest) - sizeof(std::uint64_t) + stored;
    unsigned ahead = 0;
    for (int round = 0; round < 2000; ++round) {
        guest.fill(Old);
        std::atomic<bool> started{false};
        bool writtenFirst = false;
        std::thread cpu([&] {
            started.store(true, std::memory_order_release);
            while (std::atomic_ref(guest[0]).load() == Old) {}
            writtenFirst = std::atomic_ref(guest.back()).exchange(cpuWord) == Old;
        });
        while (!started.load(std::memory_order_acquire)) {}
        const auto address = reinterpret_cast<std::uintptr_t>(guest.data());
        static_cast<void>(AgcDriver::GuestMemory::WriteChangedCommitted(address, std::as_bytes(std::span(current)).first(bytes), std::as_bytes(std::span(original)).first(bytes)));
        cpu.join();
        check(guest.back() == cpuWord, "an image write-back left a part of the image in a word the CPU wrote at the edge of the stored bytes");
        ahead += writtenFirst ? 1u : 0u;
    }
    std::printf("image write-back: the CPU wrote the word at the edge of %zu stored bytes ahead of the store in %u of 2000 rounds\n", stored, ahead);
    check(ahead != 0 || std::thread::hardware_concurrency() < 2, "the CPU never wrote the word at the edge ahead of an image write-back, so this case tested nothing");
}

void testWriteChangedChunksOfEveryDensity() {
    alignas(64) static std::uint8_t guest[128];
    constexpr std::size_t Tail = 5;
    std::vector<std::byte> original(96 + Tail), current(96 + Tail);
    for (std::size_t i = 0; i < original.size(); ++i) original[i] = current[i] = static_cast<std::byte>(i);
    const std::array<std::uint32_t, 6> masks = {0x0421u, 0x8421u, 0x8423u, 0xfb7bu, 0x5ad7u, 0xffffu};
    for (std::size_t chunk = 0; chunk < masks.size(); ++chunk) {
        for (std::size_t bit = 0; bit < 16; ++bit) {
            if ((masks[chunk] >> bit) & 1u) current[chunk * 16 + bit] ^= std::byte{0xff};
        }
    }
    current[96] ^= std::byte{0xff};
    current[99] ^= std::byte{0xff};
    const auto limit = AgcDriver::GuestMemory::ChangedByteStoreLimit();
    check(limit == 4u || limit == 16u, "the byte-store limit is neither the masked-store cut-off nor every density");
    for (const std::size_t offset : {std::size_t{0}, std::size_t{1}}) {
        const auto size = offset == 0 ? std::size_t{96} : current.size();
        for (const auto byteStoreLimit : {0u, 4u, 16u, limit}) {
            for (std::size_t i = 0; i < sizeof(guest); ++i) guest[i] = static_cast<std::uint8_t>(0xa0u ^ i);
            AgcDriver::GuestMemory::WriteChanged(reinterpret_cast<std::uintptr_t>(guest + offset), std::span(current).first(size), std::span(original).first(size), byteStoreLimit);
            for (std::size_t i = 0; i < sizeof(guest); ++i) {
                const bool inside = i >= offset && i - offset < size;
                const auto expected = inside && current[i - offset] != original[i - offset] ? static_cast<std::uint8_t>(current[i - offset]) : static_cast<std::uint8_t>(0xa0u ^ i);
                check(guest[i] == expected, "write-back of chunks with 3, 4, 5, 13, 10 and 16 changed bytes, aligned or one byte off with a 5-byte tail, stored a byte the GPU did not change or missed one it did");
            }
        }
    }
}

void testEventWrite() {
    for (const auto& [eventType, name] : {std::pair{0x06u, "CACHE_FLUSH"}, std::pair{0x0eu, "BREAK_BATCH"}, std::pair{0x35u, "THREAD_TRACE_MARKER"}}) {
        std::string refusal;
        try { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0); } catch (const std::exception& error) { refusal = error.what(); }
        check(refusal.empty(), ("EVENT_WRITE refused the event " + std::string(name) + ": " + refusal).c_str());
    }
    for (const auto eventType : {0x07u, 0x0fu, 0x10u}) {
        AgcDriver::Pm4::Validate(makePacket(0x46, {0x400u | eventType}), 0);
        for (std::uint32_t index = 0; index < 8; ++index) {
            if (index == 4) continue;
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0); }, "partial-flush event index");
        }
        if (eventType == 0x07) {
            AgcDriver::Pm4::Validate(makePacket(0x46, {0x407}), 0x20);
        } else {
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x400u | eventType}), 0x20); }, "compute queue");
        }
    }
    for (const auto eventType : {0x06u, 0x16u, 0x31u, 0x2au, 0x2cu, 0x2eu}) {
        for (const auto index : {0u, 7u}) {
            AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0);
        }
        for (std::uint32_t index = 1; index < 7; ++index) {
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0); }, "cache-flush event index");
        }
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0x20); }, "compute queue");
    }
    AgcDriver::Pm4::Validate(makePacket(0x46, {0x139, 0x1000, 0x2}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x139, 0x1000, 0x2}), 0x20); }, "compute queue");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x039, 0x1000, 0x2}), 0); }, "counter dump event index");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x139, 0x1004, 0x2}), 0); }, "misaligned occlusion counter");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x139, 0, 0}), 0); }, "null or misaligned occlusion counter");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x139, 0x1000}), 0); }, "packet size");
    const auto sampleControl = [](std::uint32_t blocks) { return (blocks << 11u) | (2u << 9u); };
    AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu), 0}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffffu), 0}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0u), 0}), 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu), 0}), 0x20); }, "compute queue");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x038, sampleControl(0xffu), 0}), 0); }, "pixel pipe statistics control event index");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu)}), 0); }, "packet size");
    for (const auto bits : {1u, 4u, 1u << 27u, 1u << 31u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu) | bits, 0}), 0); }, "PIXEL_PIPE_STAT_CONTROL reserved bits");
    }
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu), 1}), 0); }, "PIXEL_PIPE_STAT_CONTROL reserved bits");
    for (const auto counter : {1u, 3u, 4u, 7u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, sampleControl(0xffu) | (counter << 3u), 0}), 0); }, "occlusion count 0");
    }
    for (const auto stride : {0u, 1u, 3u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x138, (0xffu << 11u) | (stride << 9u), 0}), 0); }, "strides other than 128 bits");
    }
    AgcDriver::QueueState controlled;
    check(controlled.sampleDumpBlocks == AgcDriver::AllSampleDumpBlocks, "a queue must dump every counter block before any PIXEL_PIPE_STAT_CONTROL");
    execute(controlled, makePacket(0x46, {0x138, sampleControl(0xffu), 0}));
    check(controlled.sampleDumpBlocks == 0xffu, "PIXEL_PIPE_STAT_CONTROL must select the counter blocks a dump writes");
    execute(controlled, makePacket(0x46, {0x138, sampleControl(0x8001u), 0}));
    check(controlled.sampleDumpBlocks == 0x8001u, "PIXEL_PIPE_STAT_CONTROL must replace the previous block selection");
    execute(controlled, makePacket(0x12, {0}));
    check(controlled.sampleDumpBlocks == 0x8001u, "CLEAR_STATE must keep the PIXEL_PIPE_STAT_CONTROL block selection");
    execute(controlled, makePacket(0x10, {0, 0}, 0x68));
    check(controlled.sampleDumpBlocks == 0x8001u, "a CONTEXT_STATE clear must keep the PIXEL_PIPE_STAT_CONTROL block selection");
    execute(controlled, makePacket(0x10, {0}, 0x24));
    check(controlled.sampleDumpBlocks == AgcDriver::AllSampleDumpBlocks, "a dispatch reset must restore every counter block");
    for (const auto bit : {0x40u, 0x80u, 0x800u, 0x80000000u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x410u | bit}), 0); }, "reserved bits");
    }
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x410}, 2), 0); }, "header flags");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x410, 0, 0}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x13a, 0, 0}), 0); }, "event type 58");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x0d}), 0); }, "event type 13");
    for (const auto eventType : {0x19u, 0x1au, 0x26u, 0x35u}) {
        AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0);
        AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0x20);
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x100u | eventType}), 0); }, "pipeline statistics, SQ or thread trace marker event index");
    }
    for (const auto eventType : {0x0eu, 0x24u}) {
        AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0);
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0x20); }, "compute queue");
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x400u | eventType}), 0); }, "BREAK_BATCH or VGT_FLUSH event index");
    }
    for (const auto eventType : {0x33u, 0x34u, 0x36u, 0x37u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0); }, ("event type " + std::to_string(eventType)).c_str());
    }
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x46, {0x1e, 0x1000, 0}), 0); }, "event type 30");
    for (const auto eventType : {0x01u, 0x02u, 0x03u, 0x20u}) {
        AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0);
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType}), 0x20); }, "compute queue");
        for (std::uint32_t index = 1; index < 8; ++index) {
            if (index == 3) continue;
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0); }, "stream-out statistics event index");
        }
        for (const auto index : {3u, 8u, 9u, 10u, 11u}) {
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType, 0x1000, 0x2}), 0); }, "stream-out statistics sampling to memory is not implemented");
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0); }, "stream-out statistics sampling to memory is not implemented");
        }
        for (const auto index : {12u, 13u, 14u, 15u}) {
            expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {(index << 8u) | eventType}), 0); }, "reserved bits");
        }
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x46, {eventType, 0x1000, 0x2}), 0); }, "packet size");
    }
}

void testAcquireMem() {
    const auto captured = makePacket(0x58, {0x02007fc0, 0, 0, 0, 0, 10, 0x200});
    AgcDriver::Pm4::Validate(captured, 0);
    check(AgcDriver::Pm4::UsesGpuCacheBarrier(captured), "L1 acquire must preserve GPU render targets");
    for (const auto flags : {0u, 0x200u, 0x3ffu, 0x10200u, 0x20200u}) {
        auto packet = captured;
        packet[7] = flags;
        check(AgcDriver::Pm4::UsesGpuCacheBarrier(packet), "GPU cache acquire requires an unnecessary host writeback");
    }
    for (const auto flags : {0x400u, 0x800u, 0x1000u, 0x4000u, 0x8000u}) {
        auto packet = captured;
        packet[7] = flags;
        check(!AgcDriver::Pm4::UsesGpuCacheBarrier(packet), "L2 acquire lost host synchronization");
    }
    check(!AgcDriver::Pm4::UsesGpuCacheBarrier(makePacket(0x58, {0x00800000, 0xffffffff, 0, 0, 0, 10})), "legacy acquire lost host synchronization");
    expectFailure([] { AgcDriver::Pm4::UsesGpuCacheBarrier({}); }, "requires ACQUIRE_MEM");
    expectFailure([] { AgcDriver::Pm4::UsesGpuCacheBarrier(makePacket(0x58, {0, 0, 0, 0, 0, 0, 0x2000})); }, "cache discard");
    AgcDriver::Pm4::Validate(makePacket(0x58, {0x82007fc0, 1, 0, 0xffffffff, 0, 0xffff, 0x200}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x58, {0x80000000, 0, 0, 0, 0, 10, 0x200}), 0x20);
    AgcDriver::Pm4::Validate(makePacket(0x58, {0x00800000, 0xffffffff, 0, 0, 0, 10}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x58, {0x80800000, 16, 0, 0x1000, 0, 0}), 0x20);
    expectFailure([&] { AgcDriver::Pm4::Validate(captured, 0x20); }, "compute queue");
    const auto invalidWord = [&](std::size_t index, std::uint32_t value, const char* reason) {
        auto packet = captured;
        packet[index] = value;
        expectFailure([&] { AgcDriver::Pm4::Validate(packet, 0); }, reason);
    };
    invalidWord(0, captured[0] | 2u, "header flags");
    invalidWord(1, 4, "control flags");
    invalidWord(1, 0x00800000, "control flags");
    invalidWord(3, 0x100, "range high bits");
    invalidWord(5, 0x100, "range high bits");
    invalidWord(6, 0x10000, "poll interval");
    invalidWord(7, 0x40000, "GCR flags");
    invalidWord(7, 0x2000, "cache discard");
    AgcDriver::Pm4::Validate(makePacket(0x58, {0, 0xffffffff, 0xff, 0, 0, 10, 0xc3b1}), 0);
    AgcDriver::Pm4::Validate(makePacket(0x58, {0, 2, 0, 0xffffffff, 0, 0, 0}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x58, {0, 2, 0, 0xffffffff, 0xff, 0, 0}), 0); }, "range exceeds");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x58, {0, 0, 0, 0, 0}), 0); }, "packet size");
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x58, {0, 0, 0, 0, 0, 0, 0, 0}), 0); }, "packet size");
}

void testPredication() {
    alignas(16) std::uint64_t flag[4] = {0, 0, 0, 0};
    auto* flag32 = reinterpret_cast<std::uint32_t*>(&flag[2]);
    const auto setPredication = [&](std::uint32_t operation, bool executeWhenSet, const void* address) {
        return makePacket(0x20, {(operation << 16u) | (executeWhenSet ? 0x100u : 0u) | 0x1000u, low(address), high(address)});
    };
    AgcDriver::QueueState state;
    check(AgcDriver::Pm4::PredicationPasses(state), "inactive predication must pass");
    execute(state, setPredication(3, true, &flag[0]));
    check(state.predication.operation == 3 && state.predication.executeWhenSet && state.predication.address == reinterpret_cast<std::uintptr_t>(&flag[0]), "BOOL64 predication state mismatch");
    check(!AgcDriver::Pm4::PredicationPasses(state), "zero BOOL64 value must skip draw-visible packets");
    flag[0] = 1ull << 40u;
    check(AgcDriver::Pm4::PredicationPasses(state), "upper BOOL64 bits must count");
    execute(state, setPredication(3, false, &flag[0]));
    check(!AgcDriver::Pm4::PredicationPasses(state), "non-zero BOOL64 value must skip draw-not-visible packets");
    flag[0] = 0;
    check(AgcDriver::Pm4::PredicationPasses(state), "zero BOOL64 value must run draw-not-visible packets");
    execute(state, setPredication(4, true, &flag[2]));
    flag[2] = 0xffffffff00000000ull;
    check(*flag32 == 0 && !AgcDriver::Pm4::PredicationPasses(state), "BOOL32 must read only 32 bits");
    *flag32 = 7;
    check(AgcDriver::Pm4::PredicationPasses(state), "non-zero BOOL32 value must run draw-visible packets");
    execute(state, setPredication(0, false, nullptr));
    check(state.predication.operation == 0 && AgcDriver::Pm4::PredicationPasses(state), "clear must end predication");
    check(AgcDriver::Pm4::SnapshotsPredicate(setPredication(3, true, &flag[0])), "BOOL64 predication must take its value at SET_PREDICATION");
    for (const std::uint32_t operation : {0u, 1u, 4u}) check(!AgcDriver::Pm4::SnapshotsPredicate(setPredication(operation, true, &flag[0])), "only BOOL64 predication takes its value at SET_PREDICATION");
    state.predication.snapshot = true;
    execute(state, setPredication(3, true, &flag[0]));
    check(!state.predication.snapshot.has_value(), "a new SET_PREDICATION must drop the earlier snapshot");

    alignas(16) std::uint64_t counters[AgcDriver::Pm4::SampleDumpBlocks * 2] = {};
    constexpr std::uint64_t ready = 1ull << 63u;
    const auto setZPass = [&](bool executeWhenSet, bool runWhenUnwritten) {
        return makePacket(0x20, {(1u << 16u) | (executeWhenSet ? 0x100u : 0u) | (runWhenUnwritten ? 0x1000u : 0u), low(&counters[0]), high(&counters[0])});
    };
    AgcDriver::Pm4::Validate(setZPass(true, false), 0);
    check(AgcDriver::Pm4::PredicationBytes({1, 1, false, false}) == AgcDriver::Pm4::SampleDumpBlocks * 16, "Z-pass predication must read every counter pair");
    execute(state, setZPass(true, true));
    check(state.predication.operation == 1 && state.predication.runWhenUnwritten, "Z-pass predication state mismatch");
    check(AgcDriver::Pm4::PredicationPasses(state), "unwritten counters must run packets under the no-wait hint");
    execute(state, setZPass(true, false));
    expectFailure([&] { static_cast<void>(AgcDriver::Pm4::PredicationPasses(state)); }, "never written");
    for (std::size_t db = 0; db < AgcDriver::Pm4::SampleDumpBlocks; ++db) counters[db * 2] = counters[db * 2 + 1] = ready | (100u + db);
    check(!AgcDriver::Pm4::PredicationPasses(state), "equal begin and end counters must skip draw-visible packets");
    execute(state, setZPass(false, false));
    check(AgcDriver::Pm4::PredicationPasses(state), "equal begin and end counters must run draw-not-visible packets");
    counters[AgcDriver::Pm4::SampleDumpBlocks * 2 - 1] += 3;
    check(!AgcDriver::Pm4::PredicationPasses(state), "samples in the last block must skip draw-not-visible packets");
    execute(state, setZPass(true, false));
    check(AgcDriver::Pm4::PredicationPasses(state), "samples in the last block must run draw-visible packets");
    counters[3] &= ~ready;
    expectFailure([&] { static_cast<void>(AgcDriver::Pm4::PredicationPasses(state)); }, "never written");
    std::fill(std::begin(counters), std::end(counters), 0u);
    for (std::size_t db = 0; db < 8; ++db) counters[db * 2] = counters[db * 2 + 1] = ready | (40u + db);
    execute(state, makePacket(0x46, {0x138, (0xffu << 11u) | (2u << 9u), 0}));
    check(!AgcDriver::Pm4::PredicationPasses(state), "Z-pass predication must read only the counter blocks PIXEL_PIPE_STAT_CONTROL enables");
    counters[15] += 5;
    check(AgcDriver::Pm4::PredicationPasses(state), "samples in the last enabled block must run draw-visible packets");
    counters[15] &= ~ready;
    expectFailure([&] { static_cast<void>(AgcDriver::Pm4::PredicationPasses(state)); }, "never written");
    std::fill(std::begin(counters), std::end(counters), 0u);
    counters[0] = counters[1] = counters[30] = counters[31] = ready | 60u;
    execute(state, makePacket(0x46, {0x138, (0x8001u << 11u) | (2u << 9u), 0}));
    check(!AgcDriver::Pm4::PredicationPasses(state), "Z-pass predication must skip the unwritten blocks between enabled ones");
    counters[3] = ready | 9u;
    check(!AgcDriver::Pm4::PredicationPasses(state), "samples in a disabled block must not count");
    counters[31] += 7;
    check(AgcDriver::Pm4::PredicationPasses(state), "samples in the highest enabled block must run draw-visible packets");
    counters[30] &= ~ready;
    expectFailure([&] { static_cast<void>(AgcDriver::Pm4::PredicationPasses(state)); }, "never written");
    execute(state, makePacket(0x46, {0x138, 2u << 9u, 0}));
    expectFailure([&] { static_cast<void>(AgcDriver::Pm4::PredicationPasses(state)); }, "no counter block enabled");
    execute(state, makePacket(0x46, {0x138, (AgcDriver::AllSampleDumpBlocks << 11u) | (2u << 9u), 0}));
    execute(state, setPredication(0, false, nullptr));
    expectFailure([&] { AgcDriver::Pm4::Validate(setPredication(2, true, &flag[0]), 0); }, "primitive-count predication");
    expectFailure([&] { AgcDriver::Pm4::Validate(setPredication(5, true, &flag[0]), 0); }, "invalid predication operation");
    expectFailure([&] { AgcDriver::Pm4::Validate(setPredication(3, true, &flag[0]), 0x20); }, "compute queue");
    expectFailure([&] { AgcDriver::Pm4::Validate(setPredication(3, true, nullptr), 0); }, "unaligned predication address");
    expectFailure([&] { AgcDriver::Pm4::Validate(setPredication(3, true, reinterpret_cast<const std::uint8_t*>(&flag[0]) + 8), 0); }, "unaligned predication address");
    auto continued = setPredication(3, true, &flag[0]);
    continued[1] |= 1u << 31u;
    expectFailure([&] { AgcDriver::Pm4::Validate(continued, 0); }, "SET_PREDICATION bits");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x20, {3u << 16u, low(&flag[0]), high(&flag[0])}, 1), 0); }, "header flags");

    AgcDriver::Pm4::Validate(makePacket(0x2d, {3, 2}, 1), 0);
    AgcDriver::Pm4::Validate(makePacket(0x46, {0x410}, 1), 0);
    const auto call = makePacket(0x3f, {0x1000, 0, 0x0f200010}, 1);
    AgcDriver::Pm4::Validate(call, 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x3f, {0x1000, 0, 0x0f200010}), 0); }, "nested command buffers");
    expectFailure([&] { AgcDriver::Pm4::Execute(call, state); }, "nested command buffers");
}

void testDriverSubmission() {
    std::array<std::uint32_t, 2> source{0x10, 73};
    std::array<std::uint32_t, 1> destination{};
    std::vector<std::uint32_t> commands;
    for (const auto& packet : {
        makePacket(0x9f, {low(source.data()), high(source.data()), 0x80000000, 1}),
        makePacket(0x81, {0, 83}),
        makePacket(0x42, {0}),
        makePacket(0x46, {0x410}),
        makePacket(0x46, {0x407}),
        makePacket(0x46, {0x40f}),
        makePacket(0x46, {0x16}),
        makePacket(0x46, {0x731}),
        makePacket(0x46, {0x2a}),
        makePacket(0x46, {0x72c}),
        makePacket(0x46, {0x2e}),
        makePacket(0x46, {0x01}),
        makePacket(0x46, {0x20}),
        makePacket(0x58, {0x02007fc0, 0, 0, 0, 0, 10, 0x200}),
        makePacket(0x58, {0x00800000, 0xffffffff, 0, 0, 0, 10}),
        makePacket(0x83, {0, 1, low(destination.data()), high(destination.data())})
    }) commands.insert(commands.end(), packet.begin(), packet.end());
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "PM4 submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(destination[0] == 83, "worker did not execute PM4 memory operations");
    auto rejectedCommands = commands;
    const auto unsupportedEvent = makePacket(0x46, {0x0d});
    rejectedCommands.insert(rejectedCommands.end(), unsupportedEvent.begin(), unsupportedEvent.end());
    Packet rejectedPacket{rejectedCommands.data(), static_cast<std::uint32_t>(rejectedCommands.size()), 0, {}};
    destination[0] = 0;
    expectFailure([&] { sceAgcDriverSubmitDcb(&rejectedPacket); }, "EVENT_WRITE at DWORD");
    AgcDriverWaitIdle_nid_postfix();
    check(destination[0] == 0, "rejected event submission executed a prefix");
    destination[0] = 0;
    const auto emptyDraw = makePacket(0x2d, {0, 2});
    commands.insert(commands.end(), emptyDraw.begin(), emptyDraw.end());
    packet = Packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "auto draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(destination[0] == 83, "empty auto draw prevented command execution");
    destination[0] = 0;
    const auto draw = makePacket(0x2d, {3, 3});
    commands.insert(commands.end(), draw.begin(), draw.end());
    packet = Packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    expectFailure([&] { sceAgcDriverSubmitDcb(&packet); }, "DRAW_INDEX_AUTO at DWORD");
    AgcDriverWaitIdle_nid_postfix();
    check(destination[0] == 0, "rejected submission executed a prefix");
}

std::vector<std::uint32_t> joinPackets(std::initializer_list<std::vector<std::uint32_t>> packets) {
    std::vector<std::uint32_t> words;
    for (const auto& packet : packets) words.insert(words.end(), packet.begin(), packet.end());
    return words;
}

std::vector<std::uint32_t> writeWord(std::uint32_t& target, std::uint32_t value) {
    return makePacket(0x37, {0x00100200, low(&target), high(&target), value});
}

std::vector<std::uint32_t> conditional(const std::uint32_t& condition, std::uint32_t words, std::uint32_t control = 0) {
    return makePacket(0x22, {low(&condition), high(&condition), control, words});
}

std::vector<std::uint32_t> indirectBuffer(const std::vector<std::uint32_t>& target, bool chain = false) {
    return makePacket(0x3f, {low(target.data()), high(target.data()), static_cast<std::uint32_t>(target.size()) | (chain ? 1u << 20u : 0u)});
}

void submitWords(std::vector<std::uint32_t>& words, std::uint32_t queue = 0) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check((queue == 0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(queue, &packet)) == 0, "conditional submission failed");
}

void testRegisterListsReadAtSubmission() {
    alignas(8) static std::uint32_t gate = 0;
    static std::uint32_t done = 0;
    static std::array<std::uint32_t, 2> registers{0x10, 74};
    auto words = joinPackets({
        makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}),
        makePacket(0x9f, {low(registers.data()), high(registers.data()), 0x80000000, 1}),
        writeWord(done, 1)});
    submitWords(words);
    registers[0] = 0x3a888889;
    std::atomic_ref<std::uint32_t>(gate).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "register list rewritten after submission was read by the worker");
}

void testRegisterListReplace() {
    AgcDriver::DriverDetail::RegisterLists lists;
    for (std::size_t i = 0; i < 6; ++i) lists.append(i * 10, {static_cast<std::uint32_t>(i)});
    AgcDriver::DriverDetail::RegisterLists inner;
    inner.append(2, {100});
    inner.append(9, {101});
    lists.replace(20, 40, 5, std::move(inner));
    check(lists.size() == 6, "replacing a segment's register lists kept a list inside the segment or lost one outside it");
    check(lists.at(0)[0] == 0 && lists.at(10)[0] == 1, "replacing a segment's register lists moved a list before the segment");
    check(lists.at(22)[0] == 100 && lists.at(29)[0] == 101, "the replacement's register lists are not at their cursors inside the segment");
    check(lists.at(45)[0] == 4 && lists.at(55)[0] == 5, "a register list after a replaced segment did not move with its packet");
    check(lists.find(20) == nullptr && lists.find(30) == nullptr && lists.find(40) == nullptr && lists.find(50) == nullptr, "a register list stayed at a cursor the replaced segment or the shift left");
    AgcDriver::DriverDetail::RegisterLists none;
    lists.replace(22, 30, -8, std::move(none));
    check(lists.size() == 4 && lists.at(37)[0] == 4 && lists.at(47)[0] == 5, "a shrinking segment did not move the later register lists back");
}

void testRegisterListLookup() {
    AgcDriver::DriverDetail::RegisterLists lists;
    for (std::size_t i = 0; i < 100; ++i) lists.append(i * 5 + 3, {static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(i * 2)});
    check(lists.size() == 100, "register lists lost entries");
    for (std::size_t i = 0; i < 100; ++i) {
        const auto& pairs = lists.at(i * 5 + 3);
        check(pairs.size() == 2 && pairs[0] == i && pairs[1] == i * 2, "register list lookup returned another packet's list");
    }
    for (const std::size_t missing : {std::size_t{0}, std::size_t{4}, std::size_t{499}, std::size_t{503}, std::size_t{100000}}) {
        bool thrown = false;
        try {
            lists.at(missing);
        } catch (const std::out_of_range&) {
            thrown = true;
        }
        check(thrown, "a register list lookup of a cursor without a list did not throw");
    }
    lists.clear();
    check(lists.size() == 0, "clearing register lists kept entries");
    bool cleared = false;
    try {
        lists.at(3);
    } catch (const std::out_of_range&) {
        cleared = true;
    }
    check(cleared, "cleared register lists still answered a lookup");
}

void testManyRegisterListsReadAtSubmission() {
    alignas(8) static std::uint32_t gate = 0;
    static std::uint32_t done = 0;
    constexpr std::size_t count = 40;
    static std::array<std::array<std::uint32_t, 4>, count> lists;
    gate = 0;
    done = 0;
    std::vector<std::vector<std::uint32_t>> parts{makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19})};
    for (std::size_t i = 0; i < count; ++i) {
        lists[i] = {0x10 + static_cast<std::uint32_t>(i), 100 + static_cast<std::uint32_t>(i), 0x200 + static_cast<std::uint32_t>(i), 7};
        parts.push_back(makePacket(i % 3 == 0 ? 0x9f : (i % 3 == 1 ? 0x63 : 0x64), {low(lists[i].data()), high(lists[i].data()), 0x80000000, 2}));
        parts.push_back(makePacket(0x69, {0x11, 50, 51}));
    }
    parts.push_back(writeWord(done, 1));
    std::vector<std::uint32_t> words;
    for (const auto& part : parts) words.insert(words.end(), part.begin(), part.end());
    submitWords(words);
    for (auto& list : lists) list = {0x3a888889u, 0x3a888889u, 0x3a888889u, 0x3a888889u};
    std::atomic_ref<std::uint32_t>(gate).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "register lists of a long submission were not read at submission");
}

void testInvalidRegisterListEntries() {
    std::array<std::uint32_t, 6> pairs{0x038f038fu, 0xc8e9037eu, 0x10, 41, 0x11, 42};
    const auto packet = makePacket(0x9f, {low(pairs.data()), high(pairs.data()), 0x80000000, 3});
    check(!AgcDriver::Pm4::IndirectRegistersValid(pairs), "an offset dword with bits 16-27 set was taken as a register offset");
    check(!AgcDriver::Pm4::IndirectRegistersValid(std::array<std::uint32_t, 2>{0xffffffffu, 0}), "the sentinel was taken as a register offset");
    check(AgcDriver::Pm4::IndirectRegistersValid(std::array<std::uint32_t, 4>{0x10, 1, 0x70000011u, 2}), "a valid register list was rejected");
    AgcDriver::QueueState state;
    const auto initial = state.context;
    expectFailure([&] { AgcDriver::Pm4::ExecuteIndirectRegisters(packet, pairs, state); }, "extended register");
    check(state.context == initial, "a rejected register list partially changed state");
    AgcDriver::Pm4::ExecuteIndirectRegisters(packet, pairs, state, true);
    check(state.context.at(0x10) == 41 && state.context.at(0x11) == 42 && !state.context.contains(0x38f), "skipping an invalid entry lost the valid ones or wrote the invalid one");
}

void testPartlyUpdatedRegisterListSkipsOnlyItsInvalidEntries() {
#ifdef _WIN32
    check(_putenv_s("APS5_SKIP_INVALID_INDIRECT_REGISTERS", "1") == 0, "cannot enable skipping invalid register list entries");
#else
    check(setenv("APS5_SKIP_INVALID_INDIRECT_REGISTERS", "1", 1) == 0, "cannot enable skipping invalid register list entries");
#endif
    alignas(8) static std::uint32_t gate = 0;
    alignas(8) static std::uint32_t copied = 0;
    static std::array<std::uint32_t, 4> registers{0x038f038fu, 5, 0x11, 9};
    auto words = joinPackets({
        makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}),
        makePacket(0x9f, {low(registers.data()), high(registers.data()), 0x80000000, 2}),
        makePacket(0x40, {0x100, 0xa010, 0, low(&copied), high(&copied)})});
    submitWords(words);
    registers = {0x10, 77, 0x03900390u, 6};
    std::atomic_ref<std::uint32_t>(gate).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(copied).load() == 77, "a register list partly updated before its packet ran lost the current valid entries");
}

void testRegisterListReadAgainAtExecution() {
    alignas(8) static std::uint32_t gate = 0;
    static std::uint32_t done = 0;
    static std::array<std::uint32_t, 2> registers{0x038f038fu, 74};
    auto words = joinPackets({
        makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}),
        makePacket(0x9f, {low(registers.data()), high(registers.data()), 0x80000000, 1}),
        writeWord(done, 1)});
    submitWords(words);
    registers[0] = 0x10;
    std::atomic_ref<std::uint32_t>(gate).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "a register list invalid at submission and valid at execution was not read again");
}

void testIndexAttributesReadAtExecution() {
    alignas(8) static std::uint32_t gate = 0;
    static std::uint32_t done = 0;
    alignas(16) static std::array<std::uint32_t, 4> record{0, 0, 0, 4};
    gate = 0;
    done = 0;
    auto words = joinPackets({
        makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}),
        makePacket(0x91, {low(record.data()), high(record.data()), 0}),
        writeWord(done, 1)});
    submitWords(words);
    record = {0x1000, 0, 6, 0};
    std::atomic_ref<std::uint32_t>(gate).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "INDEX_ATTRIBUTES_INDIRECT did not read its record when the packet ran");
}

void testReleaseMemDataSelects() {
    alignas(8) static std::uint64_t target = 0;
    const auto release = [](std::uint32_t select) { return makePacket(0x49, {0x0030c514, select << 29u, low(&target), high(&target), 1, 0, 0}); };
    for (std::uint32_t select = 0; select <= 3; ++select) AgcDriver::Pm4::Validate(release(select), 0);
    expectFailure([&] { AgcDriver::Pm4::Validate(release(4), 0); }, "64-bit system counter (DATA_SEL 4)");
    expectFailure([&] { AgcDriver::Pm4::Validate(release(5), 0); }, "GDS RELEASE_MEM data");
    for (const auto select : {6u, 7u}) expectFailure([&] { AgcDriver::Pm4::Validate(release(select), 0); }, "reserved RELEASE_MEM DATA_SEL");
}

void testGcnReleaseMemSystemCounter() {
    alignas(8) static std::uint64_t target = 0;
    const auto release = makePacket(0x49, {0x0030c514, 4u << 29u, low(&target), high(&target), 1, 0, 0});
    const auto ticks = [](std::chrono::steady_clock::duration elapsed) { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) * 4u / 5u; };
    AgcDriver::QueueState state;
    ShaderRecompiler::SetGcnGuestShaders(true);
    const auto firstStart = std::chrono::steady_clock::now();
    execute(state, release);
    const auto firstEnd = std::chrono::steady_clock::now();
    const auto first = target;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto secondStart = std::chrono::steady_clock::now();
    execute(state, release);
    const auto secondEnd = std::chrono::steady_clock::now();
    const auto second = target;
    const auto label = AgcDriver::Pm4::DecodeLabelWrite(release);
    const auto stores = AgcDriver::Pm4::DecodeStores(release);
    ShaderRecompiler::SetGcnGuestShaders(false);
    check(first >= ticks(firstStart - mainStart) && first <= ticks(firstEnd - mainStart) + 60ull * 800000000ull, "the GCN DATA_SEL 4 counter did not start within 60 s before main");
    check(second - first + 1 >= ticks(secondStart - firstEnd) && second - first <= ticks(secondEnd - firstStart) + 1, "the GCN DATA_SEL 4 counter does not advance at 800 MHz");
    check(label.has_value() && label->Bytes().size() == 8, "a GCN DATA_SEL 4 RELEASE_MEM did not resolve as an 8-byte label");
    check(stores.size() == 1 && stores[0].value == AgcDriver::Pm4::PacketStore::Value::RunTime && stores[0].bytes == 8, "a GCN DATA_SEL 4 RELEASE_MEM did not decode as an 8-byte run-time store");
}

void testNopWithUnwrittenPayload() {
    alignas(8) static std::uint32_t target = 0;
    for (const auto queue : {0u, 0x20u}) {
        target = 0;
        auto words = joinPackets({makePacket(0x10, {0x68755220u, 0x64202c65u}), writeWord(target, 1), makePacket(0x10, {0x6875ffffu})});
        submitWords(words, queue);
        AgcDriverWaitIdle_nid_postfix();
        check(std::atomic_ref<std::uint32_t>(target).load() == 1, "a submission did not run past a NOP that holds text in its payload");
    }
}

void testGcnCalledBufferPacketForms() {
    alignas(8) static std::uint32_t target = 0;
    const auto marker = [](std::uint32_t value) { return makePacket(0x10, {value, 0, 0, 0, 0}); };
    const auto release = [](std::uint32_t flags, std::uint32_t event = 0x0000062fu, std::uint32_t interrupt = 3u) { return makePacket(0x49, {event, (1u << 29u) | (interrupt << 24u), low(&target), high(&target), 0x150, 0}, flags); };
    const auto acquire = [](std::uint32_t control) { return makePacket(0x58, {control, 0, 0, 0, 0, 10}); };
    AgcDriver::Pm4::Validate(marker(0x68754000u), 0x20);
    expectFailure([&] { AgcDriver::Pm4::Validate(release(0), 0x20); }, "invalid packet size");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x49, {0x0000062f, 1u << 29u, low(&target), high(&target), 1, 0, 0}, 2u), 0x20); }, "PM4 header flags 0x2 are not implemented");
    expectFailure([&] { AgcDriver::Pm4::Validate(acquire(0x00c58000u), 0x20); }, "unsupported ACQUIRE_MEM control flags");
    struct GcnGuest {
        GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(true); }
        ~GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(false); }
    } gcn;
    for (const auto queue : {0u, 0x20u}) AgcDriver::Pm4::Validate(marker(0x68754000u), queue);
    for (const auto flip : {0x68750777u, 0x68750778u}) expectFailure([&] { AgcDriver::Pm4::Validate(marker(flip), 0x20); }, "legacy flip markers are not implemented");
    std::vector<std::uint32_t> reservation(64, 0);
    reservation[0] = 0xc03e1000u;
    reservation[1] = 0x68754000u;
    expectFailure([&] { AgcDriver::Pm4::Validate(reservation, 0x20); }, "a GCN flip reservation in a command buffer is not implemented");
    AgcDriver::Pm4::Validate(release(0), 0);
    AgcDriver::Pm4::Validate(release(2u), 0x20);
    AgcDriver::Pm4::Validate(makePacket(0x49, {0x0000062f, 1u << 29u, low(&target), high(&target), 1, 0, 0}, 2u), 0x20);
    expectFailure([&] { AgcDriver::Pm4::Validate(release(2u), 0); }, "PM4 header flags 0x2 are not implemented");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x49, {0x0000062f, 1u << 29u, low(&target), high(&target), 1}), 0x20); }, "invalid packet size");
    expectFailure([&] { AgcDriver::Pm4::Validate(release(2u, 0x0002062fu), 0x20); }, "GCN RELEASE_MEM event control bits beyond the event type and index are not implemented");
    for (const auto interrupt : {1u, 2u}) expectFailure([&] { AgcDriver::Pm4::Validate(release(2u, 0x0000062fu, interrupt), 0x20); }, "an interrupting GCN RELEASE_MEM has no interrupt context dword");
    AgcDriver::Pm4::Validate(release(2u, 0x0000062fu, 0), 0x20);
    for (const auto queue : {0u, 0x20u}) AgcDriver::Pm4::Validate(acquire(0x00c58000u), queue);
    expectFailure([&] { AgcDriver::Pm4::Validate(acquire(0x00020000u), 0x20); }, "unsupported ACQUIRE_MEM control flags");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x58, {0x00010000u, 0, 0, 0, 0, 10, 0}), 0x20); }, "unsupported ACQUIRE_MEM control flags");
    AgcDriver::QueueState state;
    target = 0;
    execute(state, release(0));
    check(target == 0x150, "a 7-dword GCN RELEASE_MEM did not write its data");
    const auto label = AgcDriver::Pm4::DecodeLabelWrite(release(0));
    check(label.has_value() && label->address == reinterpret_cast<std::uintptr_t>(&target) && label->Bytes().size() == 4, "a 7-dword GCN RELEASE_MEM did not resolve as a 4-byte label");
    target = 0;
    const auto called = joinPackets({marker(0x68754000u), acquire(0x00c58000u), release(2u)});
    auto words = indirectBuffer(called);
    submitWords(words, 0x20);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(target).load() == 0x150, "a called buffer with the GCN packet forms did not run on a compute queue");
}

void testGcnIndirectDrawLocations() {
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x50, 0, 2}), 0); }, "invalid indirect draw register location");
    struct GcnGuest {
        GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(true); }
        ~GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(false); }
    } gcn;
    for (const auto base : {0x4cu, 0xccu, 0x14cu}) {
        AgcDriver::Pm4::Validate(makePacket(0x24, {0, base, base + 15u, 2}), 0);
        AgcDriver::Pm4::Validate(makePacket(0x25, {0, base + 4u, 0, 0}), 0);
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, base + 16u, 0, 2}), 0); }, "invalid indirect draw register location");
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0, base - 1u, 2}), 0); }, "invalid indirect draw register location");
    }
    AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x8d, 0x10c, 2}), 0);
    expectFailure([] { AgcDriver::Pm4::Validate(makePacket(0x24, {0, 0x0c, 0, 2}), 0); }, "invalid indirect draw register location");
    AgcDriver::QueueState state;
    state.userConfig[0x24a] = 9;
    state.context[0x102] = 80;
    execute(state, makePacket(0x11, {1, 0x5d87fc40, 0x10}));
    const auto draw = AgcDriver::Pm4::ResolveDraw(makePacket(0x24, {0, 0x50, 0xd3, 2}), state);
    check(draw.firstVertex == 80 && draw.indirect.has_value() && draw.indirect->indxOffset == 80, "a PS4 indirect draw did not take its base vertex from VGT_INDX_OFFSET");
    check(draw.indirect.has_value() && draw.indirect->baseVertexLocation == 0x50 && draw.indirect->startInstanceLocation == 0xd3, "a GCN indirect draw did not keep its VS and ES user-data register locations");
}

void testGcnReachedBufferLowering() {
    alignas(8) static std::array<std::uint32_t, 6> labels{};
    const auto load = [](std::size_t index) { return std::atomic_ref<std::uint32_t>(labels[index]).load(); };
    const auto eop = [](std::uint32_t& label, std::uint32_t value, std::uint32_t interrupt, std::uint32_t flags = 0) {
        return makePacket(0x47, {0x00038514u, low(&label), (1u << 29u) | (interrupt << 24u) | high(&label), value, 0}, flags);
    };
    const auto eos = [](std::uint32_t& label, std::uint32_t value) { return makePacket(0x48, {0x0000062fu, low(&label), (2u << 29u) | high(&label), value}); };
    const auto release = [](std::uint32_t& label, std::uint32_t value) {
        return makePacket(0x49, {0x0001062fu, (1u << 29u) | (2u << 24u), low(&label), high(&label), value, 0}, 2u);
    };
    const auto surfaceSync = makePacket(0x43, {0x00c58000u, 0xffffffffu, 0, 10});
    const auto tagRead = makePacket(0x50, {0, 0, 0, 0xc08bu * 4u, 0, (1u << 27u) | (1u << 29u) | 4u});
    const auto quietRelease = makePacket(0x49, {0x0000062fu, 0, 0, 0, 0, 0});
    const auto eightWordRelease = makePacket(0x49, {0x0000062fu, 0, 0, 0, 0, 0, 0});
    check(AgcDriver::Pm4::GcnReleaseRunsAsWritten(quietRelease), "a seven-dword RELEASE_MEM without an interrupt did not run as written");
    check(!AgcDriver::Pm4::GcnReleaseRunsAsWritten(std::span(quietRelease).first(3)) && !AgcDriver::Pm4::GcnReleaseRunsAsWritten(eightWordRelease), "GcnReleaseRunsAsWritten answered for a packet that is not seven dwords");
    const auto called = joinPackets({eop(labels[0], 0x11, 0), eos(labels[1], 0x22), surfaceSync, tagRead, release(labels[2], 0x33), eop(labels[3], 0x44, 2)});
    auto refused = indirectBuffer(called);
    expectFailure([&] { submitWords(refused); }, "guest cache actions, GPU events and interrupt delivery are not implemented");
    AgcDriverWaitIdle_nid_postfix();
    check(load(0) == 0, "a rejected PS5 submission ran a called EVENT_WRITE_EOP");
    struct GcnGuest {
        GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(true); }
        ~GcnGuest() { ShaderRecompiler::SetGcnGuestShaders(false); }
    } gcn;
    for (const auto queue : {0u, 0x20u}) {
        labels.fill(0);
        auto words = indirectBuffer(called);
        submitWords(words, queue);
        AgcDriverWaitIdle_nid_postfix();
        check(load(0) == 0x11 && load(1) == 0x22 && load(2) == 0x33 && load(3) == 0x44, "the GCN packets of a called buffer did not run as GNM lowers them");
        labels.fill(0);
        const auto tail = release(labels[4], 0x55);
        const auto chained = joinPackets({eop(labels[0], 0x11, 0), indirectBuffer(tail, true), writeWord(labels[5], 0x66)});
        words = indirectBuffer(chained);
        submitWords(words, queue);
        AgcDriverWaitIdle_nid_postfix();
        check(load(0) == 0x11 && load(4) == 0x55 && load(5) == 0, "the GCN packets of a chained buffer did not run as GNM lowers them");
    }
    labels.fill(0);
    static std::vector<std::uint32_t> rewound;
    rewound = joinPackets({eop(labels[0], 0x11, 0), makePacket(0x59, {0}), writeWord(labels[5], 0x66)});
    auto words = indirectBuffer(rewound);
    submitWords(words);
    for (int wait = 0; wait < 200 && load(0) != 0x11; ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    check(load(0) == 0x11 && load(5) == 0, "a called buffer with a lowered packet did not stop at its REWIND");
    std::atomic_ref<std::uint32_t>(rewound[7]).store(0x80000000u);
    AgcDriverWaitIdle_nid_postfix();
    check(load(5) == 0x66, "the tail of a REWIND in a called buffer did not run once the title released it");
    labels.fill(0);
    static std::vector<std::uint32_t> rewritten;
    rewritten = joinPackets({eop(labels[0], 0x11, 0), writeWord(labels[5], 0x66)});
    const auto replacement = writeWord(labels[5], 0x77);
    auto rewrite = makePacket(0x37, {0x00100200u, low(&rewritten[6]), high(&rewritten[6])});
    rewrite.insert(rewrite.end(), replacement.begin(), replacement.end());
    rewrite[0] += static_cast<std::uint32_t>(replacement.size()) << 16u;
    words = joinPackets({rewrite, indirectBuffer(rewritten)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(load(0) == 0x11 && load(5) == 0x77, "a called buffer with a lowered packet ran as copied after a packet before it rewrote it");
    labels.fill(0);
    static std::vector<std::uint32_t> inner;
    static std::vector<std::uint32_t> outer;
    inner = writeWord(labels[3], 0x33);
    outer = joinPackets({eop(labels[0], 0x11, 0), eos(labels[1], 0x22), indirectBuffer(inner), writeWord(labels[5], 0x66)});
    words = joinPackets({writeWord(inner[4], 0x55), indirectBuffer(outer)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(load(0) == 0x11 && load(1) == 0x22 && load(3) == 0x55 && load(5) == 0x66, "a buffer called by a buffer with lowered packets ran as copied after a packet before it rewrote it");
    labels.fill(0);
    const auto unlowered = joinPackets({makePacket(0x37, {0x00100200u, low(&labels[0]), high(&labels[0]), 0x12, 0x13}), writeWord(labels[2], 0x14)});
    auto rewriteOuter = makePacket(0x37, {0x00100200u, low(outer.data()), high(outer.data())});
    rewriteOuter.insert(rewriteOuter.end(), unlowered.begin(), unlowered.end());
    rewriteOuter[0] += static_cast<std::uint32_t>(unlowered.size()) << 16u;
    words = joinPackets({rewriteOuter, writeWord(inner[4], 0x99), indirectBuffer(outer)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(load(0) == 0x12 && load(1) == 0x13 && load(2) == 0x14 && load(3) == 0x99, "a called buffer with lowered packets and a call ran as copied after a packet before it rewrote it");
    check(load(5) == 0x66, "a reread of a called buffer kept the segment of the buffer it calls");
    labels.fill(0);
    static std::vector<std::uint32_t> leading;
    leading = joinPackets({indirectBuffer(inner), eop(labels[0], 0x11, 0)});
    words = joinPackets({writeWord(leading[8], 0x12), writeWord(inner[4], 0x55), indirectBuffer(leading)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(load(0) == 0x12 && load(3) == 0x55, "a called buffer that starts with a call was not reread before the buffer it calls");
    const auto predicatedTarget = eop(labels[0], 0x11, 0, 1u);
    auto predicated = indirectBuffer(predicatedTarget);
    expectFailure([&] { submitWords(predicated); }, "guest cache actions, GPU events and interrupt delivery are not implemented");
    const auto counterTarget = makePacket(0x84, {0});
    auto counter = indirectBuffer(counterTarget);
    expectFailure([&] { submitWords(counter); }, "separate CE/DE execution and counter synchronization are not implemented");
    AgcDriverWaitIdle_nid_postfix();
}

void testMemSemaphore() {
    alignas(8) static std::uint64_t semaphore = 0;
    alignas(8) static std::uint32_t marker = 0;
    const auto packet = [](std::uint32_t control) { return makePacket(0x39, {low(&semaphore), high(&semaphore), control}); };
    check(AgcDriver::Pm4::AccessesMemory(packet(0xc0100000u)[0]), "MEM_SEMAPHORE must synchronize guest memory");
    for (const auto queue : {0u, 0x20u}) {
        AgcDriver::Pm4::Validate(packet(0xc0100000u), queue);
        AgcDriver::Pm4::Validate(packet(0xe0000000u), queue);
    }
    expectFailure([&] { AgcDriver::Pm4::Validate(packet(0xe0010000u), 0); }, "mailbox");
    expectFailure([&] { AgcDriver::Pm4::Validate(packet(0xa0000000u), 0); }, "MEM_SEMAPHORE operation");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x39, {low(&semaphore), high(&semaphore), 0xc0100000u, 0}), 0); }, "packet size");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x39, {0, 0, 0xc0100000u}), 0); }, "MEM_SEMAPHORE address");
    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x39, {low(&semaphore) + 4, high(&semaphore), 0xc0100000u}), 0); }, "MEM_SEMAPHORE address");

    semaphore = 0x500000000ull;
    auto words = packet(0xc0100000u);
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint64_t>(semaphore).load() == 1, "a MEM_SEMAPHORE signal of type 1 did not write 1");

    semaphore = 5;
    words = packet(0xc0000000u);
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint64_t>(semaphore).load() == 6, "a MEM_SEMAPHORE signal of type 0 did not increment");

    constexpr std::uint64_t queueSignals = 2000, cpuSignals = 200000;
    semaphore = 0;
    std::vector<std::uint32_t> graphicsWords, computeWords;
    for (std::uint64_t index = 0; index < queueSignals; ++index) {
        const auto signal = packet(0xc0000000u);
        graphicsWords.insert(graphicsWords.end(), signal.begin(), signal.end());
        computeWords.insert(computeWords.end(), signal.begin(), signal.end());
    }
    std::thread cpu([] {
        for (std::uint64_t index = 0; index < cpuSignals; ++index) std::atomic_ref<std::uint64_t>(semaphore).fetch_add(1);
    });
    submitWords(graphicsWords);
    submitWords(computeWords, 0x20);
    cpu.join();
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint64_t>(semaphore).load() == 2 * queueSignals + cpuSignals, "competing MEM_SEMAPHORE signals of type 0 lost an increment");

    semaphore = 0;
    marker = 0;
    words = joinPackets({packet(0xe0000000u), makePacket(0x49, {0x0030c514, 0x20000000, low(&marker), high(&marker), 1, 0, 0})});
    submitWords(words);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(std::atomic_ref<std::uint32_t>(marker).load() == 0, "a MEM_SEMAPHORE wait passed a zero semaphore");
    std::atomic_ref<std::uint64_t>(semaphore).store(2);
    for (int waited = 0; waited < 2000 && std::atomic_ref<std::uint32_t>(marker).load() == 0; ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(marker).load() == 1, "work after a signalled MEM_SEMAPHORE wait never ran");
    check(std::atomic_ref<std::uint64_t>(semaphore).load() == 1, "a MEM_SEMAPHORE wait did not take one from the semaphore");
}

void testSuspendPointWritesQueuedLabels() {
    alignas(8) static std::uint32_t gate = 0, marker = 0;
    gate = 0;
    marker = 0;
    auto words = joinPackets({makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x190}),
                              makePacket(0x49, {0x0030c514, 0x20000000, low(&marker), high(&marker), 1, 0, 0})});
    submitWords(words);
    AgcDriverSuspendPoint_nid_postfix();
    std::atomic_ref<std::uint32_t>(gate).store(1);
    for (int waited = 0; waited < 2000 && std::atomic_ref<std::uint32_t>(marker).load() == 0; ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(std::atomic_ref<std::uint32_t>(marker).load() == 1, "a label queued before a suspend point was never written");
    AgcDriverWaitIdle_nid_postfix();
}

void testConditionalSubmission() {
    alignas(8) static std::uint32_t zero = 0, one = 1, condition = 0;
    static std::array<std::uint32_t, 16> results{};
    results.fill(0);
    const auto run = [](std::vector<std::uint32_t> words, std::uint32_t queue = 0) {
        submitWords(words, queue);
        AgcDriverWaitIdle_nid_postfix();
    };
    run(joinPackets({conditional(one, 5), writeWord(results[0], 11), writeWord(results[1], 12)}));
    check(results[0] == 11 && results[1] == 12, "COND_EXEC skipped a range whose condition is set");
    run(joinPackets({conditional(zero, 6), {0x80000000u}, writeWord(results[0], 21), writeWord(results[1], 22)}));
    check(results[0] == 11 && results[1] == 22, "COND_EXEC did not skip exactly its range when the condition is zero");
    run(joinPackets({conditional(zero, 0), writeWord(results[2], 23)}));
    check(results[2] == 23, "an empty COND_EXEC range skipped the next packet");
    alignas(4) static std::uint32_t never = 0;
    never = 0;
    auto skippedWait = joinPackets({conditional(zero, 9), makePacket(0x3c, {0x13, low(&never), high(&never), 1, 0xffffffffu, 0x190}), makePacket(0x10, {0}, 0x30), writeWord(results[14], 24)});
    submitWords(skippedWait);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(results[14]).load() != 24 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool skipped = std::atomic_ref<std::uint32_t>(results[14]).load() == 24;
    std::atomic_ref<std::uint32_t>(never).store(1);
    AgcDriverWaitIdle_nid_postfix();
    check(skipped, "a WAIT_REG_MEM inside a skipped COND_EXEC range was executed");

    condition = 1;
    run(joinPackets({writeWord(condition, 0), conditional(condition, 5), writeWord(results[0], 31), writeWord(results[1], 32)}));
    check(condition == 0 && results[0] == 11 && results[1] == 32, "COND_EXEC read its condition before an earlier packet of its queue stored it");
    run(joinPackets({writeWord(condition, 9), conditional(condition, 5), writeWord(results[0], 41)}));
    check(results[0] == 41, "COND_EXEC skipped a range whose condition an earlier packet of its queue set");
    condition = 0;
    run(joinPackets({conditional(condition, 5, 3u << 25u), writeWord(results[3], 42), writeWord(condition, 1), conditional(condition, 5, 1u << 25u), writeWord(results[4], 43)}), 0x20);
    check(results[3] == 0 && results[4] == 43, "compute queue COND_EXEC with a cache policy evaluated wrong");

    run(joinPackets({conditional(one, 10), conditional(zero, 10), writeWord(results[5], 51), writeWord(results[6], 52), writeWord(results[7], 53)}));
    check(results[5] == 0 && results[6] == 0 && results[7] == 53, "a nested COND_EXEC range reaching past the outer range was not skipped exactly");
    run(joinPackets({conditional(zero, 10), conditional(one, 10), writeWord(results[5], 54), writeWord(results[6], 55), writeWord(results[7], 56)}));
    check(results[5] == 0 && results[6] == 55 && results[7] == 56, "a skipped COND_EXEC range did not skip the COND_EXEC inside it");

    static std::vector<std::uint32_t> target;
    target = joinPackets({writeWord(results[8], 61), conditional(zero, 5), writeWord(results[9], 62), writeWord(results[10], 63)});
    run(joinPackets({conditional(zero, 4), indirectBuffer(target), writeWord(results[11], 64)}));
    check(results[8] == 0 && results[10] == 0 && results[11] == 64, "COND_EXEC over an INDIRECT_BUFFER did not skip the whole buffer");
    run(joinPackets({conditional(one, 4), indirectBuffer(target), writeWord(results[11], 65)}));
    check(results[8] == 61 && results[9] == 0 && results[10] == 63 && results[11] == 65, "COND_EXEC over an INDIRECT_BUFFER or inside one evaluated wrong");

    const auto rejected = [](std::vector<std::uint32_t> words, const char* text) {
        results[12] = 0;
        expectFailure([&] { submitWords(words); }, text);
        AgcDriverWaitIdle_nid_postfix();
        check(results[12] == 0, "a rejected conditional submission executed a prefix");
    };
    const auto sentinel = writeWord(results[12], 1);
    rejected(joinPackets({sentinel, conditional(one, 3), writeWord(results[13], 1)}), "ends inside a packet");
    rejected(joinPackets({sentinel, conditional(one, 6), writeWord(results[13], 1)}), "exceeds its command buffer");
    rejected(joinPackets({sentinel, conditional(one, 6), {0xc004105cu, 7, 0, 1, 0, 0}}), "a flip inside a conditional execution range");
    rejected(joinPackets({sentinel, conditional(one, 2), makePacket(0x59, {0x80000000u})}), "REWIND inside a conditional execution range");
    rejected(joinPackets({sentinel, conditional(one, 4), indirectBuffer(target, true)}), "chained INDIRECT_BUFFER");
    rejected(joinPackets({sentinel, conditional(one, 2), {0x40000000u, 0}}), "whole packets");
    rejected(joinPackets({sentinel, makePacket(0x22, {low(&one), high(&one), 0, 0x4005}), writeWord(results[13], 1)}), "reserved count bits");
    static std::vector<std::uint32_t> unaligned, overlong;
    unaligned = joinPackets({conditional(one, 3), writeWord(results[13], 1)});
    overlong = joinPackets({conditional(one, 10), writeWord(results[13], 1)});
    rejected(joinPackets({sentinel, indirectBuffer(unaligned)}), "ends inside a packet");
    rejected(joinPackets({sentinel, indirectBuffer(overlong), writeWord(results[13], 1)}), "exceeds its command buffer");
    check(results[13] == 0, "a rejected conditional submission executed a guarded packet");
}

void testRewindPayloadBits() {
    for (const auto payload : {0x00000000u, 0x80000000u, 0x01000000u, 0x81000000u}) AgcDriver::Pm4::Validate(makePacket(0x59, {payload}), 0);
    for (const auto payload : {0x82000000u, 0x80000001u, 0x00800000u}) expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x59, {payload}), 0); }, "unsupported REWIND payload bits");
}

void testNopPadSubmission() {
    alignas(8) static std::uint32_t zero = 0;
    static std::array<std::uint32_t, 3> results{};
    results.fill(0);
    auto words = joinPackets({{0xffff1000u, 0xc0027904u, 0x342u, 0xce200000u, 0u, 0xc0017904u, 0x342u, 0xcea00000u}, writeWord(results[0], 81), {0xffff1000u}});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[0] == 81, "a one-dword NOP stopped the packets after it");
    words = joinPackets({conditional(zero, 6), {0xffff1000u}, writeWord(results[1], 82), writeWord(results[2], 83)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[1] == 0 && results[2] == 83, "COND_EXEC did not count a one-dword NOP as one dword");
}

std::vector<std::uint32_t> branch(std::uint32_t mode, std::uint32_t function, const std::vector<std::uint32_t>* first, const std::vector<std::uint32_t>* second) {
    const auto address = [](const std::vector<std::uint32_t>* target) { return target ? reinterpret_cast<std::uintptr_t>(target->data()) : std::uintptr_t{0}; };
    const auto size = [](const std::vector<std::uint32_t>* target) { return target ? static_cast<std::uint32_t>(target->size()) : 0u; };
    return makePacket(0x3f, {mode | (function << 8u), 0, 0, 0, 0, 0, 0, static_cast<std::uint32_t>(address(first)), static_cast<std::uint32_t>(address(first) >> 32u), size(first), static_cast<std::uint32_t>(address(second)), static_cast<std::uint32_t>(address(second) >> 32u), size(second)});
}

void testBranchSubmission() {
    static std::array<std::uint32_t, 4> results{};
    static std::vector<std::uint32_t> first, second;
    results.fill(0);
    first = joinPackets({writeWord(results[0], 71)});
    second = joinPackets({writeWord(results[1], 72)});
    auto words = joinPackets({branch(1, 0, &first, nullptr), writeWord(results[2], 73)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[0] == 71 && results[1] == 0, "an always-taken if-then COND_INDIRECT_BUFFER did not run its buffer");
    check(results[2] == 0, "the packet after a taken COND_INDIRECT_BUFFER ran: the branch returned like a call");
    results.fill(0);
    words = joinPackets({branch(2, 0, &first, &second), writeWord(results[2], 74)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[0] == 71 && results[1] == 0 && results[2] == 0, "an always-taken if-then-else COND_INDIRECT_BUFFER ran the wrong buffer or returned from it");
    static std::vector<std::uint32_t> wrapper;
    results.fill(0);
    wrapper = joinPackets({branch(1, 0, &first, nullptr), writeWord(results[1], 76)});
    words = joinPackets({indirectBuffer(wrapper), writeWord(results[2], 77)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[0] == 71 && results[1] == 0 && results[2] == 77, "a COND_INDIRECT_BUFFER in a called buffer did not replace the rest of that buffer and return to its caller");
    results.fill(0);
    words = joinPackets({branch(1, 0, nullptr, nullptr), writeWord(results[2], 75)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[2] == 75, "an empty COND_INDIRECT_BUFFER skipped the next packet");
    for (const auto& [mode, function, text] : {std::tuple{1u, 3u, "with a comparison"}, std::tuple{0u, 0u, "invalid COND_INDIRECT_BUFFER mode"}}) {
        results.fill(0);
        words = joinPackets({writeWord(results[3], 1), branch(mode, function, &first, nullptr)});
        expectFailure([&] { submitWords(words); }, text);
        AgcDriverWaitIdle_nid_postfix();
        check(results[0] == 0 && results[3] == 0, "a rejected COND_INDIRECT_BUFFER submission executed a packet");
    }
}

void testPredicatedSubmission() {
    alignas(16) std::uint64_t flag[2] = {0, 0};
    alignas(16) std::array<std::uint32_t, 4> written{};
    alignas(16) std::array<std::uint32_t, 1> nestedWritten{};
    const auto nested = makePacket(0x37, {0x100, low(nestedWritten.data()), high(nestedWritten.data()), 3});
    const auto call = makePacket(0x3f, {low(nested.data()), high(nested.data()), 0x0f200000u | static_cast<std::uint32_t>(nested.size())}, 1);
    const auto submit = [](std::vector<std::uint32_t>& commands) {
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, "predicated submission failed");
        AgcDriverWaitIdle_nid_postfix();
    };
    std::vector<std::uint32_t> commands;
    for (const auto& packet : {
        makePacket(0x20, {0x31100, low(&flag[0]), high(&flag[0])}),
        makePacket(0x37, {0x100, low(&written[0]), high(&written[0]), 7}, 1),
        call,
        makePacket(0x20, {0, 0, 0}),
        makePacket(0x37, {0x100, low(&written[1]), high(&written[1]), 9}, 1)
    }) commands.insert(commands.end(), packet.begin(), packet.end());
    submit(commands);
    check(written[0] == 0, "packet with a false predicate was executed");
    check(nestedWritten[0] == 0, "command buffer with a false predicate was executed");
    check(written[1] == 9, "cleared predication skipped a packet");
    flag[0] = 1;
    commands.clear();
    for (const auto& packet : {
        makePacket(0x20, {0x31100, low(&flag[0]), high(&flag[0])}),
        makePacket(0x37, {0x100, low(&written[2]), high(&written[2]), 5}, 1),
        call,
        makePacket(0x20, {0x31000, low(&flag[0]), high(&flag[0])}),
        makePacket(0x37, {0x100, low(&written[3]), high(&written[3]), 6}, 1),
        makePacket(0x20, {0, 0, 0})
    }) commands.insert(commands.end(), packet.begin(), packet.end());
    submit(commands);
    check(written[2] == 5, "packet with a true predicate was skipped");
    check(nestedWritten[0] == 3, "command buffer with a true predicate was skipped");
    check(written[3] == 0, "draw-not-visible packet ran with a set value");
    auto chain = makePacket(0x3f, {low(nested.data()), high(nested.data()), 0x0f300000u | static_cast<std::uint32_t>(nested.size())}, 1);
    Packet chained{chain.data(), static_cast<std::uint32_t>(chain.size()), 0, {}};
    expectFailure([&] { sceAgcDriverSubmitDcb(&chained); }, "predicated command buffer chains");
    AgcDriverWaitIdle_nid_postfix();
}

void testPredicatedNopIgnoresPredicate() {
    constexpr std::uint32_t zPass = 1u << 16u;
    alignas(16) std::array<std::uint64_t, 2 * AgcDriver::Pm4::SampleDumpBlocks> counters{};
    alignas(16) std::uint32_t written = 0;
    std::vector<std::uint32_t> commands;
    for (const auto& packet : {
        makePacket(0x46, {0x138, 0x400, 0}),
        makePacket(0x20, {zPass | 0x100u, low(counters.data()), high(counters.data())}),
        makePacket(0x10, {0}, 1),
        makePacket(0x20, {0, 0, 0}),
        makePacket(0x46, {0x138, 0x400 | (0xffffu << 11u), 0}),
        makePacket(0x37, {0x100, low(&written), high(&written), 7})
    }) commands.insert(commands.end(), packet.begin(), packet.end());
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "predicated NOP submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(written == 7, "a predicated NOP stopped the packets that follow it");
}

std::vector<std::uint32_t> condWrite(std::uint32_t control, const std::uint32_t& poll, std::uint32_t reference, std::uint32_t mask, std::uint32_t& target, std::uint32_t value) {
    return makePacket(0x45, {control, low(&poll), high(&poll), reference, mask, low(&target), high(&target), value});
}

void testConditionalWrite() {
    AgcDriver::QueueState state;
    alignas(4) std::uint32_t poll = 0x1234u;
    alignas(4) std::uint32_t target = 0;
    const auto valid = condWrite(0x113, poll, 0x34, 0xff, target, 7);
    check(AgcDriver::Pm4::Name(valid[0]) == "COND_WRITE" && valid[0] == 0xc0074500u, "COND_WRITE header or name mismatch");
    check(AgcDriver::Pm4::UnsupportedReason(valid[0]).empty() && AgcDriver::Pm4::AccessesMemory(valid[0]), "COND_WRITE is rejected or does not synchronize guest memory");

    const std::array<std::pair<std::uint32_t, bool>, 7> functions{{{0, true}, {1, false}, {2, true}, {3, true}, {4, false}, {5, true}, {6, false}}};
    for (const auto& [function, writes] : functions) {
        target = 0;
        execute(state, condWrite(0x110 | function, poll, 0x34, 0xff, target, 9));
        check(target == (writes ? 9u : 0u), "COND_WRITE compared the masked poll value incorrectly");
    }
    target = 0;
    execute(state, condWrite(0x111, poll, 0x35, 0xff, target, 10));
    check(target == 10, "COND_WRITE less-than did not write");
    target = 0;
    execute(state, condWrite(0x116, poll, 0x1233, 0xffffffffu, target, 11));
    check(target == 11, "COND_WRITE greater-than with a full mask did not write");

    expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x45, {0x113, low(&poll), high(&poll), 0, 0, low(&target), high(&target)}), 0); }, "packet size");
    expectFailure([&] { AgcDriver::Pm4::Validate(condWrite(0x2000113, poll, 0, 0, target, 0), 0); }, "reserved");
    expectFailure([&] { AgcDriver::Pm4::Validate(condWrite(0x103, poll, 0, 0, target, 0), 0); }, "register-space");
    expectFailure([&] { AgcDriver::Pm4::Validate(condWrite(0x117, poll, 0, 0, target, 0), 0); }, "compare function");
    expectFailure([&] { AgcDriver::Pm4::Validate(condWrite(0x013, poll, 0, 0, target, 0), 0); }, "destination");
    expectFailure([&] { AgcDriver::Pm4::Validate(condWrite(0x213, poll, 0, 0, target, 0), 0); }, "destination");
    auto misaligned = condWrite(0x113, poll, 0, 0, target, 0);
    misaligned[2] += 2;
    expectFailure([&] { AgcDriver::Pm4::Validate(misaligned, 0); }, "misaligned");
    misaligned = condWrite(0x113, poll, 0, 0, target, 0);
    misaligned[6] += 1;
    expectFailure([&] { AgcDriver::Pm4::Validate(misaligned, 0); }, "misaligned");

    struct MemoryState {
        std::uint32_t poll = 0;
        std::uint32_t target = 0;
        bool read = false;
        bool written = false;
    };
    static MemoryState memory;
    memory = {};
    struct FlushHookReset {
        ~FlushHookReset() { AgcDriver::GuestMemory::SetFlushHook(nullptr); }
    } reset;
    AgcDriver::GuestMemory::SetFlushHook([](std::uint64_t address, std::size_t bytes) {
        check(bytes == sizeof(std::uint32_t), "COND_WRITE resolved an unrelated range");
        if (address == reinterpret_cast<std::uintptr_t>(&memory.target)) {
            memory.written = true;
        } else {
            check(address == reinterpret_cast<std::uintptr_t>(&memory.poll), "COND_WRITE resolved an unrelated poll address");
            memory.poll = 5;
            memory.read = true;
        }
    });
    execute(state, condWrite(0x113, memory.poll, 5, 0xffffffffu, memory.target, 12));
    check(memory.read && memory.written && memory.target == 12, "COND_WRITE used a stale poll value or skipped synchronizing its target");
}

void testConditionalWriteRegisters() {
    AgcDriver::QueueState state;
    AgcDriver::QueueState other;
    alignas(4) std::uint32_t target = 0;
    const std::array<std::uint32_t, 3> bases{0x2c00u, 0xa000u, 0xc000u};
    const std::array<std::uint32_t, 3> opcodes{0x76u, 0x69u, 0x79u};
    const std::array<std::array<std::uint32_t, 3>, 13> comparisons{{
        {0, 0x34, 1}, {1, 0x35, 1}, {1, 0x34, 0},
        {2, 0x34, 1}, {2, 0x33, 0}, {3, 0x34, 1}, {3, 0x35, 0},
        {4, 0x35, 1}, {4, 0x34, 0}, {5, 0x34, 1}, {5, 0x35, 0},
        {6, 0x33, 1}, {6, 0x34, 0}
    }};
    for (std::size_t bank = 0; bank < bases.size(); ++bank) {
        execute(state, makePacket(opcodes[bank], {0x21, 0x1234}));
        execute(other, makePacket(opcodes[bank], {0x21, 0x7777, 0x8888}));
        for (const auto& comparison : comparisons) {
            target = 0x55;
            const auto packet = makePacket(0x45, {0x100u | comparison[0], bases[bank] + 0x21, 0, comparison[1], 0xff, low(&target), high(&target), 0x99});
            execute(state, packet);
            check(target == (comparison[2] ? 0x99u : 0x55u), "register COND_WRITE comparison or mask mismatch");
        }
        auto packet = makePacket(0x45, {3, bases[bank] + 0x21, 0, 0x34, 0xff, bases[bank] + 0x22, 0, 0x4567});
        check(AgcDriver::Pm4::DecodeStores(packet).empty(), "register COND_WRITE reported a guest memory store");
        execute(state, packet);
        const auto& registers = bank == 0 ? state.shader : bank == 1 ? state.context : state.userConfig;
        const auto& isolated = bank == 0 ? other.shader : bank == 1 ? other.context : other.userConfig;
        check(registers.at(0x22) == 0x4567 && isolated.at(0x21) == 0x7777 && isolated.at(0x22) == 0x8888, "register COND_WRITE changed the wrong queue or bank");
        packet[4] = 0x35;
        packet[8] = 0x9999;
        execute(state, packet);
        check(registers.at(0x22) == 0x4567, "failed register COND_WRITE changed its destination");
        execute(state, makePacket(0x45, {0x103, bases[bank] + 0x22, 0, 0x4567, 0xffffffffu, low(&target), high(&target), 0x66}));
        check(target == 0x66, "COND_WRITE did not read back its register destination");
        alignas(4) const std::uint32_t poll = 5;
        execute(state, makePacket(0x45, {0x13, low(&poll), high(&poll), 5, 0xffffffffu, bases[bank] + 0x22, 0, 0x7654}));
        check(registers.at(0x22) == 0x7654, "memory-poll COND_WRITE did not update its register destination");
    }
    execute(state, makePacket(0x45, {0x3, 0x2c21, 0, 0x34, 0xff, 0xc243, 0, 2}));
    check(state.indexType == 2, "COND_WRITE bypassed register side effects");
    for (const auto reg : {0x2000u, 0x2bffu, 0x3000u, 0x9fffu, 0xa400u, 0xbfffu, 0x10000u}) {
        expectFailure([&] { execute(state, makePacket(0x45, {0x100, reg, 0, 0, 0, low(&target), high(&target), 1})); }, "register-space");
        expectFailure([&] { execute(state, makePacket(0x45, {0, 0x2c21, 0, 0, 0, reg, 0, 1})); }, "destination");
    }
    expectFailure([&] { execute(state, makePacket(0x45, {0x100, 0x2c23, 0, 0, 0, low(&target), high(&target), 1})); }, "known value");
    expectFailure([&] { execute(state, makePacket(0x45, {0x200, 0x2c21, 0, 0, 0, 0, 0, 1})); }, "destination");
    expectFailure([&] { execute(state, makePacket(0x45, {0x100, 0x2c21, 1, 0, 0, low(&target), high(&target), 1})); }, "register-space");
    expectFailure([&] { execute(state, makePacket(0x45, {0, 0x2c21, 0, 0, 0, 0xa021, 1, 1})); }, "destination");
    AgcDriver::Pm4::Validate(makePacket(0x45, {0x3, 0xa021, 0, 0x34, 0xff, 0x2c22, 0, 1}), 1);
    AgcDriver::Pm4::Validate(makePacket(0x45, {0x103, 0xc021, 0, 0x34, 0xff, low(&target), high(&target), 1}), 1);
    for (const auto reg : {0xa022u, 0xc022u}) {
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x45, {0x3, 0x2c21, 0, 0x34, 0xff, reg, 0, 1}), 1); }, "compute queue");
        expectFailure([&] { AgcDriver::Pm4::Validate(makePacket(0x45, {0x13, low(&target), high(&target), 0x34, 0xff, reg, 0, 1}), 1); }, "compute queue");
    }
    static std::array<std::uint32_t, 3> results{};
    results.fill(0);
    auto words = joinPackets({
        makePacket(0x76, {0x21, 11}), makePacket(0x69, {0x21, 22}), makePacket(0x79, {0x21, 33}),
        makePacket(0x45, {0x103, 0x2c21, 0, 11, 0xffffffffu, low(&results[0]), high(&results[0]), 1}),
        makePacket(0x45, {0x103, 0xa021, 0, 22, 0xffffffffu, low(&results[1]), high(&results[1]), 2}),
        makePacket(0x45, {0x103, 0xc021, 0, 33, 0xffffffffu, low(&results[2]), high(&results[2]), 3})
    });
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results == std::array<std::uint32_t, 3>{1, 2, 3}, "COND_WRITE polled before earlier SET register packets in its submission");
}

void testConditionalWriteSubmission() {
    alignas(4) static std::uint32_t poll = 0;
    static std::array<std::uint32_t, 2> results{};
    results.fill(0);
    poll = 0;
    auto words = joinPackets({writeWord(poll, 5), condWrite(0x113, poll, 5, 0xffffffffu, results[0], 51), condWrite(0x114, poll, 5, 0xffffffffu, results[1], 52)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    check(results[0] == 51, "COND_WRITE read its poll value before an earlier packet of its queue stored it");
    check(results[1] == 0, "COND_WRITE wrote although its comparison failed");
}

void testAsyncMemoryFailure() {
    auto commands = makePacket(0x37, {0x100, 0x1000, 0, 1});
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "memory packet was not submitted");
    expectFailure([] { AgcDriverWaitIdle_nid_postfix(); }, "guest");
    expectFailure([] { AgcDriverSuspendPoint_nid_postfix(); }, "guest");
    expectFailure([&] { sceAgcDriverSubmitDcb(&packet); }, "guest");
    expectFailure([] { LibcRunShutdown_nid_postfix(); }, "guest");
}

class CapturedStderr {
public:
    CapturedStderr() {
#ifdef _WIN32
        path = std::filesystem::temp_directory_path() / ("aps5-pm4-ring-" + std::to_string(GetCurrentProcessId()) + ".txt");
        file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(file != INVALID_HANDLE_VALUE, "cannot create the stderr capture file");
        previous = GetStdHandle(STD_ERROR_HANDLE);
        check(SetStdHandle(STD_ERROR_HANDLE, file) != 0, "cannot redirect stderr");
        std::fflush(stderr);
        savedDescriptor = _dup(_fileno(stderr));
        HANDLE copy = nullptr;
        check(savedDescriptor >= 0 && DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS) != 0, "cannot redirect the C runtime's stderr");
        const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(copy), _O_WRONLY | _O_BINARY);
        check(descriptor >= 0, "cannot redirect the C runtime's stderr");
        const bool redirected = _dup2(descriptor, _fileno(stderr)) == 0;
        _close(descriptor);
        check(redirected, "cannot redirect the C runtime's stderr");
#else
        path = std::filesystem::temp_directory_path() / ("aps5-pm4-ring-" + std::to_string(::getpid()) + ".txt");
        file = ::open(path.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
        check(file >= 0, "cannot create the stderr capture file");
        std::fflush(stderr);
        previous = ::dup(2);
        check(previous >= 0 && ::dup2(file, 2) >= 0, "cannot redirect stderr");
#endif
    }

    ~CapturedStderr() {
#ifdef _WIN32
        std::fflush(stderr);
        if (savedDescriptor >= 0) {
            _dup2(savedDescriptor, _fileno(stderr));
            _close(savedDescriptor);
            SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr))));
        } else {
            SetStdHandle(STD_ERROR_HANDLE, previous);
        }
        CloseHandle(file);
#else
        std::fflush(stderr);
        ::dup2(previous, 2);
        ::close(previous);
        ::close(file);
#endif
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }

    CapturedStderr(const CapturedStderr&) = delete;
    CapturedStderr& operator=(const CapturedStderr&) = delete;

    std::vector<std::string> RingLines() const {
        std::ifstream input(path, std::ios::binary);
        std::vector<std::string> lines;
        for (std::string line; std::getline(input, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.starts_with("[pm4 ring]")) lines.push_back(line);
        }
        return lines;
    }

    std::string Text() const {
        std::fflush(stderr);
        std::ifstream input(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }

private:
    std::filesystem::path path;
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE previous = nullptr;
    int savedDescriptor = -1;
#else
    int file = -1;
    int previous = -1;
#endif
};

void testRejectionReportUsesTheSubmissionQueue() {
    alignas(8) static std::uint32_t condition = 1, written = 0;
    std::string report;
    {
        CapturedStderr capture;
        auto words = joinPackets({conditional(condition, 5, 3u << 25u), writeWord(written, 1), makePacket(0x10, {0x68750777u}), makePacket(0x12, {0})});
        expectFailure([&] { submitWords(words, 0x20); }, "legacy flip markers are not implemented");
        AgcDriverWaitIdle_nid_postfix();
        report = capture.Text();
    }
#ifdef _WIN32
    check(GetStdHandle(STD_ERROR_HANDLE) == reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr))), "the stderr capture left the standard error handle apart from descriptor 2");
#endif
    const auto failure = [&](const char* what) { return std::string(what) + "; the report:\n" + report; };
    check(report.find("dwords on queue 0x20 at guest") != std::string::npos, failure("the rejection report does not name the submission's queue").c_str());
    check(report.find("COND_EXEC") != std::string::npos, failure("the rejection report does not list the COND_EXEC").c_str());
    check(report.find("COND_EXEC reserved control fields") == std::string::npos, failure("the rejection report checked a compute queue's COND_EXEC as a graphics-queue packet").c_str());
    check(report.find("graphics packet in compute queue") != std::string::npos, failure("the rejection report did not check a graphics packet on the compute queue").c_str());
}

std::vector<std::string> recordedWrites(const std::vector<std::string>& lines) {
    std::vector<std::string> writes;
    std::string entry;
    for (const auto& line : lines) {
        if (line.starts_with("[pm4 ring] queue ") && line.find(" #") != std::string::npos) {
            entry = line.substr(17, line.find(" serial") - 17);
        } else if (line.find("WRITE_DATA") != std::string::npos) {
            check(!entry.empty() && line.size() >= 8, "a WRITE_DATA line is not under a submission");
            writes.push_back(entry + " " + line.substr(line.size() - 8));
            entry.clear();
        }
    }
    return writes;
}

void submitWrites(std::uint32_t queue, std::uint32_t first, std::uint32_t count) {
    alignas(8) static std::uint32_t target = 0;
    for (std::uint32_t value = first; value < first + count; ++value) {
        auto words = writeWord(target, value);
        submitWords(words, queue);
    }
    AgcDriverWaitIdle_nid_postfix();
}

void testSubmissionRing() {
    submitWrites(0, 0x5a000001u, 6);
    submitWrites(0x20, 0x5b000001u, 2);
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
        lines = capture.RingLines();
    }
    check(!lines.empty() && lines.front() == "[pm4 ring] ring test: 2 queue(s), up to 4 submissions each, oldest first", "the ring dump header is wrong");
    check(std::find(lines.begin(), lines.end(), "[pm4 ring] no submit call is waiting to be accepted") != lines.end(), "the ring dump does not say that no submit call is waiting");
    {
        AgcDriver::DriverDetail::SubmitCall call(0x20, 64);
        call.Enter(AgcDriver::DriverDetail::SubmitStage::ShaderPreparation);
        std::vector<std::string> waiting;
        {
            CapturedStderr capture;
            AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
            waiting = capture.RingLines();
        }
        check(std::any_of(waiting.begin(), waiting.end(), [](const std::string& line) { return line.starts_with("[pm4 ring] submit call not yet accepted: queue 0x20, 64 dwords, waiting for shader preparation for ") && line.ends_with(" ms ago)"); }), "the ring dump does not name a submit call that is not accepted");
        check(std::find(waiting.begin(), waiting.end(), "[pm4 ring] no submit call is waiting to be accepted") == waiting.end(), "the ring dump says no submit call is waiting while one is");
        call.Accepted();
        std::array<AgcDriver::DriverDetail::UnacceptedSubmit, AgcDriver::DriverDetail::MaximumUnacceptedSubmits> left;
        check(AgcDriver::DriverDetail::UnacceptedSubmits(left) == 0, "an accepted submit call is still listed as waiting");
    }
    check(std::find(lines.begin(), lines.end(), "[pm4 ring] queue 0x0: 6 submissions recorded, last 4 kept") != lines.end(), "the ring dump does not count every submission of queue 0");
    check(std::find(lines.begin(), lines.end(), "[pm4 ring] queue 0x20: 2 submissions recorded, last 2 kept") != lines.end(), "the ring dump does not count every submission of queue 0x20");
    const std::vector<std::string> expected{"0x0 #3 5a000003", "0x0 #4 5a000004", "0x0 #5 5a000005", "0x0 #6 5a000006", "0x20 #1 5b000001", "0x20 #2 5b000002"};
    check(recordedWrites(lines) == expected, "the ring dump does not hold exactly the last submissions of each queue in order");
}

class BlockedStderr {
public:
    BlockedStderr() {
#ifdef _WIN32
        check(CreatePipe(&reader, &writer, nullptr, 0) != 0, "cannot create the stderr pipe");
        previous = GetStdHandle(STD_ERROR_HANDLE);
        check(SetStdHandle(STD_ERROR_HANDLE, writer) != 0, "cannot redirect stderr to the pipe");
#else
        int ends[2]{-1, -1};
        check(::pipe(ends) == 0, "cannot create the stderr pipe");
        reader = ends[0];
        std::fflush(stderr);
        previous = ::dup(2);
        check(previous >= 0 && ::dup2(ends[1], 2) >= 0, "cannot redirect stderr to the pipe");
        ::close(ends[1]);
#endif
    }

    ~BlockedStderr() {
        Release();
#ifdef _WIN32
        CloseHandle(reader);
#else
        ::close(reader);
#endif
    }

    BlockedStderr(const BlockedStderr&) = delete;
    BlockedStderr& operator=(const BlockedStderr&) = delete;

    std::size_t Read(char* text, std::size_t size) {
#ifdef _WIN32
        DWORD count = 0;
        return ReadFile(reader, text, static_cast<DWORD>(size), &count, nullptr) != 0 ? count : 0;
#else
        for (;;) {
            const auto count = ::read(reader, text, size);
            if (count < 0 && errno == EINTR) continue;
            return count > 0 ? static_cast<std::size_t>(count) : 0;
        }
#endif
    }

    void Release() {
        if (released) return;
        released = true;
#ifdef _WIN32
        SetStdHandle(STD_ERROR_HANDLE, previous);
        CloseHandle(writer);
#else
        ::dup2(previous, 2);
        ::close(previous);
#endif
    }

private:
#ifdef _WIN32
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    HANDLE previous = nullptr;
#else
    int reader = -1;
    int previous = -1;
#endif
    bool released = false;
};

void testSubmissionRingDumpLeavesRecordingOpen() {
    alignas(8) static std::uint32_t target = 0;
    constexpr std::uint32_t submissions = 64;
    constexpr std::uint32_t writesEach = 96;
    for (std::uint32_t submission = 0; submission < submissions; ++submission) {
        std::vector<std::uint32_t> words;
        for (std::uint32_t write = 0; write < writesEach; ++write) {
            const auto packet = writeWord(target, 0x5d000000u + submission);
            words.insert(words.end(), packet.begin(), packet.end());
        }
        submitWords(words);
    }
    AgcDriverWaitIdle_nid_postfix();
    std::string text;
    bool accepted = false;
    std::exception_ptr dumpError;
    {
        BlockedStderr blocked;
        std::thread dumper([&] {
            try {
                AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
            } catch (...) {
                dumpError = std::current_exception();
            }
        });
        char first = 0;
        const bool started = blocked.Read(&first, 1) == 1;
        if (started) text.push_back(first);
        auto later = writeWord(target, 0x5e000001u);
        auto submitted = std::async(std::launch::async, [&] { submitWords(later); });
        accepted = started && submitted.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
        std::thread drain([&] {
            char part[4096];
            for (auto count = blocked.Read(part, sizeof(part)); count != 0; count = blocked.Read(part, sizeof(part))) text.append(part, count);
        });
        dumper.join();
        blocked.Release();
        drain.join();
        submitted.get();
    }
    AgcDriverWaitIdle_nid_postfix();
    if (dumpError) std::rethrow_exception(dumpError);
    check(accepted, "a submission was not accepted while a ring dump was blocked writing to stderr");
    check(text.find("[pm4 ring] ring test: 1 queue(s), up to 64 submissions each, oldest first") != std::string::npos, "the blocked ring dump has no header");
    std::size_t entries = 0;
    for (std::size_t at = text.find("[pm4 ring] queue 0x0 #"); at != std::string::npos; at = text.find("[pm4 ring] queue 0x0 #", at + 1)) ++entries;
    check(entries == submissions, "the blocked ring dump does not hold every kept submission");
    check(target == 0x5e000001u, "the submission accepted during the ring dump was not executed");
}

void testEmptySubmissionRing() {
    CapturedStderr capture;
    AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
    check(capture.RingLines() == std::vector<std::string>{"[pm4 ring] ring test: no submissions recorded"}, "the dump of empty rings is not one line");
}

void testDisabledSubmissionRing() {
    submitWrites(0, 0x5a000001u, 2);
    CapturedStderr capture;
    AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
    check(capture.RingLines() == std::vector<std::string>{"[pm4 ring] ring test: disabled (APS5_PM4_RING=0)"}, "the dump of disabled rings is not one line");
}

void expectSettingRejected(const char* text) {
    alignas(8) static std::uint32_t target = 0;
    auto words = writeWord(target, 1);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    expectFailure([&] { sceAgcDriverSubmitDcb(&packet); }, text);
    AgcDriverWaitIdle_nid_postfix();
    check(target == 0, "a submission rejected for its ring or watchdog setting was executed");
}

void testInvalidSubmissionRing() {
    expectSettingRejected("APS5_PM4_RING must be a number");
}

void testSubmissionRingWords() {
    submitWrites(0, 0x5d000001u, 1);
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        AgcDriver::DriverDetail::DumpSubmissionRings("ring test");
        lines = capture.RingLines();
    }
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.starts_with("[pm4 ring] queue 0x0 #1 ") && line.find(": 5 dwords from 0x") != std::string::npos && line.ends_with(", first 3 kept"); }),
          "a ring entry does not keep APS5_PM4_RING_WORDS dwords");
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.find("+0x0000 ") != std::string::npos && line.ends_with(" (cut)"); }), "a packet cut by APS5_PM4_RING_WORDS is not marked");
}

void testInvalidSubmissionRingWords() {
    expectSettingRejected("APS5_PM4_RING_WORDS must be a number");
}

void testOversizedSubmissionRing() {
    expectSettingRejected("APS5_PM4_RING times APS5_PM4_RING_WORDS must not exceed");
}

void testInvalidStallWatchdog() {
    expectSettingRejected("APS5_STALL_WATCHDOG_SECS must be a number");
}

void testInvalidOrderHoldWait() {
    expectSettingRejected("APS5_ORDER_HOLD_WAIT_US must be a number");
}

void testSubmissionRingFailureReport() {
    submitWrites(0, 0x5a000001u, 3);
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        LibcRunFailureReports_nid_no_patch();
        lines = capture.RingLines();
    }
    check(!lines.empty() && lines.front() == "[pm4 ring] failure report: 1 queue(s), up to 2 submissions each, oldest first", "the failure report does not dump the rings");
    check(recordedWrites(lines) == std::vector<std::string>{"0x0 #2 5a000002", "0x0 #3 5a000003"}, "the failure report does not hold the last submissions in order");
}

#ifdef _WIN32
std::atomic<DWORD> heapTrapThread{0};
std::atomic<std::uint32_t> heapTrapAllocations{0};
decltype(&HeapAlloc) heapAllocOriginal = nullptr;
decltype(&HeapReAlloc) heapReAllocOriginal = nullptr;

LPVOID WINAPI trappedHeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes) {
    if (GetCurrentThreadId() == heapTrapThread.load()) heapTrapAllocations.fetch_add(1);
    return heapAllocOriginal(heap, flags, bytes);
}

LPVOID WINAPI trappedHeapReAlloc(HANDLE heap, DWORD flags, LPVOID block, SIZE_T bytes) {
    if (GetCurrentThreadId() == heapTrapThread.load()) heapTrapAllocations.fetch_add(1);
    return heapReAllocOriginal(heap, flags, block, bytes);
}

void** importSlot(HMODULE module, const char* function) {
    auto* base = reinterpret_cast<std::byte*>(module);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& directory = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name != 0; ++import) {
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(byName->Name), function) == 0) return reinterpret_cast<void**>(&slots->u1.Function);
        }
    }
    return nullptr;
}

void replaceSlot(void** slot, void* value) {
    DWORD protection = 0;
    check(VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protection) != 0, "cannot unprotect a ucrtbase.dll import");
    *slot = value;
    DWORD ignored = 0;
    check(VirtualProtect(slot, sizeof(void*), protection, &ignored) != 0, "cannot protect a ucrtbase.dll import");
}

class CrtHeapTrap {
public:
    CrtHeapTrap() {
        const HMODULE runtime = GetModuleHandleW(L"ucrtbase.dll");
        check(runtime != nullptr, "ucrtbase.dll is not loaded");
        allocSlot = importSlot(runtime, "HeapAlloc");
        reAllocSlot = importSlot(runtime, "HeapReAlloc");
        check(allocSlot != nullptr && reAllocSlot != nullptr, "ucrtbase.dll does not import HeapAlloc and HeapReAlloc");
        heapAllocOriginal = reinterpret_cast<decltype(&HeapAlloc)>(*allocSlot);
        heapReAllocOriginal = reinterpret_cast<decltype(&HeapReAlloc)>(*reAllocSlot);
        replaceSlot(allocSlot, reinterpret_cast<void*>(trappedHeapAlloc));
        replaceSlot(reAllocSlot, reinterpret_cast<void*>(trappedHeapReAlloc));
    }

    ~CrtHeapTrap() {
        replaceSlot(allocSlot, reinterpret_cast<void*>(heapAllocOriginal));
        replaceSlot(reAllocSlot, reinterpret_cast<void*>(heapReAllocOriginal));
    }

    CrtHeapTrap(const CrtHeapTrap&) = delete;
    CrtHeapTrap& operator=(const CrtHeapTrap&) = delete;

    template<typename TAction>
    std::uint32_t Allocations(TAction action) {
        heapTrapAllocations.store(0);
        heapTrapThread.store(GetCurrentThreadId());
        action();
        heapTrapThread.store(0);
        return heapTrapAllocations.load();
    }

private:
    void** allocSlot = nullptr;
    void** reAllocSlot = nullptr;
};

void testSubmissionRingFailureReportHeap() {
    alignas(8) static std::uint32_t target = 0;
    auto words = joinPackets({makePacket(0x13, {0x40}), writeWord(target, 0x5c000001u)});
    submitWords(words);
    AgcDriverWaitIdle_nid_postfix();
    std::vector<std::string> lines;
    {
        CrtHeapTrap trap;
        check(trap.Allocations([&] { check(AgcDriver::Pm4::Name(words[0]) == "INDEX_BUFFER_SIZE", "INDEX_BUFFER_SIZE is misnamed"); }) != 0, "the heap trap does not see the allocation of a packet name");
        CapturedStderr capture;
        const auto allocations = trap.Allocations([] { LibcRunFailureReports_nid_no_patch(); });
        lines = capture.RingLines();
        check(allocations == 0, "the failure report allocated from the C runtime heap");
    }
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.find("+0x0000 INDEX_BUFFER_SIZE 00000040") != std::string::npos; }), "the failure report does not name INDEX_BUFFER_SIZE");
    check(recordedWrites(lines) == std::vector<std::string>{"0x0 #1 5c000001"}, "the failure report does not hold the submission");
}
#endif

bool hasRingLine(const std::vector<std::string>& lines, std::string_view prefix, std::string_view suffix) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& line) { return line.size() >= prefix.size() + suffix.size() && line.starts_with(prefix) && line.ends_with(suffix); });
}

void awaitRingLine(const CapturedStderr& capture, std::string_view prefix, std::string_view suffix, const char* reason) {
    for (int waited = 0; waited < 1000 && !hasRingLine(capture.RingLines(), prefix, suffix); ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    check(hasRingLine(capture.RingLines(), prefix, suffix), reason);
}

void checkOneStallDump(const std::vector<std::string>& lines, std::uint32_t& done) {
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "the stalled submission did not finish after it was released");
    check(std::count_if(lines.begin(), lines.end(), [](const std::string& line) { return line.find("has not progressed") != std::string::npos; }) == 1, "a stalled waiter dumped the rings more than once");
}

std::string stallPrefix(const char* waiter, const void* address) {
    char text[160];
    std::snprintf(text, sizeof(text), "[pm4 ring] queue 0x0 %s 0x%llx has not progressed", waiter, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(address)));
    return text;
}

void testStallWatchdog() {
    alignas(8) static std::uint32_t gate = 0;
    alignas(8) static std::uint32_t done = 0;
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        auto words = joinPackets({makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}), writeWord(done, 1)});
        submitWords(words);
        awaitRingLine(capture, stallPrefix("WAIT_REG_MEM at", &gate), " for 1 s (APS5_STALL_WATCHDOG_SECS): 1 queue(s), up to 16 submissions each, oldest first",
                      "a WAIT_REG_MEM stalled past APS5_STALL_WATCHDOG_SECS did not dump the rings");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        check(std::atomic_ref<std::uint32_t>(done).load() == 0, "the stalled submission finished before its gate was opened");
        check(capture.Text().find("[gpu]   no submit call is waiting to be accepted") != std::string::npos, "a WAIT_REG_MEM timeout report does not say whether a submit call is waiting");
        std::atomic_ref<std::uint32_t>(gate).store(1);
        AgcDriverWaitIdle_nid_postfix();
        lines = capture.RingLines();
    }
    checkOneStallDump(lines, done);
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.find("+0x0000 WAIT_REG_MEM 00000013") != std::string::npos; }), "the stall dump does not decode the stalled submission");
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.starts_with("[pm4 ring] dumped at t=") && line.find(" ms; this wait began ") != std::string::npos && line.ends_with(" ms ago"); }),
          "the stall dump does not say when it was taken and how long the wait has lasted");
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.starts_with("[pm4 ring] queue 0x0 worker: inside serial ") && line.find(" at +0x0000, ") != std::string::npos; }),
          "the stall dump does not name the packet the queue worker is inside");
}

int stallDumpCount(const CapturedStderr& capture) {
    const auto lines = capture.RingLines();
    return static_cast<int>(std::count_if(lines.begin(), lines.end(), [](const std::string& line) { return line.find("has not progressed") != std::string::npos; }));
}

int staleDumpCount(const CapturedStderr& capture) {
    const auto lines = capture.RingLines();
    return static_cast<int>(std::count_if(lines.begin(), lines.end(), [](const std::string& line) { return line.find("is still waiting after") != std::string::npos; }));
}

void testStallClock() {
    static auto now = std::chrono::steady_clock::time_point(std::chrono::seconds(1000));
    AgcDriver::DriverDetail::SetStallClock([] { return now; });
    CapturedStderr capture;
    AgcDriver::DriverDetail::StallWatch stall(0);
    stall.Check("WAIT_REG_MEM at", 0x40);
    now += std::chrono::milliseconds(999);
    stall.Check("WAIT_REG_MEM at", 0x40);
    check(stallDumpCount(capture) == 0, "a wait dumped the rings before the watchdog period");
    now += std::chrono::milliseconds(1);
    stall.Check("WAIT_REG_MEM at", 0x40);
    check(stallDumpCount(capture) == 1, "a wait that expired on the injected clock did not dump the rings once");
    now += std::chrono::seconds(5);
    stall.Check("WAIT_REG_MEM at", 0x40);
    check(stallDumpCount(capture) == 1, "a wait dumped the rings more than once on the injected clock");
    check(staleDumpCount(capture) == 0, "a wait that never progressed was reported as kept waiting by progress");
    AgcDriver::DriverDetail::SetStallClock(nullptr);
}

void testStallStale() {
    static auto now = std::chrono::steady_clock::time_point(std::chrono::seconds(2000));
    submitWrites(0, 0x5e000001u, 1);
    AgcDriver::DriverDetail::SetStallClock([] { return now; });
    CapturedStderr capture;
    AgcDriver::DriverDetail::StallWatch stall(0x20);
    stall.Check("WAIT_REG_MEM at", 0x40);
    for (int step = 0; step < 7; ++step) {
        now += std::chrono::milliseconds(500);
        stall.Progressed();
        stall.Check("WAIT_REG_MEM at", 0x40);
    }
    check(stallDumpCount(capture) == 0 && staleDumpCount(capture) == 0, "a wait whose clock keeps resetting dumped the rings before four watchdog periods");
    now += std::chrono::milliseconds(500);
    stall.Progressed();
    stall.Check("WAIT_REG_MEM at", 0x40);
    const auto lines = capture.RingLines();
    check(hasRingLine(lines, "[pm4 ring] queue 0x20 WAIT_REG_MEM at 0x40 is still waiting after 4 s although other packets keep resetting its watchdog (APS5_STALL_WATCHDOG_SECS)", ""),
          "a wait four watchdog periods old whose clock keeps resetting did not dump the rings");
    check(hasRingLine(lines, "[pm4 ring] dumped at t=", "; this wait began 4000 ms ago and last saw progress 0 ms ago"), "the dump of an old wait does not say when it began and when it last saw progress");
    for (int step = 0; step < 16; ++step) {
        now += std::chrono::milliseconds(500);
        stall.Progressed();
        stall.Check("WAIT_REG_MEM at", 0x40);
    }
    check(staleDumpCount(capture) == 1 && stallDumpCount(capture) == 0, "an old wait whose clock keeps resetting dumped the rings more than once");
    now += std::chrono::seconds(1);
    stall.Check("WAIT_REG_MEM at", 0x40);
    check(stallDumpCount(capture) == 1, "an old wait that then stopped progressing did not dump the rings as stalled");
    AgcDriver::DriverDetail::SetStallClock(nullptr);
}

std::chrono::steady_clock::time_point fakeStallNow = std::chrono::steady_clock::time_point(std::chrono::seconds(1000));
std::chrono::steady_clock::time_point fakeStallClock() { return fakeStallNow; }
std::atomic<int> stallPrompts{0};
std::string lastStallMessage;
AgcDriver::DriverDetail::StallChoice stallAnswer = AgcDriver::DriverDetail::StallChoice::Wait;

AgcDriver::DriverDetail::StallChoice recordStallPrompt(const char* message) {
    ++stallPrompts;
    lastStallMessage = message;
    return stallAnswer;
}

void testInvalidStallPrompt() {
    expectSettingRejected("ANYPS5_STALL_PROMPT must be 0 or 1");
}

void testStallPromptOff() {
    AgcDriver::DriverDetail::SetStallClock(fakeStallClock);
    AgcDriver::DriverDetail::SetStallPresenter(recordStallPrompt);
    CapturedStderr capture;
    AgcDriver::DriverDetail::StallWatch stall(0);
    stall.Check("WAIT_REG_MEM at", 0x40);
    fakeStallNow += std::chrono::seconds(1);
    stall.Check("WAIT_REG_MEM at", 0x40);
    check(stallPrompts == 0, "a wait asked the host with ANYPS5_STALL_PROMPT unset");
    check(stallDumpCount(capture) == 1, "a wait with the prompt unset did not dump the rings once");
    AgcDriver::DriverDetail::SetStallPresenter(nullptr);
    AgcDriver::DriverDetail::SetStallClock(nullptr);
}

void testStallPromptRearm() {
    using AgcDriver::DriverDetail::StallChoice;
    AgcDriver::DriverDetail::SetStallClock(fakeStallClock);
    AgcDriver::DriverDetail::SetStallPresenter(recordStallPrompt);
    CapturedStderr capture;
    stallAnswer = StallChoice::Wait;
    {
        AgcDriver::DriverDetail::StallWatch stall(0);
        stall.Check("WAIT_REG_MEM at", 0x40);
        fakeStallNow += std::chrono::seconds(1);
        stall.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 1, "an expired wait did not ask the host");
        check(lastStallMessage.find("This title has not made progress for 1 seconds") != std::string::npos, "the prompt does not say how long the title has not progressed");
        fakeStallNow += std::chrono::milliseconds(999);
        stall.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 1, "a wait asked the host again before a period had passed after Wait");
        fakeStallNow += std::chrono::milliseconds(1);
        stall.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 2, "a wait that expired again after Wait did not ask the host again");
        fakeStallNow += std::chrono::seconds(1);
        stall.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 3, "a wait did not ask the host a third time");
        fakeStallNow += std::chrono::seconds(5);
        stall.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 3, "a wait asked the host more than three times");
    }
    check(stallDumpCount(capture) == 1, "the rings were not dumped once for the answered wait");
    stallAnswer = StallChoice::Unavailable;
    stallPrompts = 0;
    {
        AgcDriver::DriverDetail::StallWatch stall(0);
        stall.Check("WAIT_REG_MEM at", 0x40);
        fakeStallNow += std::chrono::seconds(1);
        stall.Check("WAIT_REG_MEM at", 0x40);
        fakeStallNow += std::chrono::seconds(5);
        stall.Check("WAIT_REG_MEM at", 0x40);
    }
    check(stallPrompts == 1, "a wait whose message box was unavailable asked again");
    check(stallDumpCount(capture) == 2, "the rings were not dumped once for the wait without a message box");
    AgcDriver::DriverDetail::SetStallPresenter(nullptr);
    AgcDriver::DriverDetail::SetStallClock(nullptr);
}

std::array<std::chrono::steady_clock::time_point, 3> realStallPromptTimes{};

AgcDriver::DriverDetail::StallChoice recordRealStallPrompt(const char*) {
    const auto index = stallPrompts.load();
    if (index < 3) realStallPromptTimes[static_cast<std::size_t>(index)] = std::chrono::steady_clock::now();
    ++stallPrompts;
    return stallAnswer;
}

void testStallPromptRealPath() {
    alignas(8) static std::uint32_t gate = 0;
    alignas(8) static std::uint32_t done = 0;
    stallPrompts = 0;
    stallAnswer = AgcDriver::DriverDetail::StallChoice::Wait;
    AgcDriver::DriverDetail::SetStallPresenter(recordRealStallPrompt);
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        auto words = joinPackets({makePacket(0x3c, {0x13, low(&gate), high(&gate), 1, 0xffffffffu, 0x19}), writeWord(done, 1)});
        submitWords(words);
        for (int waited = 0; waited < 1000 && stallPrompts < 3; ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(stallPrompts == 3, "a stalled wait did not ask the host three times on the real clock");
        check(realStallPromptTimes[1] - realStallPromptTimes[0] >= std::chrono::seconds(1) && realStallPromptTimes[2] - realStallPromptTimes[1] >= std::chrono::seconds(1), "the host was asked again before a period had passed after Wait on the real clock");
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        check(stallPrompts == 3, "a stalled wait asked the host more than three times on the real clock");
        std::atomic_ref<std::uint32_t>(gate).store(1);
        AgcDriverWaitIdle_nid_postfix();
        lines = capture.RingLines();
    }
    checkOneStallDump(lines, done);
    AgcDriver::DriverDetail::SetStallPresenter(nullptr);
}

AgcDriver::DriverDetail::StallWatch* nestedStall = nullptr;

AgcDriver::DriverDetail::StallChoice nestingStallPrompt(const char* message) {
    ++stallPrompts;
    lastStallMessage = message;
    if (nestedStall != nullptr) {
        auto* watch = nestedStall;
        nestedStall = nullptr;
        watch->Check("WAIT_REG_MEM at", 0x40);
    }
    return stallAnswer;
}

void testStallPromptOneAtATime() {
    using AgcDriver::DriverDetail::StallChoice;
    AgcDriver::DriverDetail::SetStallClock(fakeStallClock);
    AgcDriver::DriverDetail::SetStallPresenter(nestingStallPrompt);
    CapturedStderr capture;
    stallAnswer = StallChoice::Wait;
    stallPrompts = 0;
    {
        AgcDriver::DriverDetail::StallWatch outer(0);
        AgcDriver::DriverDetail::StallWatch inner(1);
        outer.Check("WAIT_REG_MEM at", 0x40);
        inner.Check("WAIT_REG_MEM at", 0x41);
        fakeStallNow += std::chrono::seconds(1);
        nestedStall = &inner;
        outer.Check("WAIT_REG_MEM at", 0x40);
        check(stallPrompts == 1, "a second wait asked the host while a prompt was open");
        check(stallDumpCount(capture) == 2, "a wait held back by an open prompt did not dump the rings");
        inner.Check("WAIT_REG_MEM at", 0x41);
        check(stallPrompts == 2, "a wait held back by an open prompt did not ask the host after it was answered");
        check(stallDumpCount(capture) == 2, "a held-back wait dumped the rings again");
    }
    AgcDriver::DriverDetail::SetStallPresenter(nullptr);
    AgcDriver::DriverDetail::SetStallClock(nullptr);
}

void testStallPromptQuit() {
    AgcDriver::DriverDetail::SetStallClock(fakeStallClock);
    AgcDriver::DriverDetail::SetStallPresenter(recordStallPrompt);
    stallAnswer = AgcDriver::DriverDetail::StallChoice::Quit;
    AgcDriver::DriverDetail::StallWatch stall(0);
    stall.Check("WAIT_REG_MEM at", 0x40);
    fakeStallNow += std::chrono::seconds(1);
    stall.Check("WAIT_REG_MEM at", 0x40);
    throw std::runtime_error("the Quit answer returned instead of ending the title");
}

void testStallWatchdogRewind() {
    alignas(8) static std::uint32_t done = 0;
    static std::vector<std::uint32_t> words;
    words = joinPackets({makePacket(0x59, {0}), writeWord(done, 1)});
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        submitWords(words);
        awaitRingLine(capture, stallPrefix("REWIND at", &words[1]), " for 1 s (APS5_STALL_WATCHDOG_SECS): 1 queue(s), up to 16 submissions each, oldest first",
                      "a REWIND stalled past APS5_STALL_WATCHDOG_SECS did not dump the rings");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        check(std::atomic_ref<std::uint32_t>(done).load() == 0, "the tail of a REWIND ran before the title released it");
        std::atomic_ref<std::uint32_t>(words[1]).store(0x80000000u);
        AgcDriverWaitIdle_nid_postfix();
        lines = capture.RingLines();
    }
    checkOneStallDump(lines, done);
    check(std::any_of(lines.begin(), lines.end(), [](const std::string& line) { return line.find("+0x0000 REWIND 00000000") != std::string::npos; }), "the stall dump does not decode the stalled REWIND");
}

void testRewindTailTrace() {
    using AgcDriver::DriverDetail::DrawPipeline;
    if (DrawPipeline::Depth() == 0) throw std::runtime_error("the REWIND trace test needs the pipelined draw path");
    check(AgcDriver::PerformanceTrace::Configured(), "the REWIND trace test runs without a trace window");
    const char* directory = std::getenv("APS5_TRACE_DIR");
    check(directory != nullptr, "the REWIND trace test has no APS5_TRACE_DIR");
    const auto summaryPath = std::filesystem::path(directory) / "aps5-summary.jsonl";
    std::filesystem::remove(summaryPath);
    alignas(8) static std::uint32_t started = 0;
    static auto warm = joinPackets({writeWord(started, 1)});
    submitWords(warm);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(started).load() == 1, "the queue worker did not start");
    constexpr std::size_t Tails = 12;
    alignas(8) static std::array<std::uint32_t, Tails> gates{};
    alignas(8) static std::uint32_t done = 0;
    static std::vector<std::uint32_t> words;
    words.clear();
    for (std::size_t index = 0; index < Tails; ++index) {
        const auto rewind = makePacket(0x59, {0x80000000u});
        const auto wait = makePacket(0x3c, {0x13, low(&gates[index]), high(&gates[index]), 1, 0xffffffffu, 0x19});
        words.insert(words.end(), rewind.begin(), rewind.end());
        words.insert(words.end(), wait.begin(), wait.end());
    }
    const auto last = writeWord(done, 1);
    words.insert(words.end(), last.begin(), last.end());
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    submitWords(words);
    for (auto& gate : gates) {
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        std::atomic_ref<std::uint32_t>(gate).store(1);
    }
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "the last REWIND tail did not run");
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::StopOutput();
    std::ifstream summary(summaryPath);
    std::string line;
    check(static_cast<bool>(std::getline(summary, line)), "the trace window wrote no summary line");
    const std::string_view key = "\"worker_busy_pct\":{\"queue worker 0x0\":";
    const auto at = line.find(key);
    check(at != std::string::npos, "the summary line has no busy share for queue worker 0x0");
    const double busy = std::strtod(line.c_str() + at + key.size(), nullptr);
    std::printf("queue worker 0x0 busy over %zu released REWIND tails: %.1f%%\n", Tails, busy);
    check(busy <= 150.0, "the queue worker's busy share counts nested REWIND tails more than once");
}

void testRewindControlCopy() {
    constexpr std::size_t Gates = 8;
    alignas(8) static std::uint32_t done = 0;
    static std::vector<std::uint32_t> words;
    words.clear();
    for (std::size_t index = 0; index < Gates; ++index) {
        const auto rewind = makePacket(0x59, {0});
        words.insert(words.end(), rewind.begin(), rewind.end());
    }
    const auto last = writeWord(done, 1);
    words.insert(words.end(), last.begin(), last.end());
    submitWords(words);
    std::thread writer([&] {
        for (std::size_t index = 0; index < Gates; ++index) sceAgcRewindPatchSetRewindState(&words[index * 2], 1);
    });
    writer.join();
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "the tail behind the last REWIND did not run");
}

void testUnreadableLabelTrace() {
    bool rejected = false;
    try { static_cast<void>(AgcDriver::GuestMemory::ReadLabel(0x1000, 4)); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "a label read from an unmapped page was not rejected");
}

void testRewindSize() {
    alignas(8) static std::uint32_t done = 0;
    for (const auto& rewind : {makePacket(0x59, {0x80000000u, 0}), makePacket(0x59, {0x80000000u, 0, 0})}) {
        auto words = rewind;
        const auto last = writeWord(done, 1);
        words.insert(words.end(), last.begin(), last.end());
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        expectFailure([&] { sceAgcDriverSubmitDcb(&packet); }, "a REWIND packet must be two dwords");
    }
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(done).load() == 0, "a rejected REWIND submission executed");
}

void testRewindInCalledBuffer() {
    const auto read = [](std::uint32_t& label) { return std::atomic_ref<std::uint32_t>(label).load(); };
    const auto settle = [](const auto& done) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!done() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    };
    alignas(8) static std::array<std::uint32_t, 3> simple{};
    static std::vector<std::uint32_t> target, words;
    target = joinPackets({makePacket(0x59, {0}), writeWord(simple[0], 1)});
    words = joinPackets({indirectBuffer(target), writeWord(simple[1], 1)});
    submitWords(words);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    check(read(simple[0]) == 0 && read(simple[1]) == 0, "packets after a REWIND in a called buffer ran before the title released it");
    sceAgcRewindPatchSetRewindState(&target[0], 1);
    AgcDriverWaitIdle_nid_postfix();
    check(read(simple[0]) == 1, "the called buffer's packets after its released REWIND did not run");
    check(read(simple[1]) == 1, "the caller's packets after a call whose REWIND was released did not run");
    alignas(8) static std::array<std::uint32_t, 4> nested{};
    static std::vector<std::uint32_t> inner, middle;
    inner = joinPackets({makePacket(0x59, {0}), writeWord(nested[0], 1)});
    middle = joinPackets({indirectBuffer(inner), writeWord(nested[1], 1), makePacket(0x59, {0}), writeWord(nested[2], 1)});
    const auto secondRewind = indirectBuffer(inner).size() + writeWord(nested[1], 1).size();
    words = joinPackets({indirectBuffer(middle), writeWord(nested[3], 1)});
    submitWords(words);
    sceAgcRewindPatchSetRewindState(&inner[0], 1);
    settle([&] { return read(nested[1]) != 0; });
    check(read(nested[0]) == 1 && read(nested[1]) == 1, "a released REWIND two calls deep did not run its tail and the packets after its call");
    check(read(nested[2]) == 0 && read(nested[3]) == 0, "packets after a second REWIND, met in the packets after a call, ran before the title released it");
    sceAgcRewindPatchSetRewindState(&middle[secondRewind], 1);
    AgcDriverWaitIdle_nid_postfix();
    check(read(nested[2]) == 1 && read(nested[3]) == 1, "the packets after a second released REWIND and after the outer call did not run");
    alignas(8) static std::array<std::uint32_t, 3> branched{};
    static std::vector<std::uint32_t> taken, wrapper;
    taken = joinPackets({makePacket(0x59, {0}), writeWord(branched[0], 1)});
    wrapper = joinPackets({branch(1, 0, &taken, nullptr), writeWord(branched[1], 1)});
    words = joinPackets({indirectBuffer(wrapper), writeWord(branched[2], 1)});
    submitWords(words);
    sceAgcRewindPatchSetRewindState(&taken[0], 1);
    AgcDriverWaitIdle_nid_postfix();
    check(read(branched[0]) == 1 && read(branched[2]) == 1, "the packets after a released REWIND in a branch, or after the call holding the branch, did not run");
    check(read(branched[1]) == 0, "the packets after a COND_INDIRECT_BUFFER ran after the REWIND in its buffer was released: the branch returned like a call");
    alignas(8) static std::array<std::uint32_t, 3> chainedLabels{};
    static std::vector<std::uint32_t> chainTarget, chaining;
    chainTarget = joinPackets({makePacket(0x59, {0}), writeWord(chainedLabels[0], 1)});
    chaining = joinPackets({indirectBuffer(chainTarget, true), writeWord(chainedLabels[1], 1)});
    words = joinPackets({indirectBuffer(chaining), writeWord(chainedLabels[2], 1)});
    submitWords(words);
    sceAgcRewindPatchSetRewindState(&chainTarget[0], 1);
    AgcDriverWaitIdle_nid_postfix();
    check(read(chainedLabels[0]) == 1 && read(chainedLabels[2]) == 1, "the packets after a released REWIND in a chained buffer, or after the call that reached the chain, did not run");
    check(read(chainedLabels[1]) == 0, "the packets after a chained INDIRECT_BUFFER ran: the chain returned like a call");
    alignas(8) static std::array<std::uint32_t, 2> temporary{};
    static std::vector<std::uint32_t> gated;
    gated = joinPackets({makePacket(0x59, {0}), writeWord(temporary[0], 1)});
    words = joinPackets({indirectBuffer(gated), writeWord(temporary[1], 1)});
    submitWords(words);
    std::fill(words.begin() + static_cast<std::ptrdiff_t>(indirectBuffer(gated).size()), words.end(), 0u);
    sceAgcRewindPatchSetRewindState(&gated[0], 1);
    AgcDriverWaitIdle_nid_postfix();
    check(read(temporary[0]) == 1 && read(temporary[1]) == 1, "the packets after a call, copied at submit, did not run once the caller's buffer was cleared, as a temporary one is freed");
}

struct RenderingGateState {
    std::mutex mutex;
    std::condition_variable changed;
    bool closed = true;
    bool waiting = false;

    void Open() {
        {
            std::lock_guard lock(mutex);
            closed = false;
        }
        changed.notify_all();
    }
};

class RenderingGate final : public AgcDriver::IRenderingWait {
public:
    explicit RenderingGate(std::shared_ptr<RenderingGateState> state) : state(std::move(state)) {}

    void Wait() override {
        std::unique_lock lock(state->mutex);
        state->waiting = true;
        state->changed.notify_all();
        state->changed.wait(lock, [&] { return !state->closed; });
    }

private:
    std::shared_ptr<RenderingGateState> state;
};

class GatedOutput final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { throw std::runtime_error("the gated test output takes no flips"); }
    std::shared_ptr<AgcDriver::IRenderingWait> CaptureRenderingWait(std::uint32_t) override { return std::make_shared<RenderingGate>(state); }
    void Fail(std::exception_ptr) noexcept override {}

    std::shared_ptr<RenderingGateState> state = std::make_shared<RenderingGateState>();
};

void testStallWatchdogOrder() {
    alignas(8) static std::uint32_t done = 0;
    auto output = std::make_shared<GatedOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    struct GateRelease {
        std::shared_ptr<RenderingGateState> state;
        ~GateRelease() { state->Open(); }
    } release{output->state};
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        std::vector<std::uint32_t> wait{AgcDriver::RenderingWaitPacketHeader, 7, 0, 0};
        submitWords(wait);
        {
            std::unique_lock lock(output->state->mutex);
            check(output->state->changed.wait_for(lock, std::chrono::seconds(5), [&] { return output->state->waiting; }), "queue 0 did not reach the rendering wait");
        }
        auto words = writeWord(done, 1);
        submitWords(words, 0x20);
        awaitRingLine(capture, "[pm4 ring] queue 0x20 order behind queue 0 for event 0x", " has not progressed for 1 s (APS5_STALL_WATCHDOG_SECS): 2 queue(s), up to 16 submissions each, oldest first",
                      "a compute submission held behind queue 0 past APS5_STALL_WATCHDOG_SECS did not dump the rings");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        check(std::atomic_ref<std::uint32_t>(done).load() == 0, "a compute submission passed queue 0 while it was held");
        output->state->Open();
        AgcDriverWaitIdle_nid_postfix();
        lines = capture.RingLines();
    }
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
    checkOneStallDump(lines, done);
}

struct StallPromptGate {
    std::mutex mutex;
    std::condition_variable changed;
    int asked = 0;
    bool waiting = false;
    bool answered = false;
    AgcDriver::DriverDetail::StallChoice answer = AgcDriver::DriverDetail::StallChoice::Wait;
};

StallPromptGate stallPromptGate;

AgcDriver::DriverDetail::StallChoice gatedStallPrompt(const char*) {
    std::unique_lock lock(stallPromptGate.mutex);
    ++stallPromptGate.asked;
    stallPromptGate.waiting = true;
    stallPromptGate.changed.notify_all();
    stallPromptGate.changed.wait(lock, [] { return stallPromptGate.answered; });
    stallPromptGate.waiting = false;
    stallPromptGate.answered = false;
    return stallPromptGate.answer;
}

void answerGatedStallPrompt(AgcDriver::DriverDetail::StallChoice choice) {
    {
        std::lock_guard lock(stallPromptGate.mutex);
        stallPromptGate.answer = choice;
        stallPromptGate.answered = true;
    }
    stallPromptGate.changed.notify_all();
}

void awaitGatedStallPrompt(int count) {
    std::unique_lock lock(stallPromptGate.mutex);
    check(stallPromptGate.changed.wait_for(lock, std::chrono::seconds(5), [&] { return stallPromptGate.waiting && stallPromptGate.asked == count; }), "the stall prompt was not asked on the real clock");
}

int gatedStallPromptCount() {
    std::lock_guard lock(stallPromptGate.mutex);
    return stallPromptGate.asked;
}

template <class Action>
std::future<void> inBackground(Action action) {
    auto promise = std::make_shared<std::promise<void>>();
    auto result = promise->get_future();
    std::thread([promise, action = std::move(action)]() mutable {
        try {
            action();
            promise->set_value();
        } catch (...) {
            promise->set_exception(std::current_exception());
        }
    }).detach();
    return result;
}

void checkDriverLockFree() {
    alignas(8) static std::uint32_t flag = 1;
    auto submitted = inBackground([] {
        auto words = joinPackets({makePacket(0x3c, {0x13, low(&flag), high(&flag), 1, 0xffffffffu, 0x19})});
        submitWords(words, 0x21);
    });
    check(submitted.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "a submission waited for the driver lock while the stall prompt was open");
    submitted.get();
    auto registered = inBackground([] {
        auto output = std::make_shared<GatedOutput>();
        AgcDriverRegisterVideoOutput_nid_postfix(8, output);
        AgcDriverUnregisterVideoOutput_nid_postfix(8, output);
    });
    check(registered.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "a video output registration waited for the driver lock while the stall prompt was open");
    registered.get();
}

void testOrderHoldWake() {
    constexpr std::uint32_t rounds = 32;
    check(AgcDriver::DriverDetail::OrderHoldWait() >= std::chrono::milliseconds(50), "the order-signal test needs APS5_ORDER_HOLD_WAIT_US of 50000 or more, as ctest sets it, so that a held submission released by the fallback wait instead of the wake starts late");
    alignas(8) static std::uint32_t label = 0;
    alignas(8) static std::uint32_t armed = 0;
    alignas(8) static std::uint32_t started = 0;
    alignas(8) static std::uint32_t done = 0;
    alignas(8) static std::uint32_t busy = 0;
    const auto seen = [](std::uint32_t& word, std::uint32_t value) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::atomic_ref<std::uint32_t>(word).load() != value) {
            check(std::chrono::steady_clock::now() < deadline, "a queue did not reach its write in time");
            std::this_thread::yield();
        }
        return std::chrono::steady_clock::now();
    };
    std::vector<double> latencies;
    for (std::uint32_t round = 1; round <= rounds; ++round) {
        std::vector<std::uint32_t> waiting;
        for (std::uint32_t index = 0; index < 4096; ++index) {
            const auto write = writeWord(busy, index);
            waiting.insert(waiting.end(), write.begin(), write.end());
        }
        const auto arm = writeWord(armed, round);
        waiting.insert(waiting.end(), arm.begin(), arm.end());
        const auto wait = makePacket(0x3c, {0x13, low(&label), high(&label), round, 0xffffffffu, 0x19});
        waiting.insert(waiting.end(), wait.begin(), wait.end());
        const auto finish = writeWord(done, round);
        waiting.insert(waiting.end(), finish.begin(), finish.end());
        submitWords(waiting);
        auto release = writeWord(started, round);
        const auto publish = writeWord(label, round);
        release.insert(release.end(), publish.begin(), publish.end());
        submitWords(release, 0x20);
        const auto waitsAt = seen(armed, round);
        const auto startedAt = seen(started, round);
        latencies.push_back(std::chrono::duration<double, std::milli>(startedAt - waitsAt).count());
        AgcDriverWaitIdle_nid_postfix();
        check(std::atomic_ref<std::uint32_t>(done).load() == round, "queue 0 did not pass its wait on the label of the held queue");
    }
    std::sort(latencies.begin(), latencies.end());
    static char reason[200];
    std::snprintf(reason, sizeof(reason), "a held submission started %.3f ms (median) after queue 0 began to wait on its label; the wait must wake it, not the fallback wait", latencies[rounds / 2]);
    std::printf("order-signal: median %.3f ms, largest %.3f ms\n", latencies[rounds / 2], latencies.back());
    if (const char* skip = std::getenv("APS5_SKIP_TIMING_TESTS"); skip != nullptr && skip[0] != '\0' && skip[0] != '0') return;
    check(latencies[rounds / 2] < 5.0, reason);
}

void submitStalledOrderWait(const std::shared_ptr<GatedOutput>& output, std::uint32_t& done) {
    std::vector<std::uint32_t> wait{AgcDriver::RenderingWaitPacketHeader, 7, 0, 0};
    submitWords(wait);
    {
        std::unique_lock lock(output->state->mutex);
        check(output->state->changed.wait_for(lock, std::chrono::seconds(5), [&] { return output->state->waiting; }), "queue 0 did not reach the rendering wait");
    }
    auto words = writeWord(done, 1);
    submitWords(words, 0x20);
}

void testStallPromptLock() {
    using AgcDriver::DriverDetail::StallChoice;
    alignas(8) static std::uint32_t done = 0;
    auto output = std::make_shared<GatedOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    struct GateRelease {
        std::shared_ptr<RenderingGateState> state;
        ~GateRelease() { state->Open(); }
    } release{output->state};
    AgcDriver::DriverDetail::SetStallPresenter(gatedStallPrompt);
    struct AnswerPrompt {
        ~AnswerPrompt() { answerGatedStallPrompt(StallChoice::Wait); }
    } answer;
    {
        CapturedStderr capture;
        submitStalledOrderWait(output, done);
        awaitGatedStallPrompt(1);
        checkDriverLockFree();
        answerGatedStallPrompt(StallChoice::Wait);
        awaitGatedStallPrompt(2);
        checkDriverLockFree();
        check(stallDumpCount(capture) == 1, "the rings were not dumped once for the wait that was kept running");
        check(std::atomic_ref<std::uint32_t>(done).load() == 0, "a compute submission passed queue 0 while its wait was held");
    }
    answerGatedStallPrompt(StallChoice::Quit);
    std::this_thread::sleep_for(std::chrono::seconds(10));
    throw std::runtime_error("the Quit answer did not end the title");
}

void testStallPromptLockUnavailable() {
    using AgcDriver::DriverDetail::StallChoice;
    alignas(8) static std::uint32_t done = 0;
    auto output = std::make_shared<GatedOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(7, output);
    struct GateRelease {
        std::shared_ptr<RenderingGateState> state;
        ~GateRelease() { state->Open(); }
    } release{output->state};
    AgcDriver::DriverDetail::SetStallPresenter(gatedStallPrompt);
    std::vector<std::string> lines;
    {
        CapturedStderr capture;
        submitStalledOrderWait(output, done);
        awaitGatedStallPrompt(1);
        checkDriverLockFree();
        answerGatedStallPrompt(StallChoice::Unavailable);
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        check(gatedStallPromptCount() == 1, "a wait whose message box was unavailable asked again");
        check(stallDumpCount(capture) == 1, "the rings were not dumped once for the wait without a message box");
        check(std::atomic_ref<std::uint32_t>(done).load() == 0, "a compute submission passed queue 0 while its wait was held");
        output->state->Open();
        AgcDriverWaitIdle_nid_postfix();
        lines = capture.RingLines();
    }
    AgcDriver::DriverDetail::SetStallPresenter(nullptr);
    AgcDriverUnregisterVideoOutput_nid_postfix(7, output);
    checkOneStallDump(lines, done);
}

void testRefusedWorkerPriority() {
    alignas(8) static std::uint32_t result = 0;
    auto words = writeWord(result, 91);
    submitWords(words);
    expectFailure([] { AgcDriverWaitIdle_nid_postfix(); }, "refused");
    check(result == 0, "a queue worker whose priority was refused executed its submission");
    expectFailure([] { LibcRunShutdown_nid_postfix(); }, "refused");
}

}

void testUnwrittenUserData() {
    AgcDriver::Registers shader{{0x8c, 0x100}, {0x8d, 0}, {0x240, 0x200}};
    check(AgcDriver::DriverDetail::readUserData(shader, 0x8c) == 0x100 && AgcDriver::DriverDetail::readUserData(shader, 0x240) == 0x200, "a written user data register was not read");
    check(AgcDriver::DriverDetail::readUserData(shader, 0x8d) == 0, "a user data register written as zero was not read");
    check(AgcDriver::DriverDetail::readUserData(shader, 0x95) == 0 && AgcDriver::DriverDetail::readUserData(shader, 0x241) == 0, "an unwritten user data register does not read zero");
    expectFailure([&] { static_cast<void>(AgcDriver::DriverDetail::readRegister(shader, 0x95)); }, "required shader register");
}

template <typename Label>
void publishThroughWait(bool checked) {
    alignas(8) static Label label = 0;
    alignas(8) static std::array<std::uint64_t, 8> payload{};
    std::atomic_ref<Label>(label).store(0, std::memory_order_relaxed);
    payload.fill(0);
    const auto wide = sizeof(Label) == 8;
    const auto packet = wide ? makePacket(0x93, {0x13, low(&label), high(&label), 1u, 0u, 0xffffffffu, 0xffffffffu, 0}) : makePacket(0x3c, {0x13, low(&label), high(&label), 1u, 0xffffffffu, 0});
    std::thread producer([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        payload.fill(0x5a5a5a5a5a5a5a5aull);
        std::atomic_ref<Label>(label).store(1, std::memory_order_release);
    });
    if (checked) {
        AgcDriver::QueueState state;
        execute(state, packet);
    } else {
        while (!AgcDriver::Pm4::WaitSatisfiedUnchecked(packet)) std::this_thread::yield();
    }
    const auto seen = payload;
    producer.join();
    const auto message = std::string(checked ? "WAIT_REG_MEM" : "the unchecked wait") + (wide ? " (64-bit)" : " (32-bit)") + " returned before the data published with its label";
    check(std::all_of(seen.begin(), seen.end(), [](std::uint64_t word) { return word == 0x5a5a5a5a5a5a5a5aull; }), message.c_str());
}

void testWaitRegMemAcquiresPublishedData() {
    publishThroughWait<std::uint32_t>(true);
    publishThroughWait<std::uint64_t>(true);
    publishThroughWait<std::uint32_t>(false);
    publishThroughWait<std::uint64_t>(false);
}

void testWaitRegMemMasking() {
    alignas(8) static std::uint32_t mem32[4] = {0x12345678u, 0x9abcdef0u, 0x55555555u, 0xaaaaaaaau};
    const auto base32 = reinterpret_cast<std::uintptr_t>(&mem32[0]);
    for (std::uint32_t offset = 0; offset < 4; ++offset) {
        const auto misaligned = base32 + offset;
        const auto packet = makePacket(0x3c, {0x13, static_cast<std::uint32_t>(misaligned), static_cast<std::uint32_t>(misaligned >> 32u), 0x12345678u, 0xffffffffu, 0});
        AgcDriver::Pm4::Validate(packet, 0);
        AgcDriver::Pm4::Validate(packet, 0x20);
        const auto decoded = AgcDriver::Pm4::DecodeWait(packet);
        check(decoded.address == base32, "WAIT_REG_MEM did not mask low 2 address bits");
        check(decoded.bytes == 4, "WAIT_REG_MEM awaited bytes mismatch");
        check(AgcDriver::Pm4::WaitSatisfied(packet), "WAIT_REG_MEM satisfied check failed with misaligned address");
        check(AgcDriver::Pm4::WaitSatisfiedUnchecked(packet), "WAIT_REG_MEM satisfied unchecked failed with misaligned address");
    }

    alignas(8) static std::uint64_t mem64[2] = {0x0123456789abcdefull, 0xfedcba9876543210ull};
    const auto base64 = reinterpret_cast<std::uintptr_t>(&mem64[0]);
    for (std::uint32_t offset = 0; offset < 8; ++offset) {
        const auto misaligned = base64 + offset;
        const auto packet = makePacket(0x93, {0x13, static_cast<std::uint32_t>(misaligned), static_cast<std::uint32_t>(misaligned >> 32u), 0x89abcdefu, 0x01234567u, 0xffffffffu, 0xffffffffu, 0});
        AgcDriver::Pm4::Validate(packet, 0);
        AgcDriver::Pm4::Validate(packet, 0x20);
        const auto decoded = AgcDriver::Pm4::DecodeWait(packet);
        check(decoded.address == base64, "WAIT_REG_MEM_64 did not mask low 3 address bits");
        check(decoded.bytes == 8, "WAIT_REG_MEM_64 awaited bytes mismatch");
        check(AgcDriver::Pm4::WaitSatisfied(packet), "WAIT_REG_MEM_64 satisfied check failed with misaligned address");
        check(AgcDriver::Pm4::WaitSatisfiedUnchecked(packet), "WAIT_REG_MEM_64 satisfied unchecked failed with misaligned address");
    }

    const auto misaligned4 = base64 + 4;
    for (std::uint32_t offset = 0; offset < 4; ++offset) {
        const auto misaligned = misaligned4 + offset;
        const auto packet = makePacket(0x93, {0x13, static_cast<std::uint32_t>(misaligned), static_cast<std::uint32_t>(misaligned >> 32u), 0x01234567u, 0, 0xffffffffu, 0, 0});
        AgcDriver::Pm4::Validate(packet, 0);
        AgcDriver::Pm4::Validate(packet, 0x20);
        const auto decoded = AgcDriver::Pm4::DecodeWait(packet);
        check(decoded.address == misaligned4, "WAIT_REG_MEM_64 with zero high mask did not mask to 4-byte alignment");
        check(decoded.bytes == 4, "WAIT_REG_MEM_64 with zero high mask expected 4 awaited bytes");
        check(AgcDriver::Pm4::WaitSatisfied(packet), "WAIT_REG_MEM_64 zero high mask satisfied check failed");
        check(AgcDriver::Pm4::WaitSatisfiedUnchecked(packet), "WAIT_REG_MEM_64 zero high mask unchecked check failed");
    }
}

void waitDrawPipelineIdle() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() != 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void testWaitRegMemPipelineDrain() {
    alignas(8) static std::uint32_t satisfiedTarget = 42;
    alignas(8) static std::uint32_t pendingTarget = 0;
    const auto pendingAddr = reinterpret_cast<std::uintptr_t>(&pendingTarget);

    std::atomic<bool> blockerHold{true};
    std::atomic<bool> blockerStarted{false};
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
        blockerStarted.store(true);
        while (blockerHold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, { {pendingAddr, pendingAddr + 4} });

    while (!blockerStarted.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() == 1, "draw pipeline should have 1 item");

    auto nonOverlappingWords = makePacket(0x3c, {0x13, low(&satisfiedTarget), high(&satisfiedTarget), 42, 0xffffffffu, 0});
    submitWords(nonOverlappingWords, 0);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() < 2 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() >= 2, "non-overlapping wait did not elide pipeline drain");

    blockerHold.store(false);
    AgcDriverWaitIdle_nid_postfix();
    waitDrawPipelineIdle();
    check(AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() == 0, "draw pipeline should be idle");

    std::atomic<bool> blocker2Hold{true};
    std::atomic<bool> blocker2Started{false};
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
        blocker2Started.store(true);
        while (blocker2Hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, { {pendingAddr, pendingAddr + 4} });

    while (!blocker2Started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));

    auto overlappingWords = makePacket(0x3c, {0x13, low(&pendingTarget), high(&pendingTarget), 99, 0xffffffffu, 0});
    submitWords(overlappingWords, 0);

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    check(AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() == 1, "overlapping wait proceeded past drain while pipeline held");

    std::atomic_ref<std::uint32_t>(pendingTarget).store(99);
    blocker2Hold.store(false);

    AgcDriverWaitIdle_nid_postfix();
    waitDrawPipelineIdle();
    check(AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() == 0, "pipeline should be idle after overlapping wait drain");
}

void testWaitRegMem64ZeroHighMaskDrain() {
    alignas(8) static std::uint32_t qword[2] = {42, 0};
    const auto base = reinterpret_cast<std::uintptr_t>(&qword[0]);
    const auto packetAddr = base + 4;
    std::atomic<bool> hold{true};
    std::atomic<bool> started{false};
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
        started.store(true);
        while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, { {base, base + 4} });
    while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    auto words = makePacket(0x93, {0x13, static_cast<std::uint32_t>(packetAddr), static_cast<std::uint32_t>(packetAddr >> 32u), 42, 0, 0xffffffffu, 0, 0});
    submitWords(words, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto outstanding = AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding();
    std::atomic_ref<std::uint32_t>(qword[1]).store(42);
    hold.store(false);
    AgcDriverWaitIdle_nid_postfix();
    check(outstanding == 1, "WAIT_REG_MEM_64 with zero high mask at 4 mod 8 skipped the drain of a pending write to the dword it compares");
}

void testWaitRegMemMisalignedBehindBusyPipeline() {
    alignas(8) static std::uint64_t target = 0;
    alignas(8) static std::uint32_t other = 0;
    static std::uint32_t done = 0;
    const auto base = reinterpret_cast<std::uintptr_t>(&target);
    const auto otherAddr = reinterpret_cast<std::uintptr_t>(&other);
    const std::vector<std::uint32_t> waits[]{
        makePacket(0x3c, {0x13, static_cast<std::uint32_t>(base + 1), static_cast<std::uint32_t>((base + 1) >> 32u), 42, 0xffffffffu, 0}),
        makePacket(0x93, {0x13, static_cast<std::uint32_t>(base + 3), static_cast<std::uint32_t>((base + 3) >> 32u), 42, 0, 0xffffffffu, 0xffffffffu, 0})};
    for (const auto& wait : waits) {
        std::atomic_ref<std::uint64_t>(target).store(0);
        std::atomic_ref<std::uint32_t>(done).store(0);
        std::atomic<bool> hold{true};
        std::atomic<bool> started{false};
        AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
            started.store(true);
            while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }, { {otherAddr, otherAddr + 4} });
        while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto opcode = (wait[0] >> 8u) & 0xffu;
        const auto drainsBefore = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(opcode);
        auto words = joinPackets({wait, writeWord(done, 1)});
        submitWords(words, 0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(opcode) == drainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const bool drained = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(opcode) != drainsBefore;
        std::atomic_ref<std::uint64_t>(target).store(42);
        hold.store(false);
        AgcDriverWaitIdle_nid_postfix();
        waitDrawPipelineIdle();
        check(drained, "unsatisfied misaligned WAIT_REG_MEM behind a busy draw pipeline did not drain it");
        check(std::atomic_ref<std::uint32_t>(done).load() == 1, "misaligned WAIT_REG_MEM behind a busy draw pipeline did not finish");
    }
}

void testPredicatedIndirectBufferKeepsBusyPipeline() {
    alignas(8) static std::uint32_t other = 0;
    alignas(8) static std::uint32_t target = 0;
    static std::uint32_t done = 0;
    const auto otherAddr = reinterpret_cast<std::uintptr_t>(&other);
    const auto targetAddr = reinterpret_cast<std::uintptr_t>(&target);
    std::atomic_ref<std::uint32_t>(target).store(0);
    std::atomic_ref<std::uint32_t>(done).store(0);
    std::atomic<bool> hold{true};
    std::atomic<bool> started{false};
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
        started.store(true);
        while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, { {otherAddr, otherAddr + 4} });
    while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    static std::vector<std::uint32_t> child;
    child = joinPackets({makePacket(0x3c, {0x13, static_cast<std::uint32_t>(targetAddr), static_cast<std::uint32_t>(targetAddr >> 32u), 42, 0xffffffffu, 0}), writeWord(done, 1)});
    const auto indirectDrainsBefore = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3f);
    const auto waitDrainsBefore = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c);
    alignas(16) static std::uint64_t flag[2] = {1, 0};
    const auto call = makePacket(0x3f, {low(child.data()), high(child.data()), static_cast<std::uint32_t>(child.size())}, 1);
    auto words = joinPackets({makePacket(0x20, {0x31100, low(&flag[0]), high(&flag[0])}), call, makePacket(0x20, {0, 0, 0})});
    submitWords(words, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c) == waitDrainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool reachedChild = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c) != waitDrainsBefore;
    const auto indirectDrains = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3f) - indirectDrainsBefore;
    std::atomic_ref<std::uint32_t>(target).store(42);
    hold.store(false);
    AgcDriverWaitIdle_nid_postfix();
    waitDrawPipelineIdle();
    check(reachedChild, "the predicated indirect buffer's unsatisfied WAIT_REG_MEM behind a busy draw pipeline was not reached");
    check(indirectDrains == 0, "a predicated INDIRECT_BUFFER whose predicate is clear of the draw pipeline drained it");
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "the predicated indirect buffer behind a busy draw pipeline did not run");
}

void testRegisterWriteDataKeepsBusyPipeline() {
    alignas(8) static std::uint32_t other = 0;
    alignas(8) static std::uint32_t target = 0;
    static std::uint32_t done = 0;
    const auto otherAddr = reinterpret_cast<std::uintptr_t>(&other);
    const auto targetAddr = reinterpret_cast<std::uintptr_t>(&target);
    std::atomic_ref<std::uint32_t>(target).store(0);
    std::atomic_ref<std::uint32_t>(done).store(0);
    std::atomic<bool> hold{true};
    std::atomic<bool> started{false};
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] {
        started.store(true);
        while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, { {otherAddr, otherAddr + 4} });
    while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto writeDrainsBefore = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x37);
    const auto waitDrainsBefore = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c);
    auto words = joinPackets({makePacket(0x79, {0x342u, 0xc1011882u, 0x6d617266u}, 4), makePacket(0x37, {0x06010000u, 0xc343u, 0u, 0x00000065u}, 4),
                              makePacket(0x3c, {0x13, static_cast<std::uint32_t>(targetAddr), static_cast<std::uint32_t>(targetAddr >> 32u), 42, 0xffffffffu, 0}), writeWord(done, 1)});
    submitWords(words, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c) == waitDrainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool passedMarker = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x3c) != waitDrainsBefore;
    const auto writeDrains = AgcDriver::DriverDetail::DrawPipeline::DrainRequestsByOpcode(0x37) - writeDrainsBefore;
    std::atomic_ref<std::uint32_t>(target).store(42);
    hold.store(false);
    AgcDriverWaitIdle_nid_postfix();
    waitDrawPipelineIdle();
    check(writeDrains == 0, "a WRITE_DATA to a register drained a busy draw pipeline");
    check(passedMarker, "a tag marker with its register WRITE_DATA kept the queue behind a busy draw pipeline from reaching the next packet");
    check(std::atomic_ref<std::uint32_t>(done).load() == 1, "the packets behind a tag marker with its register WRITE_DATA did not run");
}

void testDrawCacheSharedPages() {
    using namespace AgcDriver::DriverDetail;
    using Access = DriverTestAccess;
    constexpr std::size_t PageWords = 1024;
    constexpr std::size_t SharedPages = 64;
    check(Driver::DrawCacheBytes() == std::uint64_t{2} << 20u, "the shared pages test needs APS5_DRAW_CACHE_BYTES=2097152");
    check(Driver::DrawCacheSharedPages(), "draw-cache entries do not share captured pages by default");
    std::vector<std::uint32_t> storage((SharedPages + 2) * PageWords + PageWords);
    const auto aligned = (reinterpret_cast<std::uintptr_t>(storage.data()) + 4095u) / 4096u * 4096u;
    auto* memory = reinterpret_cast<std::uint32_t*>(aligned);
    for (std::size_t index = 0; index < (SharedPages + 1) * PageWords; ++index) memory[index] = static_cast<std::uint32_t>(index * 2654435761u + 1u);
    const auto base = static_cast<std::uint64_t>(aligned);
    const auto capture = [&](std::size_t entry, std::vector<std::pair<std::uint64_t, std::uint64_t>>& runs, std::vector<std::uint32_t>& words) {
        runs.clear();
        words.clear();
        for (std::size_t page = 0; page < SharedPages; ++page) {
            runs.emplace_back(base + page * 4096u, base + (page + 1u) * 4096u);
            words.insert(words.end(), memory + page * PageWords, memory + (page + 1u) * PageWords);
        }
        const auto own = SharedPages * PageWords + (entry % 256u) * 4u;
        runs.emplace_back(base + own * sizeof(std::uint32_t), base + (own + 4u) * sizeof(std::uint32_t));
        words.insert(words.end(), memory + own, memory + own + 4u);
    };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    std::vector<std::uint32_t> words;
    Access::Clear();
    constexpr std::size_t Entries = 40;
    std::vector<std::shared_ptr<DispatchVariant>> kept;
    for (std::size_t entry = 0; entry < Entries; ++entry) {
        capture(entry, runs, words);
        auto variant = Access::Variant(runs, words, true);
        check(variant->words.empty() && variant->chunks.size() == SharedPages + 1u, "a draw-cache variant did not move its captured words into page groups");
        check(Access::Insert(1000 + entry, variant), "a draw-cache entry over shared pages was not kept");
        kept.push_back(std::move(variant));
    }
    for (std::size_t entry = 0; entry < Entries; ++entry) check(Access::Has(1000 + entry), "an entry over pages other entries share was evicted although the distinct bytes fit the budget");
    auto chunks = Driver::Get().DrawCacheChunks();
    check(chunks.chunks == SharedPages + Entries && chunks.references == Entries * (SharedPages + 1u), ("the draw cache did not hold each shared page once: " + std::to_string(chunks.chunks) + " groups, " + std::to_string(chunks.references) + " references").c_str());
    check(Access::Bytes() < (std::uint64_t{1} << 20u), ("forty entries over the same 256 KiB of pages were charged " + std::to_string(Access::Bytes()) + " bytes").c_str());
    const auto entryBytes = static_cast<double>(chunks.referencedBytes) / Entries;
    const auto shared = 1.0 - static_cast<double>(chunks.bytes) / static_cast<double>(chunks.referencedBytes);
    std::printf("draw-cache shared pages: %zu entries, %.1f KiB of captured pages each, %.1f%% of referenced page bytes shared, cache charged %.1f KiB in all (per-entry copies: %.1f KiB)\n", Entries, entryBytes / 1024.0, shared * 100.0, static_cast<double>(Access::Bytes()) / 1024.0, static_cast<double>(chunks.referencedBytes) / 1024.0);
    check(kept[1]->chunks[0] == kept[2]->chunks[0] && kept[1]->chunks[SharedPages] != kept[2]->chunks[SharedPages], "entries did not share the pages they both read, or shared the words only one of them read");
    for (std::size_t entry = 0; entry < Entries; ++entry) check(Access::Validate(*kept[entry]) == EntryOutcome::Equal, "an entry over shared pages did not validate against unchanged memory");
    Access::Erase(1000);
    chunks = Driver::Get().DrawCacheChunks();
    check(Access::Has(1001) && chunks.chunks == SharedPages + Entries - 1u, "evicting one entry dropped pages another entry still references, or kept its own page group");
    check(Access::Validate(*kept[1]) == EntryOutcome::Equal, "an entry no longer validated after another entry over the same pages was evicted");
    const std::weak_ptr<const CapturedChunk> page = kept[1]->chunks[3];
    const std::weak_ptr<const CapturedChunk> own = kept[1]->chunks[SharedPages];
    kept.clear();
    check(!page.expired(), "a page group was freed while cached entries still referenced it");
    Access::Clear();
    chunks = Driver::Get().DrawCacheChunks();
    check(page.expired() && own.expired() && chunks.chunks == 0 && chunks.bytes == 0 && chunks.references == 0 && Access::Bytes() == 0, "the last reference to a page group did not free it");

    capture(0, runs, words);
    auto before = Access::Variant(runs, words, true);
    check(Access::Insert(2000, before) && Access::Validate(*before) == EntryOutcome::Equal, "an entry did not validate against the memory it captured");
    memory[10 * PageWords + 17] ^= 0x40u;
    check(Access::Validate(*before) == EntryOutcome::Differing, "an entry whose page content changed did not miss");
    capture(0, runs, words);
    auto after = Access::Variant(runs, words, true);
    check(Access::Insert(2001, after) && Access::Validate(*after) == EntryOutcome::Equal && Access::Validate(*before) == EntryOutcome::Differing, "after a page changed, the new entry did not hit or the old entry did not miss");
    check(after->chunks[10] != before->chunks[10] && after->chunks[9] == before->chunks[9], "a page whose content changed was shared with the entry that recorded the old content, or an unchanged page was not shared");
    Access::Clear();

    capture(1, runs, words);
    auto reused = Access::Variant(runs, words, true);
    check(Access::Insert(4000, reused), "an entry to reuse was not kept");
    const auto reusedChunks = reused->chunks;
    const std::weak_ptr<const CapturedChunk> reusedPage = reused->chunks[5];
    Access::Erase(4000);
    auto recaptured = Access::Variant(runs, words, true);
    check(Access::Insert(4001, recaptured) && recaptured->chunks[5] != reused->chunks[5], "a page group of an evicted entry stayed in the table");
    check(Access::Insert(4002, reused), "a reused variant was not kept under a new key");
    check(!reusedPage.expired() && reused->chunks == reusedChunks, "inserting a reused variant again swapped the page groups whose words it had already handed out");
    check(Access::Validate(*reused) == EntryOutcome::Equal && Access::Validate(*recaptured) == EntryOutcome::Equal, "a reused variant or the recaptured variant over the same pages did not validate");
    Access::Clear();

    std::size_t privateKept = 0;
    for (std::size_t entry = 0; entry < Entries; ++entry) {
        capture(entry, runs, words);
        auto variant = Access::Variant(runs, words, false);
        static_cast<void>(Access::Insert(3000 + entry, variant));
    }
    for (std::size_t entry = 0; entry < Entries; ++entry) privateKept += Access::Has(3000 + entry) ? 1u : 0u;
    std::printf("draw-cache per-entry copies: %zu of %zu entries kept in the same budget\n", privateKept, Entries);
    check(privateKept < 10, "private copies of the captured pages fit the budget that only shared pages should fit");
    Access::Clear();
}

void testDispatchCacheSharedPages() {
    using namespace AgcDriver::DriverDetail;
    using Access = DriverTestAccess;
    constexpr std::size_t PageWords = 1024;
    constexpr std::size_t SharedPages = 64;
    check(Driver::DispatchCacheBytes() == std::uint64_t{2} << 20u, "the dispatch shared pages test needs APS5_DISPATCH_CACHE_BYTES=2097152");
    check(Driver::DispatchCacheSharedPages(), "dispatch-cache entries do not share captured pages by default");
    std::vector<std::uint32_t> storage((SharedPages + 2) * PageWords + PageWords);
    const auto aligned = (reinterpret_cast<std::uintptr_t>(storage.data()) + 4095u) / 4096u * 4096u;
    auto* memory = reinterpret_cast<std::uint32_t*>(aligned);
    for (std::size_t index = 0; index < (SharedPages + 1) * PageWords; ++index) memory[index] = static_cast<std::uint32_t>(index * 2246822519u + 7u);
    const auto base = static_cast<std::uint64_t>(aligned);
    const auto capture = [&](std::size_t entry, std::vector<std::pair<std::uint64_t, std::uint64_t>>& runs, std::vector<std::uint32_t>& words) {
        runs.clear();
        words.clear();
        for (std::size_t page = 0; page < SharedPages; ++page) {
            runs.emplace_back(base + page * 4096u, base + (page + 1u) * 4096u);
            words.insert(words.end(), memory + page * PageWords, memory + (page + 1u) * PageWords);
        }
        const auto own = SharedPages * PageWords + (entry % 256u) * 4u;
        runs.emplace_back(base + own * sizeof(std::uint32_t), base + (own + 4u) * sizeof(std::uint32_t));
        words.insert(words.end(), memory + own, memory + own + 4u);
    };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    std::vector<std::uint32_t> words;
    Access::ClearDispatch();
    constexpr std::size_t Entries = 40;
    std::vector<std::shared_ptr<DispatchVariant>> kept;
    for (std::size_t entry = 0; entry < Entries; ++entry) {
        capture(entry, runs, words);
        auto variant = Access::DispatchVariantOver(runs, words);
        static_cast<void>(Access::InsertDispatch(5000 + entry, variant));
        kept.push_back(std::move(variant));
    }
    std::size_t sharedKept = 0;
    for (std::size_t entry = 0; entry < Entries; ++entry) sharedKept += Access::HasDispatch(5000 + entry) ? 1u : 0u;
    auto chunks = Driver::Get().DispatchCacheChunks();
    const auto shared = 1.0 - static_cast<double>(chunks.bytes) / static_cast<double>(chunks.referencedBytes);
    std::printf("dispatch-cache shared pages: %zu of %zu entries kept, %llu page groups held for %llu references, %.1f%% of referenced page bytes shared, cache charged %.1f KiB (per-entry copies: %.1f KiB)\n", sharedKept, Entries, static_cast<unsigned long long>(chunks.chunks), static_cast<unsigned long long>(chunks.references), shared * 100.0, static_cast<double>(Access::DispatchBytes()) / 1024.0, static_cast<double>(chunks.referencedBytes) / 1024.0);
    check(sharedKept == Entries, ("only " + std::to_string(sharedKept) + " of 40 dispatch entries over the same 256 KiB of pages were kept in a 2 MiB budget").c_str());
    for (const auto& variant : kept) check(variant->words.empty() && variant->chunks.size() == SharedPages + 1u, "a dispatch-cache variant did not move its captured words into page groups");
    check(chunks.chunks == SharedPages + Entries && chunks.references == Entries * (SharedPages + 1u), ("the dispatch cache did not hold each shared page once: " + std::to_string(chunks.chunks) + " groups, " + std::to_string(chunks.references) + " references").c_str());
    check(Access::DispatchBytes() < (std::uint64_t{1} << 20u), ("forty dispatch entries over the same 256 KiB of pages were charged " + std::to_string(Access::DispatchBytes()) + " bytes").c_str());
    check(kept[1]->chunks[0] == kept[2]->chunks[0] && kept[1]->chunks[SharedPages] != kept[2]->chunks[SharedPages], "dispatch entries did not share the pages they both read, or shared the words only one of them read");
    for (std::size_t entry = 0; entry < Entries; ++entry) check(Access::Validate(*kept[entry]) == EntryOutcome::Equal, "a dispatch entry over shared pages did not validate against unchanged memory");
    capture(1, runs, words);
    auto again = Access::DispatchVariantOver(runs, words);
    check(Access::InsertDispatch(5001, again) && Driver::Get().DispatchCacheChunks().references == chunks.references, "inserting the same capture again under its key added references instead of keeping the entry");
    Access::EraseDispatch(5000);
    chunks = Driver::Get().DispatchCacheChunks();
    check(Access::HasDispatch(5001) && chunks.chunks == SharedPages + Entries - 1u, "evicting one dispatch entry dropped pages another entry still references, or kept its own page group");
    check(Access::Validate(*kept[1]) == EntryOutcome::Equal, "a dispatch entry no longer validated after another entry over the same pages was evicted");
    const std::weak_ptr<const CapturedChunk> page = kept[1]->chunks[3];
    kept.clear();
    again.reset();
    check(!page.expired(), "a page group was freed while cached dispatch entries still referenced it");
    Access::ClearDispatch();
    chunks = Driver::Get().DispatchCacheChunks();
    check(page.expired() && chunks.chunks == 0 && chunks.bytes == 0 && chunks.references == 0 && Access::DispatchBytes() == 0, "the last dispatch reference to a page group did not free it");

    capture(0, runs, words);
    auto before = Access::DispatchVariantOver(runs, words);
    check(Access::InsertDispatch(6000, before) && Access::Validate(*before) == EntryOutcome::Equal, "a dispatch entry did not validate against the memory it captured");
    memory[10 * PageWords + 17] ^= 0x40u;
    check(Access::Validate(*before) == EntryOutcome::Differing, "a dispatch entry whose page content changed did not miss");
    capture(0, runs, words);
    auto after = Access::DispatchVariantOver(runs, words);
    check(Access::InsertDispatch(6000, after), "the recaptured dispatch entry was not kept");
    check(after->chunks[10] != before->chunks[10] && after->chunks[9] == before->chunks[9], "a page whose content changed was shared with the dispatch entry that recorded the old content, or an unchanged page was not shared");
    check(Access::Validate(*after) == EntryOutcome::Equal && Access::Validate(*before) == EntryOutcome::Differing, "after a page changed, the new dispatch variant did not hit or the old one did not miss");
    Access::ClearDispatch();

    std::size_t privateKept = 0;
    for (std::size_t entry = 0; entry < Entries; ++entry) {
        capture(entry, runs, words);
        auto variant = Access::DispatchVariantOver(runs, words, false);
        static_cast<void>(Access::InsertDispatch(7000 + entry, variant));
    }
    for (std::size_t entry = 0; entry < Entries; ++entry) privateKept += Access::HasDispatch(7000 + entry) ? 1u : 0u;
    std::printf("dispatch-cache per-entry copies: %zu of %zu entries kept in the same budget\n", privateKept, Entries);
    check(privateKept < 10, "private copies of the captured pages fit the dispatch budget that only shared pages should fit");
    Access::ClearDispatch();
}

int main(int argc, char** argv) {
    mainStart = std::chrono::steady_clock::now();
    try {
        if (argc == 2 && std::string_view(argv[1]) == "context-reg-rmw") {
            testContextRegRmw();
            std::puts("PM4 CONTEXT_REG_RMW test passed");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "draw-cache-shared-pages") {
            testDrawCacheSharedPages();
            LibcRunShutdown_nid_postfix();
            std::puts("PM4 draw cache shared pages test passed");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "dispatch-cache-shared-pages") {
            testDispatchCacheSharedPages();
            LibcRunShutdown_nid_postfix();
            std::puts("PM4 dispatch cache shared pages test passed");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "rewind-call") {
            testRewindInCalledBuffer();
            LibcRunShutdown_nid_postfix();
            std::puts("PM4 rewind-call test passed");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "failure") {
            testAsyncMemoryFailure();
            std::puts("PM4 asynchronous memory failure propagated to idle, suspend, submit and shutdown");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "shared-gds-pages") {
            AgcDriver::Pm4::RequestImportableGds(true);
            const auto gds = AgcDriver::Pm4::GdsAddress();
            if (!AgcDriver::Pm4::GdsShared()) {
                std::puts("shared memory is unavailable, so the shared GDS mapping is not checked");
                return 77;
            }
            constexpr std::size_t unit = 0x10000;
            const auto covered = (AgcDriver::Pm4::GdsBindingBytes + unit - 1) & ~(unit - 1);
            check(AgcDriver::GuestMemory::Accessible(reinterpret_cast<const void*>(gds), covered, true), "the shared GDS mapping does not cover the whole 64 KiB unit that holds its binding, so a host import of it runs past the end of its file");
            std::puts("PM4 shared GDS pages test passed");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "priority-refused") {
            testRefusedWorkerPriority();
            std::puts("PM4 refused queue worker priority propagated to idle and shutdown");
            return 0;
        }
        const std::pair<const char*, void (*)()> ringModes[]{
            {"ring", testSubmissionRing}, {"ring-dump-record", testSubmissionRingDumpLeavesRecordingOpen}, {"ring-empty", testEmptySubmissionRing}, {"ring-disabled", testDisabledSubmissionRing},
            {"ring-invalid", testInvalidSubmissionRing}, {"ring-report", testSubmissionRingFailureReport}, {"stall-watchdog", testStallWatchdog},
            {"stall-watchdog-invalid", testInvalidStallWatchdog}, {"stall-watchdog-rewind", testStallWatchdogRewind}, {"stall-watchdog-order", testStallWatchdogOrder}, {"order-signal", testOrderHoldWake}, {"order-hold-wait-invalid", testInvalidOrderHoldWait}, {"order-hold-wait-zero", testInvalidOrderHoldWait}, {"stall-clock", testStallClock}, {"stall-stale", testStallStale}, {"ring-words", testSubmissionRingWords}, {"ring-words-invalid", testInvalidSubmissionRingWords}, {"ring-oversized", testOversizedSubmissionRing}, {"stall-prompt-invalid", testInvalidStallPrompt}, {"stall-prompt-off", testStallPromptOff}, {"stall-prompt-zero", testStallPromptOff}, {"stall-prompt-rearm", testStallPromptRearm}, {"stall-prompt-real", testStallPromptRealPath}, {"stall-prompt-reentry", testStallPromptOneAtATime}, {"stall-prompt-quit", testStallPromptQuit}, {"stall-prompt-lock", testStallPromptLock}, {"stall-prompt-lock-unavailable", testStallPromptLockUnavailable}, {"rewind-trace", testRewindTailTrace}, {"rewind-copy", testRewindControlCopy}, {"rewind-size", testRewindSize}, {"written-label-thread", testWrittenLabelPolledAcrossThreads}, {"written-label-alignment-one-dword", testLabelWrittenWithAlignmentOne<4>}, {"written-label-alignment-one-qword", testLabelWrittenWithAlignmentOne<8>}, {"write-data-label-second-dword", testWriteDataPublishesEachDword<2>}, {"write-data-label-third-dword", testWriteDataPublishesEachDword<3>}, {"unreadable-label-trace", testUnreadableLabelTrace}};
        if (argc == 2 && std::string(argv[1]) == "ring-report-heap") {
#ifdef _WIN32
            testSubmissionRingFailureReportHeap();
            LibcRunShutdown_nid_postfix();
            std::puts("PM4 ring-report-heap test passed");
            return 0;
#else
            std::puts("the C runtime heap trap needs ucrtbase.dll");
            return 77;
#endif
        }
        for (const auto& [mode, test] : ringModes) {
            if (argc != 2 || std::string(argv[1]) != mode) continue;
            test();
            LibcRunShutdown_nid_postfix();
            std::printf("PM4 %s test passed\n", mode);
            return 0;
        }
        testCatalog();
        testLodStatsSkipped();
        testPrimeUtcl2();
        testNopPad();
        testWorkloadNopPayloadsIgnored();
        testRewindPayloadBits();
        testWriteChangedKeepsUntouchedBytes();
        testWriteChangedChunksOfEveryDensity();
        testWriteChangedStoresExactlyTheChangedRuns();
        testWriteChangedKeepingGuestKeepsCpuWrites();
        testWriteChangedCommittedLeavesCpuPages();
        testWriteChangedCommittedDuringCpuWrites();
        for (const std::size_t unchanged : {1u, 8u}) testWriteChangedCommittedStopsAtUnchangedWord(unchanged);
        testWriteChangedCommittedKeepsWordAtEdge(4, 0x309765b70);
        testWriteChangedCommittedKeepsWordAtEdge(6, 0x409764a70);
        testRegisters();
        testValidationMessages();
        testContextRegRmw();
        testRegisterFile();
        testContextAndBases();
        testIndexedDraw();
        testGcnIndexOffset();
        testAutoDraw();
        testIndirectDrawRange();
        testIndirectDraw();
        testMultiDrawStartIndex();
        testMultiDrawUnusedFields();
        testEmptyRegisterRange();
        testIndexAttributesIndirect();
        testMemory();
        testImmediateHighDword();
        testTraceRegisterWrites();
        testTagMarkers();
        testRegisterWriteDataDoesNotDrain();
        testUserDataWriters();
        testCopies();
        testDmaGdsAddressControls();
        testMemoryCopyDecode();
        testMemorySynchronization();
        testLabelLoadWidths();
        testLabelReadRejections();
        testConditionalValidation();
        testConditionReadSynchronization();
        testEventWrite();
        testReleaseMemDataSelects();
        testGcnReleaseMemSystemCounter();
        testNopWithUnwrittenPayload();
        testGcnCalledBufferPacketForms();
        testGcnIndirectDrawLocations();
        testGcnReachedBufferLowering();
        testAcquireMem();
        testConditionalWrite();
        testConditionalWriteSubmission();
        testConditionalWriteRegisters();
        testPredication();
        testUnwrittenUserData();
        testDriverSubmission();
        testRegisterListsReadAtSubmission();
        testRegisterListLookup();
        testRegisterListReplace();
        testManyRegisterListsReadAtSubmission();
        testInvalidRegisterListEntries();
        testPartlyUpdatedRegisterListSkipsOnlyItsInvalidEntries();
        testRegisterListReadAgainAtExecution();
        testIndexAttributesReadAtExecution();
        testPredicatedSubmission();
        testPredicatedNopIgnoresPredicate();
        testConditionalSubmission();
        testRejectionReportUsesTheSubmissionQueue();
        testSuspendPointWritesQueuedLabels();
        testMemSemaphore();
        testNopPadSubmission();
        testBranchSubmission();
        testWaitRegMemMasking();
        testWaitRegMemAcquiresPublishedData();
        testWaitRegMemPipelineDrain();
        testWaitRegMem64ZeroHighMaskDrain();
        testWaitRegMemMisalignedBehindBusyPipeline();
        testPredicatedIndirectBufferKeepsBusyPipeline();
        testRegisterWriteDataKeepsBusyPipeline();
        LibcRunShutdown_nid_postfix();
        std::puts("PM4 catalog, registers, state, memory, conditional execution and submission tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
