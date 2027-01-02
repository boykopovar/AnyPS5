#include "prx/libc/include/general/LogMacros.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/DriverMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderPreparation.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderPreparationScope.hpp"
#include "CompiledVariant.hpp"
#include "ShaderDiskCache.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cerrno>
#include <set>
#include <condition_variable>
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <span>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <new>
#include <limits>
#include <atomic>
#include <pthread.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <unordered_map>
#include "Optimization/ShaderStageInputInfo.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/RegistrationPreparationBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include <spirv/unified1/spirv.hpp>
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"

namespace AgcDriver::DriverDetail {


namespace {

void DrainShaderWrites(std::uint64_t address, std::size_t bytes) {
    if (!DrawPipeline::Active()) return;
    auto& pipeline = DrawPipeline::Queue0();
    if (pipeline.Busy() && pipeline.Overlaps(address, bytes)) pipeline.Drain(DrawPipeline::DrainReason::Capture, 0x100, "shader_code");
}

}

std::shared_ptr<const ShaderSnapshot> ReadRawShader(std::uint64_t address, const std::shared_ptr<const ShaderSnapshot>& retained) {
    static std::mutex cacheMutex;
    static auto& cache = *new std::list<std::shared_ptr<const ShaderSnapshot>>;
    static std::size_t cacheBytes = 0;
    const auto lockCache = [&] {
        std::unique_lock lock(cacheMutex, std::defer_lock);
        if (GuestMemory::RefusingWaits()) {
            if (!lock.try_lock()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
        } else {
            lock.lock();
        }
        return lock;
    };
    std::shared_ptr<const ShaderSnapshot> cached = retained != nullptr && retained->codeAddress == address && retained->header.empty() && !retained->code.empty() ? retained : nullptr;
    if (cached == nullptr) {
        auto lock = lockCache();
        const auto found = std::find_if(cache.begin(), cache.end(), [address](const auto& entry) { return entry->codeAddress == address; });
        if (found != cache.end()) cached = *found;
    }
    if (cached) {
        const auto code = std::as_bytes(std::span(cached->code));
        DrainShaderWrites(address, code.size());
        GuestMemory::FlushGpuWrites(address, code.size());
        if (GuestMemory::CompareMapped(address, code) == GuestMemory::Compare::Equal) {
            auto lock = lockCache();
            const auto found = std::find(cache.begin(), cache.end(), cached);
            if (found != cache.end()) cache.splice(cache.begin(), cache, found);
            return cached;
        }
    }
    GuestMemory::CheckRange(reinterpret_cast<const void*>(address), sizeof(std::uint32_t), 256);
    constexpr std::size_t limit = 1024 * 1024;
    const auto ranges = GuestMemory::CommittedRanges(address, limit);
    std::uint64_t end = address;
    for (const auto& range : ranges) {
        if (range.first != end) break;
        end = range.second;
    }
    const auto available = static_cast<std::size_t>(end - address) / sizeof(std::uint32_t);
    ShaderSnapshot snapshot{address, 0, 0, {}, {}};
    while (snapshot.code.size() < available) {
        const auto previous = snapshot.code.size();
        snapshot.code.resize(std::min(available, std::max<std::size_t>(64, previous * 2)));
        DrainShaderWrites(address + previous * sizeof(std::uint32_t), (snapshot.code.size() - previous) * sizeof(std::uint32_t));
        GuestMemory::Read(address + previous * sizeof(std::uint32_t),
            std::as_writable_bytes(std::span(snapshot.code.Mutable()).subspan(previous)), alignof(std::uint32_t));
        try {
            const auto decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(snapshot.code);
            if (const auto tail = ShaderRecompiler::FindUserDataTail(decoded, 0u, 106u)) snapshot.userDataTailRegister = tail->userDataRegister;
            const auto& last = decoded.instructions.back();
            snapshot.code.resize(last.programCounter / sizeof(std::uint32_t) + last.wordCount);
            auto result = std::make_shared<const ShaderSnapshot>(std::move(snapshot));
            auto lock = lockCache();
            const auto found = std::find_if(cache.begin(), cache.end(), [address](const auto& entry) { return entry->codeAddress == address; });
            if (found != cache.end()) {
                if ((*found)->code == result->code) {
                    result = *found;
                    cache.splice(cache.begin(), cache, found);
                    return result;
                }
                cacheBytes -= (*found)->code.size() * sizeof(std::uint32_t);
                cache.erase(found);
            }
            const auto bytes = result->code.size() * sizeof(std::uint32_t);
            while (!cache.empty() && (cache.size() >= 4096 || cacheBytes + bytes > 64 * 1024 * 1024)) {
                cacheBytes -= cache.back()->code.size() * sizeof(std::uint32_t);
                cache.pop_back();
            }
            cache.push_front(result);
            cacheBytes += bytes;
            return result;
        } catch (const std::out_of_range&) {
            if (snapshot.code.size() == available) break;
        }
    }
    throw std::runtime_error("AGC driver: raw shader program has no reachable end within mapped code or the size limit");
}

std::shared_ptr<const ShaderSnapshot> ReadUserDataTailContinuation(std::span<const std::uint32_t> code, std::uint32_t userDataBase, std::span<const std::uint32_t> userData) {
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    const auto tail = ShaderRecompiler::FindUserDataTail(program, userDataBase, static_cast<std::uint32_t>(userData.size()));
    if (!tail) return nullptr;
    const auto slot = tail->userDataRegister - userDataBase;
    const auto high = tail->constantHigh ? *tail->constantHigh : userData[slot + 1u];
    const auto address = userData[slot] | (static_cast<std::uint64_t>(high) << 32u);
    require(address != 0 && (address & 3u) == 0u, "user-data tail continuation address is null or not dword aligned");
    return ReadRawShader(address);
}

std::shared_ptr<const ShaderSnapshot> ProgramSnapshot(const ShaderRegistry& shaders, std::uint64_t address, std::initializer_list<std::uint8_t> types) {
    if (auto registered = RegisteredProgram(shaders, address, types)) return registered;
    return ReadRawShader(address);
}

namespace {
std::atomic<bool> rawGraphicsDrawn{false};
std::mutex rawGraphicsMutex;
std::map<std::uint64_t, std::uint64_t>& rawGraphicsRanges = *new std::map<std::uint64_t, std::uint64_t>;
}

void NoteRawGraphicsDraw(const ShaderSnapshot& snapshot) {
    if (snapshot.rawGraphicsNoted->load(std::memory_order_acquire)) return;
    auto begin = snapshot.codeAddress;
    auto end = snapshot.codeAddress + snapshot.code.size() * sizeof(std::uint32_t);
    {
        std::lock_guard lock(rawGraphicsMutex);
        auto next = rawGraphicsRanges.upper_bound(begin);
        if (next != rawGraphicsRanges.begin() && std::prev(next)->second >= begin) {
            const auto previous = std::prev(next);
            begin = previous->first;
            end = std::max(end, previous->second);
            rawGraphicsRanges.erase(previous);
        }
        while (next != rawGraphicsRanges.end() && next->first <= end) {
            end = std::max(end, next->second);
            next = rawGraphicsRanges.erase(next);
        }
        rawGraphicsRanges.emplace(begin, end);
    }
    snapshot.rawGraphicsNoted->store(true, std::memory_order_release);
    rawGraphicsDrawn.store(true, std::memory_order_relaxed);
}

bool RawGraphicsDrawn() {
    return rawGraphicsDrawn.load(std::memory_order_relaxed);
}

bool RawGraphicsDrawnIn(std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) return false;
    std::lock_guard lock(rawGraphicsMutex);
    const auto next = rawGraphicsRanges.lower_bound(end);
    return next != rawGraphicsRanges.begin() && std::prev(next)->second > begin;
}

namespace {

std::unique_lock<std::mutex> LockPreparation(std::mutex& mutex) {
    std::unique_lock lock(mutex, std::defer_lock);
    if (!GuestMemory::RefusingWaits()) lock.lock();
    else if (!lock.try_lock()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    return lock;
}

void AwaitRegisteredPreparation(PreparedShaders& prepared, std::unique_lock<std::mutex>& lock) {
    if (prepared.pending && GuestMemory::RefusingWaits()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    if (prepared.pending) GuestMemory::NoteWaitPoint();
    if (prepared.pending) PrioritizeRegistrationPreparation(prepared);
    const HostStall::Scope stall(prepared.pending);
    prepared.settled.wait(lock, [&] { return !prepared.pending; });
    if (prepared.failure != nullptr) std::rethrow_exception(prepared.failure);
}

bool RegisteredPreparationFailed(const ShaderSnapshot& snapshot) {
    std::lock_guard lock(snapshot.prepared->mutex);
    return snapshot.prepared->failure != nullptr;
}

bool CommittedAbi(const ShaderSnapshot& snapshot, std::span<const std::uint64_t> key) {
    std::unique_lock lock(snapshot.prepared->mutex);
    AwaitRegisteredPreparation(*snapshot.prepared, lock);
    return std::ranges::any_of(snapshot.prepared->registeredAbis, [&](const auto& abi) { return std::ranges::equal(abi, key); });
}

std::optional<std::vector<std::weak_ptr<const ShaderSnapshot>>> CommittedGraphicsAbi(const ShaderSnapshot& owner, std::span<const std::uint64_t> key, const std::shared_ptr<const ShaderRegistry>& registry) {
    std::unique_lock lock(owner.prepared->mutex);
    AwaitRegisteredPreparation(*owner.prepared, lock);
    const auto& abis = owner.prepared->graphicsAbis;
    const auto found = std::ranges::find_if(abis, [&](const auto& abi) { return std::ranges::equal(abi.key, key) && abi.registry.lock() == registry; });
    if (found == abis.end()) return std::nullopt;
    return found->stages;
}

bool RectListFrontStage(const ShaderSnapshot& snapshot) {
    if (snapshot.type == 3 || snapshot.type == 4 || snapshot.type == 5 || snapshot.type == 6 || snapshot.type == 7) return false;
    if (snapshot.registeredState == nullptr) return true;
    const auto stages = snapshot.registeredState->context.find(0x2d5u);
    return stages == snapshot.registeredState->context.end() || (stages->second & 0x24u) == 0u;
}

bool CommittedLink(const ShaderSnapshot& front, const std::shared_ptr<const ShaderSnapshot>& fragment, std::uint32_t primitiveType, bool allowRectangle) {
    if ((primitiveType == 7 || primitiveType == 17) && allowRectangle) return false;
    std::unique_lock lock(front.prepared->mutex);
    AwaitRegisteredPreparation(*front.prepared, lock);
    const auto& fragments = front.prepared->fragments;
    if (front.prepared->rectangleRequested || std::ranges::any_of(fragments, [](const auto& entry) { return entry.expired(); })) return false;
    return fragment == nullptr || std::ranges::any_of(fragments, [&](const auto& entry) { return entry.lock() == fragment; });
}

}

bool ProgramUsesWorkgroup(const ShaderSnapshot& snapshot, std::size_t codeOffset) {
    constexpr std::uint8_t Unknown = 0, Unused = 1, Used = 2;
    if (codeOffset == 0) {
        const auto cached = snapshot.workgroupUse->load(std::memory_order_acquire);
        if (cached != Unknown) return cached == Used;
    }
    const auto decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(std::span(snapshot.code).subspan(codeOffset));
    const bool used = std::any_of(decoded.instructions.begin(), decoded.instructions.end(), [](const auto& instruction) {
        return instruction.family == ShaderRecompiler::RdnaInstructionFamily::DS || instruction.op == ShaderRecompiler::RdnaOpcode::SBarrier;
    });
    if (codeOffset == 0) snapshot.workgroupUse->store(used ? Used : Unused, std::memory_order_release);
    return used;
}

namespace {

bool readOnlyMemoryOp(ShaderRecompiler::RdnaOpcode op) {
    using Op = ShaderRecompiler::RdnaOpcode;
    switch (op) {
        case Op::SLoadDword:
        case Op::SLoadDwordx2:
        case Op::SLoadDwordx4:
        case Op::SLoadDwordx8:
        case Op::SLoadDwordx16:
        case Op::BufferLoadFormatX:
        case Op::BufferLoadFormatXy:
        case Op::BufferLoadFormatXyz:
        case Op::BufferLoadFormatXyzw:
        case Op::BufferLoadDword:
        case Op::BufferLoadDwordx2:
        case Op::BufferLoadDwordx4:
        case Op::ImageSample:
        case Op::ImageSampleLz:
        case Op::ImageSampleBCl:
        case Op::ImageSampleBClO:
        case Op::ImageSampleBO:
        case Op::ImageSampleC:
        case Op::ImageSampleCB:
        case Op::ImageSampleCBCl:
        case Op::ImageSampleCBClO:
        case Op::ImageSampleCBO:
        case Op::ImageSampleCCl:
        case Op::ImageSampleCClO:
        case Op::ImageSampleCD:
        case Op::ImageSampleCDCl:
        case Op::ImageSampleCDClO:
        case Op::ImageSampleCDO:
        case Op::ImageSampleCL:
        case Op::ImageSampleCLzO:
        case Op::ImageSampleCLO:
        case Op::ImageSampleCO:
        case Op::ImageSampleCl:
        case Op::ImageSampleClO:
        case Op::ImageSampleD:
        case Op::ImageSampleDCl:
        case Op::ImageSampleDO:
        case Op::ImageSampleLzO:
        case Op::ImageSampleO:
        case Op::ImageSampleCd:
        case Op::ImageSampleCdCl:
        case Op::ImageSampleCCd:
        case Op::ImageSampleCCdCl:
        case Op::ImageSampleCdO:
        case Op::ImageSampleCdClO:
        case Op::ImageSampleCCdO:
        case Op::ImageSampleCCdClO:
        case Op::ImageSampleDG16:
        case Op::ImageSampleDClG16:
        case Op::ImageSampleCDG16:
        case Op::ImageSampleCDClG16:
        case Op::ImageSampleDOG16:
        case Op::ImageSampleDClOG16:
        case Op::ImageSampleCDOG16:
        case Op::ImageSampleCDClOG16:
        case Op::ImageSampleCdG16:
        case Op::ImageSampleCdClG16:
        case Op::ImageSampleCCdG16:
        case Op::ImageSampleCCdClG16:
        case Op::ImageSampleCdOG16:
        case Op::ImageSampleCdClOG16:
        case Op::ImageSampleCCdOG16:
        case Op::ImageSampleCCdClOG16:
        case Op::ImageLoad:
        case Op::ImageGetResinfo:
        case Op::SBufferLoadDword:
        case Op::SBufferLoadDwordx2:
        case Op::SBufferLoadDwordx4:
        case Op::SBufferLoadDwordx8:
        case Op::SBufferLoadDwordx16:
        case Op::SScratchLoadDword:
        case Op::SScratchLoadDwordx2:
        case Op::SScratchLoadDwordx4:
        case Op::BufferLoadUbyte:
        case Op::BufferLoadSbyte:
        case Op::BufferLoadUshort:
        case Op::BufferLoadSshort:
        case Op::BufferLoadDwordx3:
        case Op::BufferLoadUbyteD16:
        case Op::BufferLoadUbyteD16Hi:
        case Op::BufferLoadSbyteD16:
        case Op::BufferLoadSbyteD16Hi:
        case Op::BufferLoadShortD16:
        case Op::BufferLoadShortD16Hi:
        case Op::TbufferLoadFormatX:
        case Op::TbufferLoadFormatXy:
        case Op::TbufferLoadFormatXyz:
        case Op::TbufferLoadFormatXyzw:
        case Op::TbufferLoadFormatD16X:
        case Op::TbufferLoadFormatD16Xy:
        case Op::TbufferLoadFormatD16Xyz:
        case Op::TbufferLoadFormatD16Xyzw:
        case Op::BufferLoadFormatD16X:
        case Op::BufferLoadFormatD16Xy:
        case Op::BufferLoadFormatD16Xyz:
        case Op::BufferLoadFormatD16Xyzw:
        case Op::BufferLoadFormatD16HiX:
        case Op::FlatLoadUbyte:
        case Op::FlatLoadSbyte:
        case Op::FlatLoadUshort:
        case Op::FlatLoadSshort:
        case Op::FlatLoadDword:
        case Op::FlatLoadDwordx2:
        case Op::FlatLoadDwordx3:
        case Op::FlatLoadDwordx4:
        case Op::GlobalLoadDwordAddtid:
        case Op::FlatLoadUbyteD16:
        case Op::FlatLoadUbyteD16Hi:
        case Op::FlatLoadSbyteD16:
        case Op::FlatLoadSbyteD16Hi:
        case Op::FlatLoadShortD16:
        case Op::FlatLoadShortD16Hi:
        case Op::ImageGetLod:
        case Op::ImageLoadMip:
        case Op::ImageLoadPck:
        case Op::ImageLoadPckSgn:
        case Op::ImageLoadMipPck:
        case Op::ImageLoadMipPckSgn:
        case Op::ImageLoadBy2:
        case Op::ImageLoadBy4:
        case Op::ImageLoadMipBy2:
        case Op::ImageLoadMipBy4:
        case Op::ImageLoadPck2:
        case Op::ImageLoadPck4:
        case Op::ImageLoadMipPck2:
        case Op::ImageLoadMipPck4:
        case Op::ImageMsaaLoad:
        case Op::ImageGather4Lz:
        case Op::ImageGather4C:
        case Op::ImageGather4CLz:
        case Op::ImageGather4LzO:
        case Op::ImageGather4CO:
        case Op::ImageGather4CLzO:
        case Op::ImageGather4h:
        case Op::ImageGather4hPck:
        case Op::ImageGather8hPck:
        case Op::ImageGather4:
        case Op::ImageGather4B:
        case Op::ImageGather4BCl:
        case Op::ImageGather4BClO:
        case Op::ImageGather4BO:
        case Op::ImageGather4Cl:
        case Op::ImageGather4ClO:
        case Op::ImageGather4CB:
        case Op::ImageGather4CBCl:
        case Op::ImageGather4CBClO:
        case Op::ImageGather4CBO:
        case Op::ImageGather4CCl:
        case Op::ImageGather4CClO:
        case Op::ImageGather4CL:
        case Op::ImageGather4CLO:
        case Op::ImageGather4L:
        case Op::ImageGather4LO:
        case Op::ImageGather4O:
        case Op::ImageBvhIntersectRay:
        case Op::SGl1Inv:
        case Op::SDcacheInv:
        case Op::SDcacheWb:
        case Op::SMemtime:
        case Op::SMemrealtime:
        case Op::SDcacheDiscard:
        case Op::SDcacheDiscardX2:
        case Op::BufferGl0Inv:
        case Op::BufferGl1Inv:
        return true;
    default:
        return false;
    }
}

bool decodedWritesMemory(std::span<const std::uint32_t> code) {
    using Family = ShaderRecompiler::RdnaInstructionFamily;
    using Op = ShaderRecompiler::RdnaOpcode;
    try {
        const auto decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
        return std::any_of(decoded.instructions.begin(), decoded.instructions.end(), [](const auto& instruction) {
            switch (instruction.family) {
            case Family::MUBUF: case Family::MTBUF: case Family::FLAT: case Family::MIMG: case Family::SMEM:
                return !readOnlyMemoryOp(instruction.op);
            case Family::DS:
                return instruction.gds || instruction.op == Op::DsGwsInit || instruction.op == Op::DsGwsBarrier || instruction.op == Op::DsGwsSemaV || instruction.op == Op::DsGwsSemaP || instruction.op == Op::DsGwsSemaBr || instruction.op == Op::DsGwsSemaReleaseAll || instruction.op == Op::DsOrderedCount || instruction.op == Op::DsAppend || instruction.op == Op::DsConsume;
            case Family::Unknown:
                return true;
            default:
                return instruction.op == Op::SSetpcB64 || instruction.op == Op::SSwappcB64 || instruction.op == Op::SRfeB64;
            }
        });
    } catch (const std::exception&) {
        return true;
    }
}

}

bool ProgramWritesMemory(const ShaderSnapshot& snapshot, std::size_t codeOffset) {
    constexpr std::uint8_t Unknown = 0, Reads = 1, Writes = 2;
    if (codeOffset == 0) {
        const auto cached = snapshot.memoryWrites->load(std::memory_order_acquire);
        if (cached != Unknown) return cached == Writes;
    }
    if (codeOffset > snapshot.code.size()) return true;
    const bool writes = decodedWritesMemory(std::span(snapshot.code).subspan(codeOffset));
    if (codeOffset == 0) snapshot.memoryWrites->store(writes ? Writes : Reads, std::memory_order_release);
    return writes;
}

std::uint32_t PositionExportLayout(const ShaderSnapshot* snapshot, std::size_t codeOffset, std::span<const std::uint32_t> code, std::uint32_t paClVsOutCntl, const ShaderSnapshot* continuation) {
    constexpr std::uint8_t Unknown = 0, Unused = 1, Used = 2;
    const auto bits = paClVsOutCntl & Graphics::PositionExportLayoutBits;
    if (bits == 0) return 0;
    if (continuation != nullptr && PositionExportLayout(continuation, 0, continuation->code, bits) != 0) return bits;
    const bool cached = snapshot != nullptr && codeOffset == 0;
    if (cached) {
        const auto use = snapshot->positionVectorUse->load(std::memory_order_acquire);
        if (use != Unknown) return use == Used ? bits : 0;
    }
    bool used = true;
    try {
        const auto decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
        used = std::any_of(decoded.instructions.begin(), decoded.instructions.end(), [](const auto& instruction) {
            return instruction.family == ShaderRecompiler::RdnaInstructionFamily::EXP && instruction.exportTarget >= 0x0du && instruction.exportTarget <= 0x0fu && instruction.exportEnableMask != 0;
        });
    } catch (const std::invalid_argument&) {
    } catch (const ShaderRecompiler::UnsupportedInstructionError& error) {
        if (std::strstr(error.what(), "opcode is not implemented") == nullptr) throw;
    }
    if (cached) snapshot->positionVectorUse->store(used ? Used : Unused, std::memory_order_release);
    return used ? bits : 0;
}


bool VertexWorkgroupRequired(const QueueState& queue, const ShaderRegistry& registry) {
    Graphics::NoteRegisterRead(Graphics::RegisterBank::Context, 0x2d5);
    const auto routing = queue.context.find(0x2d5);
    if (routing == queue.context.end() || (routing->second & 0x02002024u) != 0x2000u) return false;
    Graphics::NoteRegisterRead(Graphics::RegisterBank::Shader, 0xc8);
    Graphics::NoteRegisterRead(Graphics::RegisterBank::Shader, 0xc9);
    const auto low = queue.shader.find(0xc8);
    const auto high = queue.shader.find(0xc9);
    if (low == queue.shader.end() || high == queue.shader.end()) return false;
    require((high->second & ~0xffu) == 0, "reserved graphics program address bits are set");
    const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second) << 40u);
    const auto snapshot = ProgramSnapshot(registry, address, {2});
    require((address - snapshot->codeAddress) % sizeof(std::uint32_t) == 0, "graphics entry point is not dword aligned");
    const auto offset = (address - snapshot->codeAddress) / sizeof(std::uint32_t);
    if (!snapshot->header.empty()) return snapshot->type == 2 && ProgramUsesWorkgroup(*snapshot, offset);
    if (!snapshot->userDataTailRegister) return ProgramUsesWorkgroup(*snapshot, offset);
    Graphics::NoteRegisterRead(Graphics::RegisterBank::Shader, 0x8b);
    const auto resources = queue.shader.find(0x8b);
    const auto rsrc2 = resources == queue.shader.end() ? 0u : resources->second;
    const auto count = ((rsrc2 >> 1u) & 0x1fu) | (((rsrc2 >> 27u) & 1u) << 5u);
    require(count <= 32, "graphics user SGPR count exceeds the register bank");
    std::vector<std::uint32_t> userData;
    for (std::uint32_t index = 0; index < count; ++index) {
        Graphics::NoteRegisterRead(Graphics::RegisterBank::Shader, 0x8c + index);
        const auto found = queue.shader.find(0x8c + index);
        userData.push_back(found == queue.shader.end() ? 0u : found->second);
    }
    const auto continuation = ReadUserDataTailContinuation(std::span(snapshot->code).subspan(offset), 8u, userData);
    return ProgramUsesWorkgroup(*snapshot, offset) || (continuation != nullptr && ProgramUsesWorkgroup(*continuation, 0u));
}

struct ShaderPreparationTransaction::State {
    struct Change {
        std::shared_ptr<PreparedShaders> destination;
        PreparedShaderState prepared;
        bool edited = false;
        std::size_t baseEntries = 0;
        std::size_t baseAbis = 0;
    };
    static std::mutex writers;
    static thread_local State* active;
    std::unique_lock<std::mutex> lock{writers, std::defer_lock};
    std::map<PreparedShaders*, Change> changes;
    bool failed = false;

    void Hold() {
        if (!lock.owns_lock()) lock.lock();
    }
};

std::mutex ShaderPreparationTransaction::State::writers;
thread_local ShaderPreparationTransaction::State* ShaderPreparationTransaction::State::active = nullptr;

ShaderPreparationTransaction::ShaderPreparationTransaction() {
    if (State::active == nullptr) {
        state = std::make_unique<State>();
        State::active = state.get();
    }
    root = State::active;
}

ShaderPreparationTransaction::~ShaderPreparationTransaction() {
    if (!committed) root->failed = true;
    if (state != nullptr) State::active = nullptr;
}

PreparedShaderState& ShaderPreparationTransaction::Edit(const ShaderSnapshot& snapshot) {
    require(!committed, "shader preparation transaction is already committed");
    if (!root->lock.owns_lock()) {
        std::unique_lock prepared(snapshot.prepared->mutex);
        AwaitRegisteredPreparation(*snapshot.prepared, prepared);
    }
    root->Hold();
    auto& changes = root->changes;
    const auto found = changes.find(snapshot.prepared.get());
    if (found != changes.end()) {
        found->second.edited = true;
        return found->second.prepared;
    }
    std::unique_lock lock(snapshot.prepared->mutex);
    AwaitRegisteredPreparation(*snapshot.prepared, lock);
    return changes.emplace(snapshot.prepared.get(), State::Change{snapshot.prepared, *snapshot.prepared, true, snapshot.prepared->entries.size(), snapshot.prepared->registeredAbis.size()}).first->second.prepared;
}

const PreparedShaderState& ShaderPreparationTransaction::Read(const ShaderSnapshot& snapshot) const {
    require(!committed, "shader preparation transaction is already committed");
    if (!root->lock.owns_lock()) {
        std::unique_lock prepared(snapshot.prepared->mutex);
        AwaitRegisteredPreparation(*snapshot.prepared, prepared);
    }
    root->Hold();
    auto& changes = root->changes;
    const auto found = changes.find(snapshot.prepared.get());
    if (found != changes.end()) return found->second.prepared;
    std::unique_lock lock(snapshot.prepared->mutex);
    AwaitRegisteredPreparation(*snapshot.prepared, lock);
    return changes.emplace(snapshot.prepared.get(), State::Change{snapshot.prepared, *snapshot.prepared, false, snapshot.prepared->entries.size(), snapshot.prepared->registeredAbis.size()}).first->second.prepared;
}

bool ShaderPreparationTransaction::Tracks(const ShaderSnapshot& snapshot) const {
    return root->changes.contains(snapshot.prepared.get());
}

void ShaderPreparationTransaction::Hold() {
    require(!committed, "shader preparation transaction is already committed");
    root->Hold();
}

void ShaderPreparationTransaction::Commit() {
    require(!committed && !root->failed, "shader preparation transaction was aborted");
    if (state != nullptr) {
        std::vector<std::unique_lock<std::mutex>> locks;
        locks.reserve(state->changes.size());
        for (const auto& [key, change] : state->changes) locks.emplace_back(change.destination->mutex);
        for (auto& [key, change] : state->changes) {
            if (!change.edited) continue;
            auto& destination = *change.destination;
            for (auto index = std::min(change.baseEntries, destination.entries.size()); index < destination.entries.size(); ++index) {
                const auto& entry = destination.entries[index];
                if (std::ranges::none_of(change.prepared.entries, [&](const auto& existing) { return existing.codeOffset == entry.codeOffset && existing.handle->artifact == entry.handle->artifact; })) change.prepared.entries.push_back(entry);
            }
            for (auto index = std::min(change.baseAbis, destination.registeredAbis.size()); index < destination.registeredAbis.size(); ++index) {
                const auto& abi = destination.registeredAbis[index];
                if (std::ranges::find(change.prepared.registeredAbis, abi) == change.prepared.registeredAbis.end()) change.prepared.registeredAbis.push_back(abi);
            }
            destination.entries.swap(change.prepared.entries);
            destination.registeredAbis.swap(change.prepared.registeredAbis);
            destination.graphicsAbis.swap(change.prepared.graphicsAbis);
            destination.rectangles.swap(change.prepared.rectangles);
            destination.rectangleProgress.swap(change.prepared.rectangleProgress);
            destination.fragments.swap(change.prepared.fragments);
            std::swap(destination.rectangleRequested, change.prepared.rectangleRequested);
            destination.deferred = destination.deferred || change.prepared.deferred;
        }
    }
    committed = true;
}

bool FusedHullHeader(const ShaderSnapshot& snapshot, Shader used, const Shader& registered) {
    if (used.type != 3u || registered.type != 7u) return false;
    const auto* bound = used.sh_registers;
    used.type = registered.type;
    used.sh_registers = registered.sh_registers;
    if (std::memcmp(&used, &registered, offsetof(Shader, num_sh_registers) + sizeof(Shader::num_sh_registers)) != 0) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(registered.sh_registers);
    const std::size_t bytes = registered.num_sh_registers * sizeof(ShaderRegister);
    if (bytes == 0 || bound == nullptr || address < snapshot.headerAddress || address - snapshot.headerAddress > snapshot.header.size() || snapshot.header.size() - (address - snapshot.headerAddress) < bytes) return false;
    GuestMemory::CheckRange(bound, bytes, alignof(ShaderRegister));
    for (std::size_t index = 0; index < registered.num_sh_registers; ++index) {
        ShaderRegister expected;
        std::memcpy(&expected, snapshot.header.data() + (address - snapshot.headerAddress) + index * sizeof(ShaderRegister), sizeof(ShaderRegister));
        const auto reg = bound[index];
        if (reg.offset != expected.offset) return false;
        const bool fused = reg.offset == 0x100u || reg.offset == 0x10au || reg.offset == 0x10bu || reg.offset == 0x148u || reg.offset == 0x149u;
        if (!fused && reg.value != expected.value) return false;
    }
    return true;
}

static Shader GuestShaderFields(const Shader* shader) {
    GuestMemory::CheckRange(shader, sizeof(Shader), 1);
    Shader fields;
    std::memcpy(&fields, static_cast<const void*>(shader), sizeof(Shader));
    return fields;
}

static bool RelocatedRegisters(const ShaderSnapshot& snapshot, Shader used, const Shader& registered) {
    const auto* bound = used.sh_registers;
    used.sh_registers = registered.sh_registers;
    if (std::memcmp(&used, &registered, offsetof(Shader, num_sh_registers) + sizeof(Shader::num_sh_registers)) != 0) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(registered.sh_registers);
    const std::size_t bytes = registered.num_sh_registers * sizeof(ShaderRegister);
    if (bytes == 0 || bound == nullptr || address < snapshot.headerAddress || address - snapshot.headerAddress > snapshot.header.size() || snapshot.header.size() - (address - snapshot.headerAddress) < bytes) return false;
    GuestMemory::CheckRange(bound, bytes, alignof(ShaderRegister));
    return std::memcmp(static_cast<const void*>(bound), snapshot.header.data() + (address - snapshot.headerAddress), bytes) == 0;
}

// A title can relocate a registered header, and the arrays it points at, into memory of its own and resolve the ABI
// with that copy. Every array the copy refers to must still hold the registered bytes: the registered header then
// decodes to the values the copy describes.
static bool ReferredBytesMatch(const ShaderSnapshot& snapshot, const void* pointer, const void* registeredPointer, std::size_t bytes) {
    if (bytes == 0 || pointer == registeredPointer) return true;
    if (pointer == nullptr || registeredPointer == nullptr) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(registeredPointer);
    if (address < snapshot.headerAddress) return false;
    const auto offset = address - snapshot.headerAddress;
    if (offset > snapshot.header.size() || snapshot.header.size() - offset < bytes) return false;
    if (!GuestMemory::Accessible(pointer, bytes)) return false;
    return std::memcmp(static_cast<const void*>(pointer), snapshot.header.data() + offset, bytes) == 0;
}

static bool RelocatedCopy(const ShaderSnapshot& snapshot, Shader used, const Shader& registered) {
    Shader masked = used;
    masked.user_data = registered.user_data;
    masked.cx_registers = registered.cx_registers;
    masked.sh_registers = registered.sh_registers;
    masked.specials = registered.specials;
    masked.input_semantics = registered.input_semantics;
    masked.output_semantics = registered.output_semantics;
    if (std::memcmp(&masked, &registered, offsetof(Shader, num_sh_registers) + sizeof(Shader::num_sh_registers)) != 0) return false;
    return ReferredBytesMatch(snapshot, used.sh_registers, registered.sh_registers, used.num_sh_registers * sizeof(ShaderRegister))
        && ReferredBytesMatch(snapshot, used.cx_registers, registered.cx_registers, used.num_cx_registers * sizeof(ShaderRegister))
        && ReferredBytesMatch(snapshot, used.specials, registered.specials, sizeof(ShaderSpecialRegs))
        && ReferredBytesMatch(snapshot, used.input_semantics, registered.input_semantics, used.num_input_semantics * sizeof(ShaderSemantic))
        && ReferredBytesMatch(snapshot, used.output_semantics, registered.output_semantics, used.num_output_semantics * sizeof(ShaderSemantic));
}

bool SameHeader(const ShaderSnapshot& snapshot, const Shader* shader) {
    if (snapshot.headerAddress == reinterpret_cast<std::uintptr_t>(shader)) return true;
    if (snapshot.header.size() < sizeof(Shader)) return false;
    GuestMemory::CheckRange(shader, sizeof(Shader), 1);
    Shader used;
    Shader registered;
    std::memcpy(&used, static_cast<const void*>(shader), sizeof(Shader));
    std::memcpy(&registered, snapshot.header.data(), sizeof(Shader));
    used.user_data = registered.user_data;
    return std::memcmp(&used, &registered, offsetof(Shader, num_sh_registers) + sizeof(Shader::num_sh_registers)) == 0 || RelocatedRegisters(snapshot, used, registered) || RelocatedCopy(snapshot, used, registered) || FusedHullHeader(snapshot, used, registered);
}

std::size_t ShaderRegistry::chunkFor(std::uint64_t address) const {
    const auto above = std::upper_bound(chunks.begin(), chunks.end(), address, [](std::uint64_t key, const std::shared_ptr<Chunk>& chunk) { return key < chunk->begin()->first; });
    return above == chunks.begin() ? 0u : static_cast<std::size_t>(above - chunks.begin()) - 1u;
}

ShaderRegistry::Chunk& ShaderRegistry::writable(std::size_t index) {
    auto& chunk = chunks[index];
    if (chunk.use_count() != 1) chunk = std::make_shared<Chunk>(*chunk);
    return *chunk;
}

ShaderRegistry::const_iterator ShaderRegistry::find(std::uint64_t address) const {
    if (chunks.empty()) return end();
    const auto index = chunkFor(address);
    const auto found = chunks[index]->find(address);
    if (found == chunks[index]->end()) return end();
    return const_iterator(chunks.cbegin() + static_cast<std::ptrdiff_t>(index), chunks.cend(), found);
}

ShaderRegistry::const_iterator ShaderRegistry::upper_bound(std::uint64_t address) const {
    if (chunks.empty()) return end();
    const auto index = chunkFor(address);
    const auto found = chunks[index]->upper_bound(address);
    if (found != chunks[index]->end()) return const_iterator(chunks.cbegin() + static_cast<std::ptrdiff_t>(index), chunks.cend(), found);
    if (index + 1u == chunks.size()) return end();
    return const_iterator(chunks.cbegin() + static_cast<std::ptrdiff_t>(index + 1u), chunks.cend(), chunks[index + 1u]->cbegin());
}

const ShaderRegistry::mapped_type& ShaderRegistry::at(std::uint64_t address) const {
    const auto found = find(address);
    if (found == end()) throw std::out_of_range("shader registry has no entry for the code address");
    return found->second;
}

ShaderRegistry::mapped_type& ShaderRegistry::operator[](std::uint64_t address) {
    if (chunks.empty()) chunks.push_back(std::make_shared<Chunk>());
    const auto index = chunks.front()->empty() ? 0u : chunkFor(address);
    auto& chunk = writable(index);
    const auto [entry, inserted] = chunk.try_emplace(address);
    auto& headers = entry->second;
    if (!inserted) return headers;
    ++count;
    if (chunk.size() > ChunkEntries) {
        auto upper = std::make_shared<Chunk>();
        for (auto moved = std::next(chunk.begin(), static_cast<std::ptrdiff_t>(chunk.size() / 2u)); moved != chunk.end();) upper->insert(upper->end(), chunk.extract(moved++));
        chunks.insert(chunks.begin() + static_cast<std::ptrdiff_t>(index + 1u), std::move(upper));
    }
    return headers;
}

std::pair<ShaderRegistry::const_iterator, bool> ShaderRegistry::emplace(std::uint64_t address, mapped_type headers) {
    if (const auto found = find(address); found != end()) return {found, false};
    (*this)[address] = std::move(headers);
    return {find(address), true};
}

std::size_t ShaderRegistry::erase(std::uint64_t address) {
    if (!contains(address)) return 0;
    const auto index = chunkFor(address);
    auto& chunk = writable(index);
    chunk.erase(address);
    --count;
    if (chunk.empty()) chunks.erase(chunks.begin() + static_cast<std::ptrdiff_t>(index));
    return 1;
}

std::shared_ptr<const ShaderSnapshot> RegisteredHeader(const ShaderRegistry& registry, const Shader* shader) {
    const auto found = registry.find(reinterpret_cast<std::uintptr_t>(const_cast<const void*>(GuestShaderFields(shader).code)));
    if (found == registry.end()) return {};
    for (const auto& snapshot : found->second) {
        if (snapshot->headerAddress == reinterpret_cast<std::uintptr_t>(shader)) return snapshot;
    }
    for (const auto& snapshot : found->second) {
        if (SameHeader(*snapshot, shader)) return snapshot;
    }
    return {};
}

std::shared_ptr<const ShaderSnapshot> RegisteredProgram(const ShaderRegistry& registry, std::uint64_t address, std::initializer_list<std::uint8_t> types) {
    auto found = registry.upper_bound(address);
    if (found == registry.begin()) return {};
    --found;
    std::shared_ptr<const ShaderSnapshot> result;
    bool registered = false;
    for (const auto& snapshot : found->second) {
        if (address - snapshot->codeAddress >= snapshot->code.size() * sizeof(std::uint32_t)) continue;
        registered = true;
        if (std::ranges::find(types, snapshot->type) == types.end()) continue;
        require(result == nullptr || result->type == snapshot->type, "registered program has ambiguous shader binary types");
        result = snapshot;
    }
    require(!registered || result != nullptr, "registered program refers to an incompatible shader binary type");
    return result;
}

void PublishRegisteredShader(std::shared_ptr<ShaderRegistry>& registry, const std::shared_ptr<const ShaderSnapshot>& snapshot) {
    ShaderPreparationTransaction transaction;
    transaction.Hold();
    auto published = snapshot;
    if (registry != nullptr) {
        const auto found = registry->find(snapshot->codeAddress);
        if (found != registry->end()) {
            for (const auto& current : found->second) {
                if (current->headerAddress == snapshot->headerAddress && current->type == snapshot->type && current->code == snapshot->code && current->header == snapshot->header && !RegisteredPreparationFailed(*current)) {
                    if (current == found->second.back()) {
                        transaction.Commit();
                        return;
                    }
                    published = current;
                    break;
                }
            }
        }
    }
    auto next = registry != nullptr ? std::make_shared<ShaderRegistry>(*registry) : std::make_shared<ShaderRegistry>();
    auto& headers = (*next)[snapshot->codeAddress];
    std::erase_if(headers, [&](const auto& current) { return current->headerAddress == snapshot->headerAddress || current->code != snapshot->code; });
    headers.push_back(published);
    registry = std::move(next);
    transaction.Commit();
}

namespace {

bool LazyShaderPreparation() {
    static const bool lazy = std::getenv("APS5_LAZY_SHADER_PREPARE") != nullptr;
    return lazy;
}

using PreparedAtUse = std::optional<std::vector<const ShaderRecompiler::SourceHandle*>>;

PreparedAtUse PrepareDeferredAbis(const ShaderSnapshot& snapshot, std::unique_lock<std::mutex>& lock);
std::optional<std::vector<const ShaderRecompiler::SourceHandle*>> StartDeferredAbisInBackground(const ShaderSnapshot& snapshot, std::unique_lock<std::mutex>& lock);

struct DeferredAbiUseCounters {
    std::atomic<std::uint64_t> firstUses{0};
    std::atomic<std::uint64_t> found{0};
    std::atomic<std::uint64_t> own{0};
    std::atomic<std::uint64_t> entries{0};
    std::atomic<std::uint64_t> matchedEntries{0};
    std::atomic<std::int64_t> lastReport{0};
};

DeferredAbiUseCounters& DeferredAbiCounters() {
    static DeferredAbiUseCounters counters;
    return counters;
}

void ReportDeferredAbiUses() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& counters = DeferredAbiCounters();
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = counters.lastReport.load(std::memory_order_relaxed);
    if ((previous != 0 && now - previous < 60000) || !counters.lastReport.compare_exchange_strong(previous, now, std::memory_order_relaxed)) return;
    const auto entries = counters.entries.load(std::memory_order_relaxed);
    const auto matched = counters.matchedEntries.load(std::memory_order_relaxed);
    AgcDriver::ProfilePrint_nid_no_patch("[shaders] deferred ABIs: %llu prepared at first use, %llu found their artifact there, %llu prepared their own; %llu of the %llu entries prepared from them never matched a use\n", static_cast<unsigned long long>(counters.firstUses.load(std::memory_order_relaxed)), static_cast<unsigned long long>(counters.found.load(std::memory_order_relaxed)), static_cast<unsigned long long>(counters.own.load(std::memory_order_relaxed)), static_cast<unsigned long long>(entries - std::min(entries, matched)), static_cast<unsigned long long>(entries));
}

void NoteMatchedEntry(PreparedShaders::Entry& entry, const PreparedAtUse& preparedAtUse) {
    auto& counters = DeferredAbiCounters();
    bool changed = false;
    if (entry.fromDeferredAbi && !entry.matched) {
        entry.matched = true;
        counters.matchedEntries.fetch_add(1, std::memory_order_relaxed);
        changed = true;
    }
    if (preparedAtUse) {
        counters.firstUses.fetch_add(1, std::memory_order_relaxed);
        if (std::ranges::find(*preparedAtUse, entry.handle.get()) != preparedAtUse->end()) counters.found.fetch_add(1, std::memory_order_relaxed);
        changed = true;
    }
    if (changed) ReportDeferredAbiUses();
}

void NoteOwnPreparation(const PreparedAtUse& preparedAtUse) {
    if (!preparedAtUse) return;
    auto& counters = DeferredAbiCounters();
    counters.firstUses.fetch_add(1, std::memory_order_relaxed);
    counters.own.fetch_add(1, std::memory_order_relaxed);
    ReportDeferredAbiUses();
}

void ReportPreparedAtUse(const ShaderSnapshot& snapshot, const ShaderRecompiler::RecompileRequest& request) {
    if (request.context.convertedSamples) {
        APS5_LOG_OUT_DEBUG("Shader 0x%llx samples a converted image; preparing its converted-sample variant at use", static_cast<unsigned long long>(request.shader.codeAddress));
        return;
    }
    if (request.context.layerRowSamples) {
        APS5_LOG_OUT_DEBUG("Shader 0x%llx samples a 1D array past maxImageArrayLayers; preparing its layer-row variant at use", static_cast<unsigned long long>(request.shader.codeAddress));
        return;
    }
    if (snapshot.codeAddress == NullPixelProgramAddress() && request.shader.stage == ShaderRecompiler::ShaderStage::Fragment && request.context.waveSize == 32u) {
        APS5_LOG_ERR("The null pixel program has no wave%u artifact for this draw; preparing it at draw", request.context.waveSize);
        return;
    }
    if (request.context.vertex && (request.context.vertex->paClVsOutCntl & (1u << 18u)) != 0) {
        APS5_LOG_OUT_DEBUG("Shader 0x%llx is drawn into a layered target; preparing its layered variant at draw", static_cast<unsigned long long>(snapshot.codeAddress));
        return;
    }
    if (!snapshot.header.empty()) {
        if (!snapshot.prepared->deferred && snapshot.prepared->resolving == 0) APS5_LOG_ERR("Shader 0x%llx stage %u has no artifact prepared at registration for the state of this draw or dispatch; preparing it at use", static_cast<unsigned long long>(request.shader.codeAddress), static_cast<std::uint32_t>(request.shader.stage));
        return;
    }
    if (request.shader.stage == ShaderRecompiler::ShaderStage::Compute) {
        if (snapshot.type != 0) throw std::runtime_error("AGC driver: unregistered program is not a compute shader");
        APS5_LOG_ERR("Compute shader 0x%llx was not registered; preparing its artifact at dispatch", static_cast<unsigned long long>(snapshot.codeAddress));
        return;
    }
    APS5_LOG_ERR("Graphics shader 0x%llx was not registered; preparing its artifact at first use", static_cast<unsigned long long>(snapshot.codeAddress));
}

}

std::shared_ptr<const ShaderRecompiler::SourceHandle> SourceHandleFor(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request) {
    require(codeOffset < snapshot.code.size(), "prepared shader code offset is outside the snapshot");
    require(std::ranges::equal(request.shader.code, std::span(snapshot.code).subspan(codeOffset)), "prepared shader request does not refer to registered code");
    struct PreparedKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, PreparedKeyStorage>();
    ShaderRecompiler::BuildPreparedShaderKey(request, key);
    std::unique_lock lock(snapshot.prepared->mutex);
    AwaitRegisteredPreparation(*snapshot.prepared, lock);
    PreparedAtUse preparedAtUse;
    if (!snapshot.prepared->deferredAbis.empty() || snapshot.prepared->deferredPreparing) preparedAtUse = PrepareDeferredAbis(snapshot, lock);
    for (auto& entry : snapshot.prepared->entries) {
        if (entry.codeOffset == codeOffset && ShaderRecompiler::MatchesPreparedShader(request, *entry.handle, key)) {
            NoteMatchedEntry(entry, preparedAtUse);
            return entry.handle;
        }
    }
    NoteOwnPreparation(preparedAtUse);
    ReportPreparedAtUse(snapshot, request);
    lock.unlock();
    auto handle = PrepareShaderWithDiagnostics(request);
    lock.lock();
    const auto duplicate = std::ranges::any_of(snapshot.prepared->entries, [&](const auto& existing) { return existing.codeOffset == codeOffset && existing.handle->artifact == handle->artifact; });
    if (!duplicate) snapshot.prepared->entries.push_back({codeOffset, handle});
    return handle;
}

ShaderRecompiler::RectListShaders PreparedRectangle(const ShaderSnapshot& snapshot, std::uint64_t vertexId, std::uint64_t fragmentId) {
    std::lock_guard lock(snapshot.prepared->mutex);
    for (const auto& entry : snapshot.prepared->rectangles) {
        if (entry.vertexId == vertexId && entry.fragmentId == fragmentId) {
            require(entry.shaders != nullptr, "prepared rectangle artifact is missing");
            return *entry.shaders;
        }
    }
    throw std::runtime_error("AGC driver: prepared rectangle artifacts are missing");
}

ShaderRecompiler::RectListShaders DrawRectangle(const ShaderSnapshot& front, const std::shared_ptr<const ShaderSnapshot>& fragment, std::uint64_t vertexId, std::uint64_t fragmentId, const ShaderRecompiler::SpirvTarget& target) {
    const auto prepared = [&] {
        std::lock_guard lock(front.prepared->mutex);
        return std::ranges::any_of(front.prepared->rectangles, [&](const auto& entry) { return entry.vertexId == vertexId && entry.fragmentId == fragmentId; });
    };
    if (prepared()) return PreparedRectangle(front, vertexId, fragmentId);
    APS5_LOG_ERR("Rect-list draw of shader 0x%llx has no rectangle for fragment shader 0x%llx; preparing it at draw", static_cast<unsigned long long>(front.codeAddress), static_cast<unsigned long long>(fragment->codeAddress));
    ResolvePreparedGraphics(front, fragment, 17, target, false, true);
    return PreparedRectangle(front, vertexId, fragmentId);
}

struct UserDataCallSites {
    std::shared_ptr<const std::vector<std::uint32_t>> code;
    ShaderRecompiler::RdnaProgram program;
    std::vector<ShaderRecompiler::UserDataCall> calls;
    std::vector<ShaderRecompiler::TableCall> tableCalls;
};

namespace {

constexpr std::size_t UserDataLinksPerProgram = 8u;

std::vector<std::uint32_t> LinkGraphicsUserDataTail(const ShaderRecompiler::RecompileRequest& request, const ShaderSnapshot& snapshot) {
    using Stage = ShaderRecompiler::ShaderStage;
    if ((request.shader.stage != Stage::Vertex && request.shader.stage != Stage::Fragment && request.shader.stage != Stage::Mesh) || !request.shader.header.empty() || !snapshot.userDataTailRegister) return {};
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(request.shader.code);
    const auto tail = ShaderRecompiler::FindUserDataTail(program, request.context.userDataBaseRegister, static_cast<std::uint32_t>(request.context.userData.size()));
    if (!tail) return {};
    const auto continuation = ReadUserDataTailContinuation(request.shader.code, request.context.userDataBaseRegister, request.context.userData);
    return ShaderRecompiler::LinkUserDataTail(program, *tail, ShaderRecompiler::RdnaInstructionDecoder{}.Decode(continuation->code));
}

std::string hexText(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

void RecordLinkDependency(std::shared_ptr<ShaderRecompiler::SrtGuestWords> block, std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>>& dependencies) {
    if (block->runs.empty()) return;
    for (const auto& kept : dependencies) {
        if (kept->runs == block->runs && kept->words == block->words) return;
    }
    block->low = block->runs.front().first;
    block->high = block->runs.back().first + block->runs.back().second * sizeof(std::uint32_t);
    block->ordered = true;
    block->stamp = std::make_shared<ShaderRecompiler::SrtStampCell>();
    PreparedShaderState::UserDataLink::Restamp(*block, &Driver::QueryPendingSpan);
    dependencies.push_back(std::move(block));
}

void RecordLinkDependency(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>>& dependencies) {
    bytes = bytes.first(bytes.size() / sizeof(std::uint32_t) * sizeof(std::uint32_t));
    if (bytes.empty()) return;
    auto block = std::make_shared<ShaderRecompiler::SrtGuestWords>();
    block->words.resize(bytes.size() / sizeof(std::uint32_t));
    std::memcpy(block->words.data(), bytes.data(), bytes.size());
    block->runs.emplace_back(address, static_cast<std::uint32_t>(block->words.size()));
    RecordLinkDependency(std::move(block), dependencies);
}

std::vector<std::uint32_t> ReadUserDataCallee(std::uint64_t address, std::uint32_t linkRegister, std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>>& dependencies, bool allowGetpc = false, bool record = true) {
    constexpr std::uint64_t page = 4096u;
    constexpr std::size_t limitWords = 1024u * 1024u / 4u;
    if (address % 4u != 0u) throw std::runtime_error("its callee address " + hexText(address) + " is not dword aligned");
    static std::mutex knownMutex;
    static std::map<std::tuple<std::uint64_t, std::uint32_t, bool>, std::shared_ptr<const std::vector<std::uint32_t>>> known;
    const auto key = std::make_tuple(address, linkRegister, allowGetpc);
    std::shared_ptr<const std::vector<std::uint32_t>> cached;
    {
        std::lock_guard lock(knownMutex);
        if (const auto found = known.find(key); found != known.end()) cached = found->second;
    }
    if (cached != nullptr) DrainShaderWrites(address, cached->size() * 4u);
    if (cached != nullptr && GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)), cached->size() * 4u)) {
        std::vector<std::uint32_t> current(cached->size());
        GuestMemory::Read(address, std::as_writable_bytes(std::span(current)));
        if (current == *cached) {
            if (record) RecordLinkDependency(address, std::as_bytes(std::span(current)), dependencies);
            return current;
        }
    }
    std::vector<std::uint32_t> words;
    const auto finish = [&] {
        const auto length = ShaderRecompiler::UserDataCalleeLength(words, linkRegister, allowGetpc);
        if (length) {
            words.resize(*length);
            if (record) RecordLinkDependency(address, std::as_bytes(std::span(words)), dependencies);
            std::lock_guard lock(knownMutex);
            if (known.size() >= 16384u) known.clear();
            known.insert_or_assign(key, std::make_shared<const std::vector<std::uint32_t>>(words));
        }
        return length.has_value();
    };
    std::size_t nextCheck = 0;
    while (words.size() < limitWords) {
        const auto next = address + words.size() * 4u;
        const auto bytes = static_cast<std::size_t>(page - next % page);
        DrainShaderWrites(next, bytes);
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(next)), bytes)) {
            if (finish()) return words;
            throw std::runtime_error("its callee at " + hexText(address) + " is not readable at " + hexText(next));
        }
        const auto old = words.size();
        words.resize(old + bytes / 4u);
        GuestMemory::Read(next, std::as_writable_bytes(std::span(words).subspan(old)));
        if (words.size() < nextCheck && words.size() < limitWords) continue;
        nextCheck = words.size() * 2u;
        if (finish()) return words;
    }
    throw std::runtime_error("its callee at " + hexText(address) + " does not return within " + std::to_string(limitWords * 4u) + " bytes");
}

std::vector<std::uint8_t> ReadGuestBytes(std::uint64_t address, std::uint64_t bytes, const char* what, std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>>& dependencies, bool record = true) {
    if (address > UINTPTR_MAX - bytes || !GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)), static_cast<std::size_t>(bytes))) {
        throw std::runtime_error(std::string("its ") + what + " at " + hexText(address) + " + " + hexText(bytes) + " is not readable");
    }
    DrainShaderWrites(address, static_cast<std::size_t>(bytes));
    std::vector<std::uint8_t> data(static_cast<std::size_t>(bytes));
    GuestMemory::Read(address, std::as_writable_bytes(std::span(data)));
    if (record) RecordLinkDependency(address, std::as_bytes(std::span(data)), dependencies);
    return data;
}

constexpr std::size_t LinkedTableCallees = 64u;

std::uint64_t HashWords(std::uint64_t hash, std::span<const std::uint32_t> words);

std::shared_ptr<const std::vector<ShaderRecompiler::TableCallee>> ReadTableCallees(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::TableCall& call, std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>>& dependencies, bool split = false, bool record = true) {
    constexpr std::uint64_t limitBytes = 64u << 20u;
    constexpr std::size_t limitCallees = LinkedTableCallees;
    const auto slot = call.userDataRegister - request.context.userDataBaseRegister;
    ShaderRecompiler::ShaderBufferResource descriptor{};
    if (call.descriptorInUserData) {
        if (slot + 4u > request.context.userData.size()) throw std::runtime_error("its call table descriptor is outside the user data");
        std::uint32_t words[4]{};
        for (std::size_t index = 0u; index < 4u; ++index) words[index] = request.context.userData[slot + index];
        std::memcpy(descriptor.fields.data(), words, sizeof(words));
    } else {
        const auto pointer = call.constantPointer ? *call.constantPointer : static_cast<std::uint64_t>(request.context.userData[slot]) | static_cast<std::uint64_t>(request.context.userData[slot + 1u]) << 32u;
        const auto words = ReadGuestBytes(pointer + call.descriptorOffset, 16u, "call table descriptor", dependencies, !split && record);
        std::memcpy(descriptor.fields.data(), words.data(), words.size());
    }
    if (call.nestedDescriptorOffset) {
        if (*call.nestedDescriptorOffset + 16ull > descriptor.GetSize()) throw std::runtime_error("the buffer holding its call table descriptor has " + std::to_string(descriptor.GetSize()) + " bytes, too few for offset " + hexText(*call.nestedDescriptorOffset));
        const auto nested = ReadGuestBytes(descriptor.Base48() + *call.nestedDescriptorOffset, 16u, "nested call table descriptor", dependencies, !split && record);
        std::memcpy(descriptor.fields.data(), nested.data(), nested.size());
    }
    const auto bytes = descriptor.GetSize();
    if (bytes > limitBytes) throw std::runtime_error("its call table of " + std::to_string(bytes) + " bytes is larger than the " + std::to_string(limitBytes) + " bytes that are searched for callees");
    const auto table = bytes == 0u ? std::vector<std::uint8_t>{} : ReadGuestBytes(descriptor.Base48(), bytes, "call table", dependencies, false);
    auto dependency = std::make_shared<ShaderRecompiler::SrtGuestWords>();
    std::set<std::uint64_t> targets;
    for (std::uint64_t offset = call.entryOffset; offset + 8u <= bytes; offset += call.entryStride) {
        std::uint64_t target = 0;
        std::memcpy(&target, table.data() + offset, sizeof(target));
        const auto address = descriptor.Base48() + offset;
        if (!dependency->runs.empty() && address <= dependency->runs.back().first + dependency->runs.back().second * sizeof(std::uint32_t)) {
            auto& run = dependency->runs.back();
            run.second = static_cast<std::uint32_t>((address + sizeof(target) - run.first) / sizeof(std::uint32_t));
        } else {
            dependency->runs.emplace_back(address, 2u);
        }
        if (target != 0u) targets.insert(target);
        if (call.entryStride == 0u) break;
    }
    struct CachedTable {
        std::vector<std::uint8_t> table;
        std::shared_ptr<const std::vector<ShaderRecompiler::TableCallee>> callees;
        std::size_t bytes = 0;
    };
    static const bool tableCache = std::getenv("APS5_NO_SPLIT_TABLE_CACHE") == nullptr;
    constexpr std::size_t TableCacheBytes = 64u << 20u;
    static std::mutex tableMutex;
    static std::map<std::array<std::uint64_t, 4>, std::shared_ptr<const CachedTable>> tables;
    static std::size_t tableBytes = 0;
    const std::array<std::uint64_t, 4> tableKey{descriptor.Base48(), bytes, static_cast<std::uint64_t>(call.entryOffset) << 32u | call.entryStride, call.linkRegister};
    if (split && tableCache) {
        std::shared_ptr<const CachedTable> cached;
        {
            std::lock_guard lock(tableMutex);
            if (const auto found = tables.find(tableKey); found != tables.end()) cached = found->second;
        }
        if (cached != nullptr && cached->table == table) {
            bool same = true;
            for (const auto& callee : *cached->callees) {
                const auto calleeBytes = callee.code.size() * sizeof(std::uint32_t);
                DrainShaderWrites(callee.target, calleeBytes);
                GuestMemory::GuardRead(callee.target, calleeBytes);
                GuestMemory::FlushGpuWrites(callee.target, calleeBytes);
                if (GuestMemory::CompareMapped(callee.target, std::as_bytes(std::span(callee.code))) != GuestMemory::Compare::Equal) {
                    same = false;
                    break;
                }
            }
            if (same) return cached->callees;
        }
    }
    if (!split) {
        for (const auto& [address, count] : dependency->runs) {
            const auto offset = dependency->words.size();
            dependency->words.resize(offset + count);
            std::memcpy(dependency->words.data() + offset, table.data() + address - descriptor.Base48(), count * sizeof(std::uint32_t));
        }
        if (record) RecordLinkDependency(std::move(dependency), dependencies);
    }
    if (!split && targets.size() > limitCallees) throw std::runtime_error("its call table holds " + std::to_string(targets.size()) + " distinct targets; at most " + std::to_string(limitCallees) + " are linked");
    std::vector<ShaderRecompiler::TableCallee> callees;
    std::uint64_t calleeBytes = 0;
    for (const auto target : targets) {
        callees.push_back({target, ReadUserDataCallee(target, call.linkRegister, dependencies, true, !split && record), std::nullopt});
        if (split) callees.back().codeHash = HashWords(0xcbf29ce484222325ull, callees.back().code);
        calleeBytes += callees.back().code.size() * sizeof(std::uint32_t);
        if (split && calleeBytes > SplitTableCallMaxCalleeBytes) {
            throw std::runtime_error("its call table's " + std::to_string(targets.size()) + " distinct targets hold more than " + std::to_string(SplitTableCallMaxCalleeBytes) + " bytes of callee code; at most " + std::to_string(SplitTableCallMaxCalleeBytes) + " are split");
        }
    }
    const auto shared = std::make_shared<const std::vector<ShaderRecompiler::TableCallee>>(std::move(callees));
    if (split && tableCache) {
        std::size_t entryBytes = table.size() + shared->size() * sizeof(ShaderRecompiler::TableCallee);
        for (const auto& callee : *shared) entryBytes += callee.code.size() * sizeof(std::uint32_t);
        if (entryBytes <= TableCacheBytes / 4u) {
            {
                std::lock_guard lock(tableMutex);
                if (const auto found = tables.find(tableKey); found != tables.end()) {
                    tableBytes -= found->second->bytes;
                    tables.erase(found);
                }
                if (tableBytes + entryBytes > TableCacheBytes) {
                    tables.clear();
                    tableBytes = 0;
                }
            }
            auto entry = std::make_shared<CachedTable>(CachedTable{table, shared, entryBytes});
            std::lock_guard lock(tableMutex);
            if (tableBytes + entryBytes <= TableCacheBytes) {
                tableBytes += entryBytes;
                tables.insert_or_assign(tableKey, std::move(entry));
            }
        }
    }
    return shared;
}

void ReportTableCallSplit(std::uint64_t address, const ShaderRecompiler::RdnaProgram& program, const ShaderRecompiler::TableCall& call, std::span<const ShaderRecompiler::TableCallee> callees, std::uint32_t waveSize) {
    static std::mutex mutex;
    static std::set<std::pair<std::uint64_t, std::uint32_t>> reported;
    {
        std::lock_guard lock(mutex);
        if (!reported.insert({address, call.programCounter}).second) return;
    }
    std::string refusal;
    const auto split = ShaderRecompiler::SplitTableCall(program, call, callees, waveSize, refusal);
    if (split) {
        std::fprintf(stderr, "[gpu] compute shader 0x%llx: its table call at program counter 0x%x sits in a waterfall loop from 0x%x to 0x%x, so each of its %zu callees could run as its own pipeline\n", static_cast<unsigned long long>(address), call.programCounter,
            split->loopProgramCounter, split->exitProgramCounter, callees.size());
        return;
    }
    std::fprintf(stderr, "[gpu] compute shader 0x%llx: its table call at program counter 0x%x cannot run its callees as their own pipelines: %s\n", static_cast<unsigned long long>(address), call.programCounter, refusal.c_str());
}

#ifdef __APPLE__
std::optional<std::vector<std::uint32_t>> RetargetDriverBlockPointers(std::span<const std::uint32_t> code, const ShaderRecompiler::RdnaProgram& program, const std::vector<ShaderRecompiler::TableCall>& calls) {
    std::vector<std::uint32_t> words(code.begin(), code.end());
    bool retargeted = false;
    for (const auto& call : calls) {
        if (!call.constantPointer) continue;
        const auto address = DriverDetail::RetargetPs5DriverMemory(*call.constantPointer);
        if (address == *call.constantPointer) continue;
        const auto rewritten = ShaderRecompiler::RetargetTableCallPointer(words, program, call, address);
        if (!rewritten) continue;
        words = std::move(*rewritten);
        retargeted = true;
    }
    if (!retargeted) return std::nullopt;
    return words;
}
#endif

std::shared_ptr<const PreparedShaderState::UserDataLink> LinkUserDataCallees(const ShaderRecompiler::RecompileRequest& request, const ShaderSnapshot& snapshot, std::size_t codeOffset, bool record) {
    const bool gcnFetch = ShaderRecompiler::GcnGuestShaders() && (request.shader.stage == ShaderRecompiler::ShaderStage::Vertex || request.shader.stage == ShaderRecompiler::ShaderStage::Local);
    if (request.shader.stage != ShaderRecompiler::ShaderStage::Compute && !gcnFetch) return nullptr;
    const auto code = request.shader.code;
    if (std::none_of(code.begin(), code.end(), [](std::uint32_t word) { return (word & 0xff80ff00u) == 0xbe802100u; })) return nullptr;
    const ShaderRecompiler::SwappcInfo swappc{false, request.context.userDataBaseRegister, static_cast<std::uint32_t>(request.context.userData.size()), request.context.waveSize};
    const auto addressOf = [&](const ShaderRecompiler::UserDataCall& call) {
        const auto slot = call.userDataRegister - swappc.userDataBaseRegister;
        return static_cast<std::uint64_t>(request.context.userData[slot]) | static_cast<std::uint64_t>(request.context.userData[slot + 1u]) << 32u;
    };
    const auto sameProgram = [&](const PreparedShaderState::UserDataLink& link) {
        return link.codeOffset == codeOffset && link.userDataBaseRegister == swappc.userDataBaseRegister && link.userDataCount == swappc.userDataCount && link.waveSize == swappc.waveSize;
    };
    const auto unchanged = [&](const PreparedShaderState::UserDataLink& link) {
        for (std::size_t index = 0; index < link.callees.size(); ++index) {
            const auto address = addressOf(link.sites->calls[index]);
            if (address != link.callees[index]) return false;
            const auto bytes = std::as_bytes(std::span(link.code[index]));
            DrainShaderWrites(address, bytes.size());
            GuestMemory::GuardRead(address, bytes.size());
            GuestMemory::FlushGpuWrites(address, bytes.size());
            if (GuestMemory::CompareMapped(address, bytes) != GuestMemory::Compare::Equal) return false;
        }
        if (!link.sites->tableCalls.empty() && !std::ranges::equal(link.tableUserData, request.context.userData)) return false;
        return true;
    };
    auto& prepared = *snapshot.prepared;
    std::vector<PreparedShaderState::UserDataLink> candidates;
    {
        auto lock = LockPreparation(prepared.mutex);
        std::copy_if(prepared.userDataLinks.begin(), prepared.userDataLinks.end(), std::back_inserter(candidates), sameProgram);
    }
    std::shared_ptr<const UserDataCallSites> sites;
    for (auto candidate = candidates.rbegin(); candidate != candidates.rend(); ++candidate) {
        sites = candidate->sites;
        if (candidate->linked != nullptr && unchanged(*candidate)) {
            auto reused = std::make_shared<PreparedShaderState::UserDataLink>(*candidate);
            if (!record) {
                reused->keptDependencies.clear();
                return reused;
            }
            for (const auto& kept : std::exchange(reused->keptDependencies, {})) {
                if (auto block = kept.lock()) reused->dependencies.push_back(std::move(block));
            }
            auto rebuilt = false;
            for (std::size_t index = 0; index < reused->callees.size(); ++index) {
                const auto address = reused->callees[index];
                const auto& words = reused->code[index];
                const auto live = std::any_of(reused->dependencies.begin(), reused->dependencies.end(), [&](const auto& block) {
                    return block->runs.size() == 1u && block->runs.front().first == address && block->runs.front().second == words.size() && block->words == words;
                });
                if (live) continue;
                RecordLinkDependency(address, std::as_bytes(std::span(words)), reused->dependencies);
                rebuilt = true;
            }
            if (rebuilt) {
                auto lock = LockPreparation(prepared.mutex);
                const auto memo = std::find_if(prepared.userDataLinks.begin(), prepared.userDataLinks.end(), [&](const auto& kept) { return sameProgram(kept) && kept.linked == reused->linked; });
                if (memo != prepared.userDataLinks.end()) memo->keptDependencies.assign(reused->dependencies.begin(), reused->dependencies.end());
            }
            return reused;
        }
    }
    if (sites == nullptr) {
        auto found = std::make_shared<UserDataCallSites>();
        found->program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
        found->calls = ShaderRecompiler::FindUserDataCalls(found->program, swappc);
        found->tableCalls = ShaderRecompiler::FindTableCalls(found->program, swappc);
#ifdef __APPLE__
        const auto patched = RetargetDriverBlockPointers(code, found->program, found->tableCalls);
        if (patched) {
            found->code = std::make_shared<const std::vector<std::uint32_t>>(std::move(*patched));
            found->program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(*found->code);
            found->calls = ShaderRecompiler::FindUserDataCalls(found->program, swappc);
            found->tableCalls = ShaderRecompiler::FindTableCalls(found->program, swappc);
        }
#endif
        sites = std::move(found);
    }
    const auto& program = sites->program;
    const auto& calls = sites->calls;
    const auto& tableCalls = sites->tableCalls;
    PreparedShaderState::UserDataLink link{codeOffset, swappc.userDataBaseRegister, swappc.userDataCount, swappc.waveSize, sites, {}, {}, nullptr};
    const auto remember = [&](const PreparedShaderState::UserDataLink& retained) {
        auto lock = LockPreparation(prepared.mutex);
        auto& links = prepared.userDataLinks;
        if (retained.linked == nullptr && std::any_of(links.begin(), links.end(), sameProgram)) return;
        if (std::count_if(links.begin(), links.end(), sameProgram) >= static_cast<std::ptrdiff_t>(UserDataLinksPerProgram)) links.erase(std::find_if(links.begin(), links.end(), sameProgram));
        auto memo = retained;
        memo.keptDependencies.assign(memo.dependencies.begin(), memo.dependencies.end());
        memo.dependencies = decltype(memo.dependencies){};
        links.push_back(std::move(memo));
    };
    if (calls.empty() && tableCalls.empty()) {
        link.linked = std::make_shared<const ShaderRecompiler::LinkedCalls>();
        remember(link);
        return std::make_shared<const PreparedShaderState::UserDataLink>(std::move(link));
    }
    if (GuestMemory::RefusingWaits()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Callees);
    GuestMemory::NoteWaitPoint();
    std::vector<std::vector<std::uint32_t>> callees;
    for (const auto& call : calls) {
        const auto address = addressOf(call);
        try {
            callees.push_back(ReadUserDataCallee(address, call.linkRegister, link.dependencies, false, record));
        } catch (const std::exception& error) {
            ShaderRecompiler::RethrowWithText(error, "AGC driver: compute shader " + hexText(request.shader.codeAddress) + " calls user data s[" + std::to_string(call.userDataRegister) + ":" +
                std::to_string(call.userDataRegister + 1u) + "] at program counter " + hexText(call.programCounter) + ", but " + error.what());
        }
    }
    std::vector<std::vector<ShaderRecompiler::TableCallee>> tableCallees;
    for (const auto& call : tableCalls) {
        try {
            tableCallees.push_back(*ReadTableCallees(request, call, link.dependencies, false, record));
        } catch (const std::exception& error) {
            ShaderRecompiler::RethrowWithText(error, "AGC driver: compute shader " + hexText(request.shader.codeAddress) + " calls a target loaded from a table at program counter " + hexText(call.programCounter) + ", but " + error.what());
        }
    }
    for (std::size_t index = 0; index < tableCalls.size(); ++index) ReportTableCallSplit(request.shader.codeAddress, program, tableCalls[index], tableCallees[index], request.context.waveSize);
    auto linked = std::make_shared<const ShaderRecompiler::LinkedCalls>(ShaderRecompiler::LinkCalls(program, calls, callees, tableCalls, tableCallees));
    if (!tableCalls.empty()) link.tableUserData.assign(request.context.userData.begin(), request.context.userData.end());
    for (const auto& call : calls) link.callees.push_back(addressOf(call));
    link.code = std::move(callees);
    link.linked = linked;
    if (tableCalls.empty()) remember(link);
    else remember({codeOffset, swappc.userDataBaseRegister, swappc.userDataCount, swappc.waveSize, sites});
    return std::make_shared<const PreparedShaderState::UserDataLink>(std::move(link));
}

}

void PreparedShaderState::UserDataLink::AppendRegions(std::vector<ShaderRecompiler::MemoryRegion>& regions) const {
    for (const auto& dependency : dependencies) {
        std::size_t offset = 0;
        for (const auto& [address, count] : dependency->runs) {
            regions.push_back({address, std::as_bytes(std::span(dependency->words).subspan(offset, count))});
            offset += count;
        }
    }
}

void PreparedShaderState::UserDataLink::VouchRegions(std::span<const ShaderRecompiler::MemoryRegion> regions, std::vector<VouchedRegions>& vouched) const {
    const auto publish = Graphics::Recorder::PublishGeneration();
    const auto pending = Graphics::StorageTexture::PendingSerial();
    const auto forget = GuestMemory::ForgetSerial();
    const auto layout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    vouched.clear();
    if ((forget & 1u) != 0) return;
    std::vector<SharedWords> shared;
    std::size_t first = 0;
    for (std::size_t index = 0; index < regions.size(); ++index) {
        AppendSharedWords(shared, index, first, regions[index].bytes, dependencies);
        first += regions[index].bytes.size() / sizeof(std::uint32_t);
    }
    VouchSharedRegions(shared, regions.size(), &Driver::QueryPendingSpan, vouched, dependencies, &Restamp);
    if (Graphics::Recorder::PublishGeneration() != publish || Graphics::StorageTexture::PendingSerial() != pending || GuestMemory::ForgetSerial() != forget || GuestAllocations::GuestAllocationsGeneration_nid_postfix() != layout) vouched.clear();
}

bool PreparedShaderState::UserDataLink::Restamp(const ShaderRecompiler::SrtGuestWords& block, ShaderMemory::PendingWriteQuery pending) {
    if (block.stamp == nullptr || block.runs.empty() || block.low >= block.high) return false;
    const auto bytes = static_cast<std::size_t>(block.high - block.low);
    if (pending != nullptr && pending(block.low, bytes, {}) != ShaderMemory::PendingWrite::None) return false;
    GuestMemory::GuardRead(block.low, bytes);
    GuestMemory::FlushGpuWrites(block.low, bytes);
    const auto publish = Graphics::Recorder::PublishGeneration();
    const auto pendingSerial = Graphics::StorageTexture::PendingSerial();
    const auto forget = GuestMemory::ForgetSerial();
    const auto layout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    const auto generation = GuestMemory::CollectWritesUncached(block.low, bytes);
    if (generation == 0 || (forget & 1u) != 0) return false;
    std::size_t offset = 0;
    for (const auto& [address, count] : block.runs) {
        const auto words = std::span(block.words).subspan(offset, count);
        if (GuestMemory::CompareMapped(address, std::as_bytes(words)) != GuestMemory::Compare::Equal) return false;
        offset += count;
    }
    if (offset != block.words.size()) return false;
    if (GuestMemory::CollectWritesUncached(block.low, bytes) == 0 || !GuestMemory::UnchangedSince(block.low, bytes, generation)) return false;
    if (pending != nullptr && pending(block.low, bytes, {}) != ShaderMemory::PendingWrite::None) return false;
    if (Graphics::Recorder::PublishGeneration() != publish || Graphics::StorageTexture::PendingSerial() != pendingSerial || GuestMemory::ForgetSerial() != forget || GuestAllocations::GuestAllocationsGeneration_nid_postfix() != layout) return false;
    ShaderRecompiler::StoreStamp(block, {generation, layout});
    return true;
}

bool PreparedShaderState::UserDataLink::Overlaps(std::uint64_t address, std::size_t bytes) const {
    return std::any_of(dependencies.begin(), dependencies.end(), [&](const auto& dependency) {
        return std::any_of(dependency->runs.begin(), dependency->runs.end(), [&](const auto& run) { return address < run.first + run.second * sizeof(std::uint32_t) && run.first < address + bytes; });
    });
}

bool StageLinksUserDataCallees(const ShaderSnapshot& snapshot, std::size_t codeOffset) {
    if (!snapshot.prepared) return false;
    auto lock = LockPreparation(snapshot.prepared->mutex);
    return std::any_of(snapshot.prepared->userDataLinks.begin(), snapshot.prepared->userDataLinks.end(), [&](const auto& link) {
        return link.codeOffset == codeOffset && ((link.linked != nullptr && !link.linked->code.empty()) || !link.callees.empty() || (link.sites != nullptr && (!link.sites->calls.empty() || !link.sites->tableCalls.empty())));
    });
}

std::shared_ptr<OwnedRecompileRequest> OwnRecompileRequest(const ShaderRecompiler::RecompileRequest& source, ShaderRecompiler::MemoryRegionView memory) {
    auto owned = std::make_shared<OwnedRecompileRequest>();
    owned->request = source;
    owned->code.assign(source.shader.code.begin(), source.shader.code.end());
    owned->header.assign(source.shader.header.begin(), source.shader.header.end());
    owned->userData.assign(source.context.userData.begin(), source.context.userData.end());
    owned->request.shader.code = owned->code;
    owned->request.shader.header = owned->header;
    owned->request.context.userData = owned->userData;
    owned->fallbacks.assign(source.context.linkedCallFallbacks.begin(), source.context.linkedCallFallbacks.end());
    owned->request.context.linkedCallFallbacks = owned->fallbacks;
    owned->liftedOffsets.assign(source.context.liftedOffsets.begin(), source.context.liftedOffsets.end());
    owned->request.context.liftedOffsets = owned->liftedOffsets;
    owned->regionBytes.reserve(memory.size());
    owned->regions.reserve(memory.size());
    for (const auto& region : memory) {
        const auto& bytes = owned->regionBytes.emplace_back(region.bytes.begin(), region.bytes.end());
        owned->regions.push_back({region.guestAddress, bytes});
    }
    owned->request.context.memory = std::span<const ShaderRecompiler::MemoryRegion>(owned->regions);
    if (owned->request.graphics) {
        const auto programs = owned->request.graphics->linkedPrograms;
        owned->linkedWords.reserve(programs.size() * 2u);
        owned->linkedHeaders.reserve(programs.size());
        owned->linked.reserve(programs.size());
        for (const auto& program : programs) {
            auto copy = program;
            copy.binary.code = owned->linkedWords.emplace_back(program.binary.code.begin(), program.binary.code.end());
            copy.binary.header = owned->linkedHeaders.emplace_back(program.binary.header.begin(), program.binary.header.end());
            copy.userData = owned->linkedWords.emplace_back(program.userData.begin(), program.userData.end());
            owned->linked.push_back(copy);
        }
        owned->request.graphics->linkedPrograms = owned->linked;
    }
    return owned;
}

struct SplitTableCallParts {
    std::vector<std::shared_ptr<const ShaderRecompiler::SplitTableCallProgram>> programs;
    std::uint32_t vectorCount = 0;
    bool continuation = false;
    bool repeats = false;
    std::shared_ptr<const ShaderRecompiler::TableCallContinuationFrame> frame;
    std::shared_ptr<const std::vector<ShaderRecompiler::TableCallee>> callees;
    std::unordered_map<std::uint64_t, std::size_t> partOf;
    std::mutex mutex;
    std::vector<std::shared_ptr<const ShaderRecompiler::SourceHandle>> handles;
    std::vector<std::pair<bool, bool>> samples;
    std::optional<std::size_t> building;
};

namespace {

bool SplitTableCallsEnabled() {
    static const bool enabled = std::getenv("APS5_SPLIT_TABLE_CALLS") != nullptr;
    return enabled;
}

std::uint64_t HashWords(std::uint64_t hash, std::span<const std::uint32_t> words) {
    for (const auto word : words) {
        hash ^= word;
        hash *= 0x100000001b3ull;
    }
    return hash;
}

}

std::shared_ptr<SplitTableCallParts> SplitTableCallPartsFor(const ShaderRecompiler::RecompileRequest& request, std::uint32_t vectorCount, const std::function<void()>& beforeRead) {
    if (!SplitTableCallsEnabled() || request.shader.stage != ShaderRecompiler::ShaderStage::Compute) return nullptr;
    const auto code = request.shader.code;
    if (std::none_of(code.begin(), code.end(), [](std::uint32_t word) { return (word & 0xff80ff00u) == 0xbe802100u; })) return nullptr;
    const ShaderRecompiler::SwappcInfo swappc{false, request.context.userDataBaseRegister, static_cast<std::uint32_t>(request.context.userData.size()), request.context.waveSize};
    const auto codeHash = HashWords(0xcbf29ce484222325ull, code);
    struct Site {
        std::vector<std::uint32_t> code;
        ShaderRecompiler::RdnaProgram program;
        std::optional<ShaderRecompiler::TableCall> call;
        std::vector<ShaderRecompiler::TableCall> calls;
        bool mergeable = false;
    };
    static std::mutex sitesMutex;
    static std::map<std::array<std::uint64_t, 5>, std::shared_ptr<const Site>> sites;
    const std::array<std::uint64_t, 5> siteKey{request.shader.codeAddress, codeHash, code.size(), static_cast<std::uint64_t>(swappc.userDataBaseRegister) << 32u | swappc.userDataCount, swappc.waveSize};
    std::shared_ptr<const Site> site;
    {
        auto lock = LockPreparation(sitesMutex);
        if (const auto found = sites.find(siteKey); found != sites.end()) site = found->second;
    }
    if (site == nullptr) {
        auto decoded = std::make_shared<Site>();
        decoded->code.assign(code.begin(), code.end());
        decoded->program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(decoded->code);
        if (ShaderRecompiler::FindUserDataCalls(decoded->program, swappc).empty()) {
            auto tableCalls = ShaderRecompiler::FindTableCalls(decoded->program, swappc);
            if (tableCalls.size() == 1u) decoded->call = tableCalls[0];
            decoded->calls = std::move(tableCalls);
            std::string refusal;
            decoded->mergeable = decoded->calls.size() >= 2u && ShaderRecompiler::TableCallSitesMergeable(decoded->program, decoded->calls, refusal);
        }
        auto lock = LockPreparation(sitesMutex);
        if (sites.size() >= 1024u) sites.clear();
        site = sites.emplace(siteKey, std::move(decoded)).first->second;
    }
    const bool multiple = site->mergeable;
    if (!site->call.has_value() && !multiple) return nullptr;
    if (GuestMemory::RefusingWaits()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Callees);
    GuestMemory::NoteWaitPoint();
    const auto& readCall = multiple ? site->calls.front() : *site->call;
#ifdef __APPLE__
    if (readCall.constantPointer && DriverDetail::RetargetPs5DriverMemory(*readCall.constantPointer) != *readCall.constantPointer) return nullptr;
#endif
    if (beforeRead) beforeRead();
    PerformanceTimer reading("Shader.SplitTableCallRead");
    std::shared_ptr<const std::vector<ShaderRecompiler::TableCallee>> read;
    try {
        std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> dependencies;
        read = ReadTableCallees(request, readCall, dependencies, true);
    } catch (const std::exception& error) {
        ShaderRecompiler::RethrowWithText(error, "AGC driver: compute shader " + hexText(request.shader.codeAddress) + " splits the call to a target loaded from a table at program counter " + hexText(readCall.programCounter) + ", but " + error.what());
    }
    const auto& callees = *read;
    ReportTableCallSplit(request.shader.codeAddress, site->program, readCall, callees, request.context.waveSize);
    std::vector<std::uint64_t> key{request.shader.codeAddress, codeHash, vectorCount, request.context.waveSize};
    for (const auto& callee : callees) {
        key.push_back(callee.target);
        key.push_back(*callee.codeHash);
    }
    reading.Finish();
    static std::mutex mutex;
    static std::map<std::vector<std::uint64_t>, std::shared_ptr<SplitTableCallParts>> known;
    {
        std::lock_guard lock(mutex);
        if (const auto found = known.find(key); found != known.end()) return found->second;
        for (const auto& [built, builtParts] : known) {
            if (built.size() < key.size() || !std::equal(key.begin(), key.begin() + 4, built.begin())) continue;
            std::set<std::pair<std::uint64_t, std::uint64_t>> held;
            for (std::size_t index = 4; index + 1 < built.size(); index += 2) held.emplace(built[index], built[index + 1]);
            bool covered = true;
            for (std::size_t index = 4; covered && index + 1 < key.size(); index += 2) covered = held.contains({key[index], key[index + 1]});
            if (covered) return builtParts;
        }
    }
    std::vector<std::uint32_t> mergedCode;
    std::optional<ShaderRecompiler::RdnaProgram> mergedProgram;
    ShaderRecompiler::TableCall mergedCall{};
    if (multiple) {
        for (const bool whole : {false, true}) {
            std::string mergeRefusal;
            auto merged = ShaderRecompiler::MergeTableCalls(site->program, site->calls, callees, whole, mergeRefusal);
            if (!merged) return nullptr;
            auto decodedMerged = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(merged->code);
            std::string continuationRefusal;
            if (!whole && !ShaderRecompiler::ContinueTableCall(decodedMerged, merged->call, callees, vectorCount, continuationRefusal)) continue;
            std::fprintf(stderr, "[gpu] compute shader 0x%llx: %zu table call sites merged into one at pc 0x%x, selecting the site in s%u%s\n", static_cast<unsigned long long>(request.shader.codeAddress), site->calls.size(), merged->call.programCounter, merged->selector, whole ? ", the whole program after its first two instructions continued" : "");
            mergedCode = std::move(merged->code);
            mergedProgram = std::move(decodedMerged);
            mergedCall = merged->call;
            break;
        }
    }
    const auto& program = mergedProgram ? *mergedProgram : site->program;
    const auto& call = mergedProgram ? mergedCall : *site->call;
    std::string refusal;
    const auto split = ShaderRecompiler::SplitTableCall(program, call, callees, request.context.waveSize, refusal);
    auto parts = std::make_shared<SplitTableCallParts>();
    for (std::size_t index = 0; index < callees.size(); ++index) parts->partOf.emplace(callees[index].target, index + 1u);
    if (split) {
        auto built = ShaderRecompiler::BuildSplitTableCallPrograms(program, call, callees, *split, vectorCount);
        parts->programs.push_back(std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(std::move(built.entry)));
        parts->programs.insert(parts->programs.end(), built.callees.begin(), built.callees.end());
        parts->repeats = !built.repeat.code.empty();
        if (parts->repeats) parts->programs.push_back(std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(std::move(built.repeat)));
        parts->programs.push_back(std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(std::move(built.resume)));
        parts->vectorCount = built.stateVectors;
        parts->continuation = built.continuation;
    } else {
        std::string continuationRefusal;
        const auto continuation = ShaderRecompiler::ContinueTableCall(program, call, callees, vectorCount, continuationRefusal);
        static std::mutex reportMutex;
        static std::set<std::array<std::uint64_t, 3>> reported;
        {
            std::lock_guard reportLock(reportMutex);
            const std::uint64_t slots = continuation ? ShaderRecompiler::SplitStateAbi::SlotCount(continuation->registers) : 0u;
            if (reported.insert({request.shader.codeAddress, callees.size(), slots}).second) {
                if (continuation) {
                    std::fprintf(stderr, "[gpu] compute shader 0x%llx: table call at pc 0x%x continues across dispatches from the loop at pc 0x%x, replaying from pc 0x%x, %zu callees, %u state slots\n", static_cast<unsigned long long>(request.shader.codeAddress), call.programCounter, continuation->headerProgramCounter, continuation->replayProgramCounter, callees.size(), ShaderRecompiler::SplitStateAbi::SlotCount(continuation->registers));
                } else {
                    std::fprintf(stderr, "[gpu] compute shader 0x%llx: table call at pc 0x%x neither splits (%s) nor continues (%s)\n", static_cast<unsigned long long>(request.shader.codeAddress), call.programCounter, refusal.c_str(), continuationRefusal.c_str());
                }
            }
        }
        if (!continuation && callees.size() > LinkedTableCallees) {
            throw std::runtime_error("AGC driver: compute shader " + hexText(request.shader.codeAddress) + " calls a target loaded from a table at program counter " + hexText(call.programCounter) + ", but its call table holds " + std::to_string(callees.size()) +
                " distinct targets, more than the " + std::to_string(LinkedTableCallees) + " that are linked, and the call neither splits (" + refusal + ") nor continues (" + continuationRefusal + ")");
        }
        if (!continuation) return nullptr;
        auto frame = ShaderRecompiler::PrepareTableCallContinuation(program, call, *continuation);
        parts->programs.push_back(std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(std::move(frame.entry)));
        parts->programs.resize(callees.size() + 1u);
        parts->programs.push_back(std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(std::move(frame.resume)));
        parts->vectorCount = frame.slots;
        parts->continuation = true;
        parts->frame = std::make_shared<const ShaderRecompiler::TableCallContinuationFrame>(std::move(frame));
        parts->callees = read;
    }
    parts->handles.resize(parts->programs.size());
    parts->samples.resize(parts->programs.size());
    std::lock_guard lock(mutex);
    if (known.size() >= 256u) known.clear();
    return known.emplace(std::move(key), std::move(parts)).first->second;
}

std::size_t SplitTableCallPartCount(const SplitTableCallParts& parts) {
    return parts.programs.size();
}

bool SplitTableCallContinues(const SplitTableCallParts& parts) {
    return parts.continuation;
}

std::optional<std::size_t> SplitTableCallRepeatPart(const SplitTableCallParts& parts) {
    if (!parts.repeats) return std::nullopt;
    return parts.programs.size() - 2u;
}

std::optional<std::size_t> SplitTableCallPartOf(const SplitTableCallParts& parts, std::uint64_t target) {
    const auto found = parts.partOf.find(target);
    if (found == parts.partOf.end()) return std::nullopt;
    return found->second;
}

void NoteSplitTableCallPartBuilding(SplitTableCallParts& parts, std::optional<std::size_t> part) {
    std::lock_guard lock(parts.mutex);
    parts.building = part;
}

std::vector<std::size_t> SplitTableCallPartsToTryFirst(SplitTableCallParts& parts, std::span<const std::size_t> which) {
    std::vector<std::size_t> first;
    std::lock_guard lock(parts.mutex);
    if (!parts.building || std::ranges::find(which, *parts.building) == which.end()) return first;
    std::ranges::copy_if(which, std::back_inserter(first), [&](std::size_t part) { return part == *parts.building || parts.handles[part] == nullptr; });
    return first;
}

static std::atomic<std::uint64_t> splitTableCallPartsPrepared{0};

std::uint64_t SplitTableCallPartsPrepared() {
    return splitTableCallPartsPrepared.load(std::memory_order_relaxed);
}

std::uint32_t SplitTableCallTargetSlot(const SplitTableCallParts& parts) {
    return ShaderRecompiler::SplitStateAbi::TargetSlot(parts.vectorCount);
}

std::uint32_t SplitTableCallStateSlots(const SplitTableCallParts& parts) {
    return ShaderRecompiler::SplitStateAbi::TotalSlots(parts.vectorCount);
}

namespace {

ShaderRecompiler::PreparedShaderInvocation SplitTableCallPartInvocation(SplitTableCallParts& parts, std::size_t part, const ShaderRecompiler::RecompileRequest& request, bool pausePreparation) {
    require(part < parts.programs.size(), "split table call part is out of range");
    std::shared_ptr<const ShaderRecompiler::SplitTableCallProgram> program;
    {
        std::lock_guard lock(parts.mutex);
        program = parts.programs[part];
    }
    if (program == nullptr) {
        const PipelineBuildClockPause pause(pausePreparation);
        require(parts.frame != nullptr && part - 1u < parts.callees->size(), "split table call part has no program");
        auto built = std::make_shared<const ShaderRecompiler::SplitTableCallProgram>(ShaderRecompiler::BuildTableCallContinuationCallee(*parts.frame, (*parts.callees)[part - 1u]));
        std::lock_guard lock(parts.mutex);
        if (parts.programs[part] == nullptr) parts.programs[part] = std::move(built);
        program = parts.programs[part];
    }
    auto source = request;
    source.shader.code = program->code;
    source.context.splitState = program->plan;
    source.context.linkedCallFallbacks = {};
    if (program->shared && source.context.compute.has_value()) source.context.compute->ldsSizeDwords = 0;
    std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
    while (handle == nullptr) {
        {
            std::lock_guard lock(parts.mutex);
            source.context.convertedSamples = parts.samples[part].first;
            source.context.layerRowSamples = parts.samples[part].second;
            handle = parts.handles[part];
        }
        if (handle != nullptr) break;
        auto prepared = [&] {
            const PipelineBuildClockPause pause(pausePreparation);
            return PrepareShaderWithDiagnostics(source);
        }();
        std::lock_guard lock(parts.mutex);
        if (parts.samples[part] != std::pair{source.context.convertedSamples, source.context.layerRowSamples}) continue;
        if (parts.handles[part] == nullptr) parts.handles[part] = std::move(prepared);
        handle = parts.handles[part];
    }
    auto invocationRequest = source;
    invocationRequest.shader.code = ShaderRecompiler::GetPreparedCode(*handle);
    auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(invocationRequest, handle);
    if (!invocation.has_value()) throw std::runtime_error("AGC driver: a split table call part does not match its prepared shader");
    return std::move(*invocation);
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> MaterializeSplitTableCallPart(const ShaderRecompiler::PreparedShaderInvocation& invocation, const ShaderRecompiler::ResourceCapture& capture, bool pausePreparation) {
    if (pausePreparation && PipelineBuildClockPause::Enabled()) {
        if (auto memoized = invocation.MaterializeIfMemoized(capture)) return memoized;
    }
    const PipelineBuildClockPause pause(pausePreparation);
    return invocation.Materialize(capture);
}

constexpr std::size_t ParallelStackBytes = 64u << 20u;
constexpr std::size_t SpeculativeTasksPerThread = 8u;

struct ParallelRun {
    std::function<void(std::size_t)> work;
    std::size_t count = 0;
    std::atomic<std::size_t> next{0};
};

void* RunParallelWorker(void* argument) {
    auto& run = *static_cast<ParallelRun*>(argument);
    for (auto index = run.next.fetch_add(1); index < run.count; index = run.next.fetch_add(1)) run.work(index);
    return nullptr;
}

#ifdef _WIN32
unsigned __stdcall RunParallelWindowsWorker(void* argument) {
    RunParallelWorker(argument);
    return 0;
}
#endif

void RunParallel(std::size_t count, const std::function<void(std::size_t)>& work) {
    ParallelRun run{work, count};
    auto helpers = std::min<std::size_t>(count, std::max(1u, std::thread::hardware_concurrency() / 2u)) - (count != 0 ? 1u : 0u);
#ifdef _WIN32
    std::vector<HANDLE> threads;
    try {
        threads.reserve(helpers);
    } catch (const std::bad_alloc&) {
        helpers = 0;
    }
    for (std::size_t index = 0; index < helpers; ++index) {
        const auto thread = _beginthreadex(nullptr, static_cast<unsigned>(ParallelStackBytes), &RunParallelWindowsWorker, &run, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (thread != 0) threads.push_back(reinterpret_cast<HANDLE>(thread));
    }
    RunParallelWorker(&run);
    for (const auto thread : threads) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
#else
    std::vector<pthread_t> threads;
    try {
        threads.reserve(helpers);
    } catch (const std::bad_alloc&) {
        helpers = 0;
    }
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, ParallelStackBytes);
    for (std::size_t index = 0; index < helpers; ++index) {
        pthread_t thread;
        if (pthread_create(&thread, &attributes, &RunParallelWorker, &run) == 0) threads.push_back(thread);
    }
    pthread_attr_destroy(&attributes);
    RunParallelWorker(&run);
    for (const auto thread : threads) pthread_join(thread, nullptr);
#endif
}

}

SplitTableCallPart CompileSplitTableCallPart(ShaderMemory& memory, SplitTableCallParts& parts, std::size_t part, const ShaderRecompiler::RecompileRequest& request, bool pausePreparation) {
    while (true) {
        auto invocation = SplitTableCallPartInvocation(parts, part, request, pausePreparation);
        try {
            auto capture = memory.Capture(invocation);
            return {capture, MaterializeSplitTableCallPart(invocation, *capture, pausePreparation)};
        } catch (const ShaderRecompiler::ConvertedSampleRequired&) {
            if (invocation.Request().context.convertedSamples) throw;
            std::lock_guard lock(parts.mutex);
            if (!std::exchange(parts.samples[part].first, true)) parts.handles[part] = nullptr;
        } catch (const ShaderRecompiler::LayerRowSamplesRequired&) {
            if (invocation.Request().context.layerRowSamples) throw;
            std::lock_guard lock(parts.mutex);
            if (!std::exchange(parts.samples[part].second, true)) parts.handles[part] = nullptr;
        }
    }
}

std::vector<SplitTableCallPart> CompileSplitTableCallParts(std::span<ShaderMemory* const> memories, SplitTableCallParts& parts, std::span<const std::size_t> which, const ShaderRecompiler::RecompileRequest& request, bool pausePreparation) {
    require(memories.size() == which.size(), "split table call parts and their memories differ in count");
    splitTableCallPartsPrepared.fetch_add(which.size(), std::memory_order_relaxed);
    std::vector<SplitTableCallPart> compiled(memories.size());
    std::vector<std::optional<ShaderRecompiler::PreparedShaderInvocation>> invocations(memories.size());
    std::vector<char> retry(memories.size(), 0);
    std::vector<std::exception_ptr> failures(memories.size());
    std::vector<char> sampled(memories.size(), 0);
    const bool pipelined = DrawPipeline::Active();
    const auto compile = [&](std::size_t part) {
        DrawPipeline::Active() = pipelined;
        try {
            invocations[part] = SplitTableCallPartInvocation(parts, which[part], request, pausePreparation);
            compiled[part].capture = memories[part]->Capture(*invocations[part]);
        } catch (const ShaderRecompiler::ConvertedSampleRequired&) {
            retry[part] = 1;
            return;
        } catch (const ShaderRecompiler::LayerRowSamplesRequired&) {
            retry[part] = 1;
            return;
        } catch (...) {
            failures[part] = std::current_exception();
            return;
        }
        try {
            compiled[part].result = MaterializeSplitTableCallPart(*invocations[part], *compiled[part].capture, pausePreparation);
        } catch (const ShaderRecompiler::ConvertedSampleRequired&) {
            sampled[part] = 1;
        } catch (const ShaderRecompiler::LayerRowSamplesRequired&) {
            sampled[part] = 1;
        } catch (...) {
            failures[part] = std::current_exception();
        }
    };
    {
        const HostStall::Scope stall(memories.size() > 1);
        RunParallel(memories.size(), compile);
    }
    for (std::size_t part = 0; part < memories.size(); ++part) {
        if (failures[part] != nullptr) std::rethrow_exception(failures[part]);
        if (retry[part] != 0 || sampled[part] != 0) compiled[part] = CompileSplitTableCallPart(*memories[part], parts, which[part], request, pausePreparation);
    }
    return compiled;
}

void ForEachSplitTableCallPart(std::size_t count, const std::function<void(std::size_t)>& work) {
    static const bool parallel = [] {
        const char* value = std::getenv("APS5_PARALLEL_SPLIT_PART_BUILDS");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }();
    if (parallel) {
        const HostStall::Scope stall;
        std::mutex failureMutex;
        std::exception_ptr failure;
        RunParallel(count, [&](std::size_t index) {
            const CompileMemory::Batch batch;
            try {
                work(index);
            } catch (...) {
                std::lock_guard lock(failureMutex);
                if (!failure) failure = std::current_exception();
            }
        });
        if (failure) std::rethrow_exception(failure);
        return;
    }
    for (std::size_t index = 0; index < count; ++index) work(index);
}

namespace {

struct PendingPreparation {
    std::mutex mutex;
    std::condition_variable done;
    bool finished = false;
    bool waited = false;
    std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
    std::exception_ptr failure;
};

struct PendingPreparations {
    std::mutex mutex;
    std::map<std::tuple<const ShaderSnapshot*, std::size_t, std::uint64_t>, std::shared_ptr<PendingPreparation>> byKey;
};

PendingPreparations& pendingPreparations() {
    static auto* pending = new PendingPreparations();
    return *pending;
}

std::shared_ptr<const ShaderRecompiler::SourceHandle> PrepareAtUse(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& source, std::span<const std::uint64_t> key, bool deferPreparation) {
    const std::array<std::uint32_t, 4> layoutWords{
        source.layout.descriptorSet,
        source.layout.firstBinding,
        source.layout.pushConstantOffsetBytes,
        source.layout.pushConstantSizeBytes
    };
    const auto keyWords = std::span<const std::uint32_t>(reinterpret_cast<const std::uint32_t*>(key.data()), key.size() * 2u);
    const auto flags = (source.context.convertedSamples ? 1u : 0u) | (source.context.layerRowSamples ? 2u : 0u);
    const auto layoutHash = ShaderRecompiler::HashSpirvWords(layoutWords, flags);
    const std::tuple id{&snapshot, codeOffset, ShaderRecompiler::HashSpirvWords(source.shader.code, ShaderRecompiler::HashSpirvWords(keyWords, layoutHash))};
    auto& pending = pendingPreparations();
    std::shared_ptr<PendingPreparation> job;
    bool started = false;
    {
        std::lock_guard lock(pending.mutex);
        auto& slot = pending.byKey[id];
        if (slot == nullptr) {
            slot = std::make_shared<PendingPreparation>();
            started = true;
        }
        job = slot;
    }
    if (!deferPreparation) {
        if (!started) {
            std::unique_lock jobLock(job->mutex);
            job->done.wait(jobLock, [&] { return job->finished; });
            if (job->failure != nullptr) std::rethrow_exception(job->failure);
            return job->handle;
        }
        std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
        struct Complete {
            PendingPreparations& pending;
            const std::tuple<const ShaderSnapshot*, std::size_t, std::uint64_t>& id;
            const std::shared_ptr<PendingPreparation>& job;
            std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
            std::exception_ptr failure;
            ~Complete() {
                {
                    std::lock_guard jobLock(job->mutex);
                    job->handle = std::move(handle);
                    job->failure = failure;
                    job->finished = true;
                }
                job->done.notify_all();
                std::lock_guard lock(pending.mutex);
                if (const auto found = pending.byKey.find(id); found != pending.byKey.end() && found->second == job) pending.byKey.erase(found);
            }
        } complete{pending, id, job, {}, {}};
        try {
            handle = PrepareShaderWithDiagnostics(source);
            complete.handle = handle;
        } catch (...) {
            complete.failure = std::current_exception();
            throw;
        }
        return handle;
    }
    if (started) {
        try {
            const auto owned = OwnRecompileRequest(source, source.context.memory);
            SubmitLibraryPrebuild([job, owned] {
                std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
                std::exception_ptr failure;
                try {
                    handle = PrepareShaderWithDiagnostics(owned->request);
                } catch (...) {
                    failure = std::current_exception();
                }
                {
                    std::lock_guard lock(job->mutex);
                    job->handle = std::move(handle);
                    job->failure = failure;
                    job->finished = true;
                }
                job->done.notify_all();
            });
        } catch (...) {
            {
                std::lock_guard lock(job->mutex);
                job->failure = std::current_exception();
                job->finished = true;
            }
            job->done.notify_all();
            {
                std::lock_guard lock(pending.mutex);
                if (const auto found = pending.byKey.find(id); found != pending.byKey.end() && found->second == job) pending.byKey.erase(found);
            }
            throw;
        }
    }
    AwaitBackgroundJob(job->mutex, job->finished, job->waited);
    std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
    std::exception_ptr failure;
    {
        std::lock_guard lock(job->mutex);
        if (!job->finished) throw DrawCompilePending("the draw's shader is still being prepared in the background");
        handle = job->handle;
        failure = job->failure;
    }
    {
        std::lock_guard lock(pending.mutex);
        if (const auto found = pending.byKey.find(id); found != pending.byKey.end() && found->second == job) pending.byKey.erase(found);
    }
    if (failure != nullptr) std::rethrow_exception(failure);
    return handle;
}

}

ShaderRecompiler::PreparedShaderInvocation InvocationFor(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, bool deferPreparation, std::shared_ptr<const PreparedShaderState::UserDataLink>* linking, bool pausePreparation) {
    require(codeOffset < snapshot.code.size(), "prepared shader code offset is outside the snapshot");
    const auto code = std::span(snapshot.code).subspan(codeOffset);
    require(request.shader.code.data() == code.data() && request.shader.code.size() == code.size(), "prepared invocation does not refer to registered code");
    const auto link = LinkUserDataCallees(request, snapshot, codeOffset, linking != nullptr);
    if (linking != nullptr) *linking = link != nullptr && !link->dependencies.empty() ? link : nullptr;
    const auto shared = link != nullptr ? link->linked : nullptr;
    ShaderRecompiler::LinkedCalls tail;
    if (shared == nullptr || shared->code.empty()) tail.code = LinkGraphicsUserDataTail(request, snapshot);
    const auto& linked = shared != nullptr && tail.code.empty() ? *shared : tail;
    auto source = request;
    if (!linked.code.empty()) {
        source.shader.code = linked.code;
        source.context.linkedCallFallbacks = linked.fallbacks;
    }
    auto lock = LockPreparation(snapshot.prepared->mutex);
    if (deferPreparation && snapshot.prepared->pending && !GuestMemory::RefusingWaits()) {
        GuestMemory::NoteWaitPoint();
        PrioritizeRegistrationPreparation(*snapshot.prepared);
        auto& prepared = *snapshot.prepared;
        lock.unlock();
        const bool settled = AwaitBackgroundJob(prepared.mutex, prepared.pending, prepared.pendingWaited, false);
        lock.lock();
        if (!settled || prepared.pending) {
            lock.unlock();
            throw DrawCompilePending("the draw's shader is still being prepared at registration");
        }
    }
    AwaitRegisteredPreparation(*snapshot.prepared, lock);
    if (std::ranges::find(snapshot.prepared->convertedSamples, codeOffset) != snapshot.prepared->convertedSamples.end()) source.context.convertedSamples = true;
    if (std::ranges::find(snapshot.prepared->layerRowSamples, codeOffset) != snapshot.prepared->layerRowSamples.end()) source.context.layerRowSamples = true;
    auto invocationRequest = source;
    struct PreparedKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, PreparedKeyStorage>();
    ShaderRecompiler::BuildPreparedShaderKey(source, key);
    PreparedAtUse preparedAtUse;
    if (!snapshot.prepared->deferredAbis.empty() || snapshot.prepared->deferredPreparing) {
        if (deferPreparation) {
            static_cast<void>(StartDeferredAbisInBackground(snapshot, lock));
        } else {
            const PipelineBuildClockPause pause(pausePreparation);
            preparedAtUse = PrepareDeferredAbis(snapshot, lock);
        }
    }
    for (auto& entry : snapshot.prepared->entries) {
        if (entry.codeOffset != codeOffset) continue;
        invocationRequest.shader.code = ShaderRecompiler::GetPreparedCode(*entry.handle);
        if (!linked.code.empty() && !std::ranges::equal(invocationRequest.shader.code, linked.code)) continue;
        if (auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(invocationRequest, entry.handle, key)) {
            NoteMatchedEntry(entry, preparedAtUse);
            return std::move(*invocation);
        }
    }
    if (GuestMemory::RefusingWaits()) PrepareSpeculatively(snapshot, codeOffset, source);
    GuestMemory::NoteWaitPoint();
    NoteOwnPreparation(preparedAtUse);
    ReportPreparedAtUse(snapshot, source);
    lock.unlock();
    std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
    {
        const PipelineBuildClockPause pause(pausePreparation && !deferPreparation);
        handle = PrepareAtUse(snapshot, codeOffset, source, key, deferPreparation);
    }
    invocationRequest = source;
    invocationRequest.shader.code = ShaderRecompiler::GetPreparedCode(*handle);
    auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(invocationRequest, handle, key);
    if (!invocation.has_value()) {
        const PipelineBuildClockPause pause(pausePreparation && !deferPreparation);
        handle = PrepareShaderWithDiagnostics(source);
        invocationRequest.shader.code = ShaderRecompiler::GetPreparedCode(*handle);
        invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(invocationRequest, handle, key);
    }
    if (!invocation.has_value()) throw std::runtime_error("AGC driver: an artifact prepared at use does not match its invocation");
    lock.lock();
    const auto duplicate = std::ranges::any_of(snapshot.prepared->entries, [&](const auto& existing) { return existing.codeOffset == codeOffset && existing.handle->artifact == handle->artifact; });
    if (!duplicate) snapshot.prepared->entries.push_back({codeOffset, std::move(handle)});
    return std::move(*invocation);
}

std::shared_ptr<const ShaderRecompiler::ResourceCapture> CaptureInvocation(ShaderMemory& memory, const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, ShaderRecompiler::PreparedShaderInvocation& invocation, std::shared_ptr<const PreparedShaderState::UserDataLink>* linking, bool pausePreparation) {
    const auto record = [&](std::vector<std::size_t>& offsets) {
        auto lock = LockPreparation(snapshot.prepared->mutex);
        if (std::ranges::find(offsets, codeOffset) == offsets.end()) offsets.push_back(codeOffset);
    };
    ShaderRecompiler::NanSpeculationRetryScope retry(request.shader.codeAddress, static_cast<std::uint32_t>(request.shader.stage));
    const auto abandon = [&] { retry.Abandoned(); };
    while (true) {
        try {
            if (GuestMemory::RefusingWaits() && invocation.PlanReleased()) LoadPlanSpeculatively(invocation);
            auto capture = memory.Capture(invocation);
            retry.Succeeded();
            return capture;
        } catch (const ShaderRecompiler::ConvertedSampleRequired&) {
            if (invocation.Request().context.convertedSamples) { abandon(); throw; }
            if (GuestMemory::RefusingWaits()) { abandon(); GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation); }
            record(snapshot.prepared->convertedSamples);
        } catch (const ShaderRecompiler::LayerRowSamplesRequired&) {
            if (invocation.Request().context.layerRowSamples) { abandon(); throw; }
            if (GuestMemory::RefusingWaits()) { abandon(); GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation); }
            record(snapshot.prepared->layerRowSamples);
        } catch (const ShaderRecompiler::NanSpeculationRetry&) {
            retry.Retried();
        } catch (...) {
            abandon();
            throw;
        }
        try {
            invocation = InvocationFor(snapshot, codeOffset, request, false, linking, pausePreparation);
        } catch (...) {
            abandon();
            throw;
        }
    }
}
namespace {

template<typename TRegisters>
std::optional<ShaderRecompiler::ShaderFloatMode> DecodeFloatMode(const TRegisters& registers, std::uint8_t type) {
    std::uint32_t rsrc1;
    std::uint32_t fp16OverflowBit;
    switch (type) {
    case 0: rsrc1 = 0x212; fp16OverflowBit = 26; break;
    case 1: rsrc1 = 0x00a; fp16OverflowBit = 29; break;
    case 2: case 4: case 6: rsrc1 = 0x08a; fp16OverflowBit = 31; break;
    case 3: case 5: case 7: rsrc1 = 0x10a; fp16OverflowBit = 30; break;
    default: return std::nullopt;
    }
    const auto found = registers.find(rsrc1);
    if (found == registers.end()) return std::nullopt;
    const auto value = found->second;
    return ShaderRecompiler::ShaderFloatMode{(value >> 12u) & 0xffu, ((value >> 21u) & 1u) != 0u, ((value >> 23u) & 1u) != 0u, ((value >> fp16OverflowBit) & 1u) != 0u};
}

}

std::optional<ShaderRecompiler::ShaderFloatMode> RegisteredFloatMode(const ShaderSnapshot& snapshot) {
    if (snapshot.registeredState == nullptr) return std::nullopt;
    return DecodeFloatMode(snapshot.registeredState->shader, snapshot.type);
}

std::optional<ShaderRecompiler::ShaderFloatMode> DispatchFloatMode(const ShaderSnapshot& snapshot, const Registers& live) {
    if (snapshot.registeredState != nullptr) return RegisteredFloatMode(snapshot);
    return DecodeFloatMode(live, snapshot.type);
}

namespace {

std::atomic<std::uint64_t> pushlessPixelVariantsSkipped{0};

}

std::uint64_t PushlessPixelVariantsSkipped() {
    return pushlessPixelVariantsSkipped.load(std::memory_order_relaxed);
}

std::vector<ShaderRecompiler::RecompileRequest> RegistrationRequests(const ShaderRecompiler::RecompileRequest& request) {
    std::vector<ShaderRecompiler::RecompileRequest> requests{request};
    if (request.context.compute) {
        requests.push_back(request);
        requests.back().context.compute->partialThreads = {1, 1, 1};
    } else if (request.context.pixel && !request.target.fixedPushSlots) {
        requests.push_back(request);
        requests.back().layout.pushConstantSizeBytes = 0;
    }
    return requests;
}

namespace {

template<typename TValue>
std::vector<TValue> ReadHeaderArray(const ShaderSnapshot& snapshot, const TValue* pointer, std::size_t count) {
    if (count == 0) return {};
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address < snapshot.headerAddress || address - snapshot.headerAddress > snapshot.header.size()) throw std::runtime_error("AGC driver: shader metadata is outside the registered header");
    const auto offset = static_cast<std::size_t>(address - snapshot.headerAddress);
    if (count > (snapshot.header.size() - offset) / sizeof(TValue)) throw std::runtime_error("AGC driver: truncated shader metadata");
    std::vector<TValue> result(count);
    std::memcpy(result.data(), snapshot.header.data() + offset, count * sizeof(TValue));
    return result;
}

Shader ReadHeader(const ShaderSnapshot& snapshot) {
    Shader header;
    std::memcpy(&header, snapshot.header.data(), sizeof(header));
    return header;
}

DecodedShaderState DecodeRegisteredState(const ShaderSnapshot& snapshot, DecodedShaderState state = {{}, InitialContextRegisters(), {{0x24a, 0}, {0x24b, 0}}}) {
    const auto header = ReadHeader(snapshot);
    for (const auto reg : ReadHeaderArray(snapshot, header.sh_registers, header.num_sh_registers)) {
        state.shader.insert_or_assign(reg.offset, reg.value);
    }
    for (const auto reg : ReadHeaderArray(snapshot, header.cx_registers, header.num_cx_registers)) {
        state.context.insert_or_assign(reg.offset, reg.value);
    }
    if (header.specials != nullptr) {
        const auto special = ReadHeaderArray(snapshot, header.specials, 1).front();
        state.context[special.vgt_shader_stages_en.offset] = special.vgt_shader_stages_en.value;
        if (special.vgt_gs_out_prim_type.offset != 0) state.context[special.vgt_gs_out_prim_type.offset] = special.vgt_gs_out_prim_type.value;
        state.userConfig[special.ge_cntl.offset] = special.ge_cntl.value;
        state.userConfig[special.ge_user_vgpr_en.offset] = special.ge_user_vgpr_en.value;
    }
    return state;
}

std::uint32_t RegisterValue(const Registers& registers, std::uint32_t offset) {
    const auto found = registers.find(offset);
    if (found == registers.end()) throw std::runtime_error("AGC driver: missing static shader ABI register " + std::to_string(offset));
    return found->second;
}

void BuildRegisteredAbiKey(const QueueState& state, const VulkanDevice& device, std::vector<std::uint64_t>& key) {
    key.clear();
    key.reserve(7u + state.shader.size() + state.context.size() + state.userConfig.size());
    key.insert(key.end(), {device.Serial(), ShaderRecompiler::DebugProbeActive(), ShaderRecompiler::RayTracingStrict(), ShaderRecompiler::RayTracingMiss()});
    for (const auto* registers : {&state.shader, &state.context, &state.userConfig}) {
        key.push_back(registers->size());
        registers->ForEach([&](std::uint32_t offset, std::uint32_t value) { key.push_back((static_cast<std::uint64_t>(offset) << 32u) | value); });
    }
}

struct RegisteredPreparation {
    std::size_t codeOffset = 0;
    bool registration = false;
    ShaderRecompiler::SwappcInfo swappc{};
    std::vector<std::uint32_t> userData;
    std::array<ShaderRecompiler::MemoryRegion, 2> memory{};
    std::optional<ShaderRecompiler::RecompileRequest> request;
    std::vector<std::uint64_t> abiKey;
    std::shared_ptr<VulkanDevice> prebuildDevice;
    std::uint64_t program = 0;
    bool backgroundProgramChecks = false;
    bool unroutedBarrierDefers = false;
};

bool RegistrationPrepareWithinMemoryBudget();
void LogRegistrationPrepareDeferred();

enum class ProgramChecks { Inline, Background };

void LogRegistrationDeferral(std::uint64_t codeAddress, const char* reason) {
    APS5_LOG_ERR("Shader 0x%llx could not be prepared at registration (%s); preparing it when it is used", static_cast<unsigned long long>(codeAddress), reason);
}

bool ProgramHasBarrier(const ShaderRecompiler::RdnaProgram& program) {
    return std::ranges::any_of(program.instructions, [](const auto& instruction) {
        return instruction.op == ShaderRecompiler::RdnaOpcode::SBarrier;
    });
}

std::optional<std::string> UnresolvableSwappcReason(const ShaderRecompiler::RdnaProgram& program, const ShaderRecompiler::SwappcInfo& swappc) {
    const auto counter = ShaderRecompiler::UnresolvableSwappcTarget(program, &swappc);
    if (!counter) return std::nullopt;
    char reason[96];
    std::snprintf(reason, sizeof(reason), "its s_swappc_b64 at program counter 0x%x calls a computed target", *counter);
    return std::string(reason);
}

std::optional<std::string> RegisteredProgramDeferral(const RegisteredPreparation& plan) {
    ShaderRecompiler::RdnaProgram decoded;
    try {
        decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(plan.request->shader.code);
    } catch (const ShaderRecompiler::UnsupportedInstructionError& error) {
        return std::string(error.what());
    }
    if (plan.unroutedBarrierDefers && ProgramHasBarrier(decoded)) return std::string("its s_barrier depends on draw routing");
    return UnresolvableSwappcReason(decoded, plan.swappc);
}

std::unique_ptr<RegisteredPreparation> PlanRegistered(const ShaderSnapshot& snapshot, const VulkanDevice& device, const QueueState& state, bool registration, bool* deferred = nullptr, ProgramChecks checks = ProgramChecks::Inline) {
    if (registration && std::getenv("APS5_LAZY_SHADER_PREPARE") == nullptr && !RegistrationPrepareWithinMemoryBudget()) {
        if (deferred != nullptr) *deferred = true;
        LogRegistrationPrepareDeferred();
        return {};
    }
    using Stage = ShaderRecompiler::ShaderStage;
    const auto header = ReadHeader(snapshot);
    std::uint32_t programRegister;
    std::uint32_t resourceRegister;
    std::uint32_t firstUser = 0;
    Stage stage;
    switch (snapshot.type) {
    case 0: stage = Stage::Compute; programRegister = 0x20c; resourceRegister = 0x213; break;
    case 1: stage = Stage::Fragment; programRegister = 0x008; resourceRegister = 0x00b; break;
    case 2: stage = Stage::Vertex; programRegister = 0x0c8; resourceRegister = 0x08b; firstUser = 8; break;
    case 4: stage = Stage::Mesh; programRegister = 0x0c8; resourceRegister = 0x08b; break;
    case 3: case 5: case 8: return {};
    case 6: stage = Stage::Mesh; programRegister = 0x088; resourceRegister = 0x08b; break;
    case 7: stage = Stage::TessellationControl; programRegister = 0x108; resourceRegister = 0x10b; break;
    default:
        if (registration) {
            APS5_LOG_ERR("Shader 0x%llx has unsupported registered shader type %u; it is not prepared at registration", static_cast<unsigned long long>(snapshot.codeAddress), static_cast<unsigned>(snapshot.type));
            return nullptr;
        }
        throw std::runtime_error("AGC driver: unsupported registered shader type " + std::to_string(snapshot.type));
    }
    const auto defer = [&](const char* reason) {
        LogRegistrationDeferral(snapshot.codeAddress, reason);
        *deferred = true;
        return std::unique_ptr<RegisteredPreparation>{};
    };
    if (deferred != nullptr && (!state.shader.contains(programRegister) || !state.shader.contains(programRegister + 1))) return defer("its program address is not in the shader registers");
    const auto high = RegisterValue(state.shader, programRegister + 1);
    if ((high & ~0xffu) != 0) throw std::runtime_error("AGC driver: invalid registered program address");
    const auto address = (static_cast<std::uint64_t>(RegisterValue(state.shader, programRegister)) << 8u) | (static_cast<std::uint64_t>(high) << 40u);
    if (address < snapshot.codeAddress || address - snapshot.codeAddress >= snapshot.code.size() * 4u) throw std::runtime_error("AGC driver: registered entry point is outside shader code");
    const auto codeOffset = static_cast<std::size_t>((address - snapshot.codeAddress) / 4u);
    const auto code = std::span(snapshot.code).subspan(codeOffset);
    auto plan = std::make_unique<RegisteredPreparation>();
    plan->codeOffset = codeOffset;
    plan->program = address;
    ShaderRecompiler::RdnaProgram decoded;
    plan->registration = registration;
    const bool background = checks == ProgramChecks::Background && registration && deferred != nullptr;
    plan->backgroundProgramChecks = background;
    if (!background) {
        try {
            decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
        } catch (const ShaderRecompiler::UnsupportedInstructionError& error) {
            if (deferred == nullptr) throw;
            return defer(error.what());
        }
    }
    std::optional<ShaderRecompiler::ShaderComputeStageInfo> compute;
    std::optional<ShaderRecompiler::ShaderPixelStageInfo> pixel;
    std::optional<ShaderRecompiler::ShaderVertexStageInfo> vertex;
    std::optional<ShaderRecompiler::GraphicsCompileContext> graphics;
    std::uint32_t wave;
    const auto resources = RegisterValue(state.shader, resourceRegister);
    auto userCount = (resources >> 1u) & 0x1fu;
    if (stage != Stage::Compute) userCount |= ((resources >> 27u) & 1u) << 5u;
    if (userCount > 32) throw std::runtime_error("AGC driver: static user SGPR count exceeds the register bank");
    if (stage == Stage::Compute) {
        compute = Graphics::DecodeComputeStageInfo(state.shader, snapshot.header);
        if (header.specials == nullptr) {
            if (deferred != nullptr) return defer("its header has no specials to give its wave size");
            return {};
        }
        const auto special = ReadHeaderArray(snapshot, header.specials, 1).front();
        wave = (special.dispatch_modifier & 0x8000u) != 0 ? 32u : 64u;
    } else if (stage == Stage::Fragment) {
        const auto count = RegisterValue(state.context, 0x1b6) & 0x3fu;
        if (registration && count != 0) return nullptr;
        pixel = Graphics::DecodePixelStageInfo(state.context, {});
        const auto& capabilities = device.Target().supportedCapabilities;
        if (pixel->stencilRefExportEnable && std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityStencilExportEXT)) == capabilities.end()) return nullptr;
        wave = pixel->wave32 ? 32u : 64u;
    } else {
        const auto routing = RegisterValue(state.context, 0x2d5);
        wave = (routing & (stage == Stage::TessellationControl ? 0x00200000u : 0x00400000u)) != 0 ? 32u : 64u;
        const bool unroutedBarrier = !background && routing == 0 && ProgramHasBarrier(decoded);
        plan->unroutedBarrierDefers = background && stage == Stage::Vertex && routing == 0;
        if (registration && stage == Stage::Vertex && (((routing & 0x02002024u) == 0x2000u && ProgramUsesWorkgroup(snapshot, codeOffset)) || unroutedBarrier)) {
            if (unroutedBarrier && deferred != nullptr) return defer("its s_barrier depends on draw routing");
            return nullptr;
        }
        if ((routing & 0x20u) != 0 || stage == Stage::Mesh || (routing & 4u) != 0 || ((routing >> 3u) & 3u) == 1u) {
            if (registration) return {};
            auto stageState = state;
            stageState.context[0x1b6] = 0;
            const auto stages = Graphics::DecodeShaderStages(stageState);
            if (stages.tessellationGeometry) return {};
            graphics = ShaderRecompiler::GraphicsCompileContext{0, {}, stages.mesh, stages.tessellation, {}};
            if (stages.mesh) { stage = Stage::Mesh; firstUser = 0; }
            if (stages.tessellation && snapshot.type == 2) stage = Stage::TessellationEvaluation;
        }
        if (firstUser == 0) userCount += 8;
    }
    plan->userData.resize(userCount);
    if (stage != Stage::Compute && stage != Stage::Fragment && snapshot.type != 6) {
        vertex = Graphics::DecodeVertexStageInfo(snapshot.header, snapshot.headerAddress, plan->userData, nullptr, true, 8u - firstUser);
        const auto outputs = state.context.find(0x207u);
        if (vertex && outputs != state.context.end()) vertex->paClVsOutCntl = PositionExportLayout(&snapshot, codeOffset, std::span(snapshot.code).subspan(codeOffset), outputs->second);
    }
    plan->swappc = {vertex.has_value(), firstUser, userCount};
    if (deferred != nullptr && !background) {
        if (const auto reason = UnresolvableSwappcReason(decoded, plan->swappc)) return defer(reason->c_str());
    }
    plan->memory = {{{snapshot.codeAddress, std::as_bytes(std::span(snapshot.code))}, {snapshot.headerAddress, snapshot.header}}};
    auto& request = plan->request.emplace(ShaderRecompiler::RecompileRequest{{stage, address, code, snapshot.headerAddress, snapshot.header}, {wave, firstUser, plan->userData, compute, pixel, vertex, plan->memory, RegisteredFloatMode(snapshot)}, stage == Stage::Compute ? device.ComputeTarget(wave) : device.Target(), {0, 0, 0, 128}, graphics});
    if (graphics && graphics->mesh) request.layout.pushConstantSizeBytes = ShaderRecompiler::MeshDrawPushOffsetBytes;
    if (graphics && graphics->tessellation) request.layout.pushConstantSizeBytes = ShaderRecompiler::TessellationLevelPushOffsetBytes;
    if (pixel && device.GraphicsPipelineLibraries()) request.layout.pushConstantOffsetBytes = Graphics::FixedPushOffset(Stage::Fragment);
    return plan;
}

bool LibraryPrebuildEnabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("APS5_LIBRARY_PREBUILD");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }();
    return enabled;
}

void PrebuildStageLibrary(const std::shared_ptr<VulkanDevice>& device, const Graphics::ShaderStages& stages, ShaderRecompiler::ShaderStage stage, std::shared_ptr<const ShaderRecompiler::RecompileResult> result, std::uint32_t pushOffset, std::uint64_t program) {
    if (!LibraryPrebuildEnabled() || result == nullptr || (stage != ShaderRecompiler::ShaderStage::Vertex && stage != ShaderRecompiler::ShaderStage::Fragment)) return;
    SubmitLibraryPrebuild([device, stages, stage, result = std::move(result), pushOffset] {
        const std::array<Graphics::CompiledShader, 1> shaders{{{stage, result.get(), pushOffset}}};
        try {
            static_cast<void>(device->PrebuildGraphicsLibrariesAhead(stages, shaders));
        } catch (const std::exception& error) {
            APS5_LOG_OUT("shader library prebuild skipped: %s", error.what());
        }
    }, program);
}

std::vector<PreparedShaders::Entry> PrepareRegistered(RegisteredPreparation& plan) {
    const auto& request = *plan.request;
    const auto requests = RegistrationRequests(request);
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (profile && request.context.pixel && request.target.fixedPushSlots) pushlessPixelVariantsSkipped.fetch_add(1, std::memory_order_relaxed);
    std::vector<PreparedShaders::Entry> entries;
    ShaderRecompiler::ShaderPreparationContext preparation;
    const auto append = [&](const ShaderRecompiler::RecompileRequest& variant) {
        PerformanceTimer timing("Shader.PrepareArtifact");
        entries.push_back({plan.codeOffset, PrepareShaderWithDiagnostics(variant, &preparation)});
    };
    append(requests.front());
    if (plan.prebuildDevice != nullptr && request.target.registrationModules && request.shader.stage == ShaderRecompiler::ShaderStage::Fragment && LibraryPrebuildEnabled()) {
        try {
            PrebuildStageLibrary(plan.prebuildDevice, {Graphics::ShaderPath::Vertex, 0u, 32u, request.context.waveSize, {}, {}}, request.shader.stage, ShaderRecompiler::RegistrationResult(request, *entries.front().handle), request.layout.pushConstantOffsetBytes, plan.program);
        } catch (const std::exception& error) {
            APS5_LOG_OUT("shader library prebuild skipped: %s", error.what());
        }
    }
    for (std::size_t index = 1; index < requests.size(); ++index) append(requests[index]);
    if (plan.registration) {
        for (const auto& entry : entries) {
            if (entry.handle != nullptr) ShaderRecompiler::ReleaseUndrawnResourcePlan(*entry.handle);
        }
    }
    return entries;
}

std::vector<PreparedShaders::Entry> PrepareRegistered(const ShaderSnapshot& snapshot, const VulkanDevice& device, const QueueState& state, bool registration, bool* deferred = nullptr) {
    const auto plan = PlanRegistered(snapshot, device, state, registration, deferred);
    return plan != nullptr ? PrepareRegistered(*plan) : std::vector<PreparedShaders::Entry>{};
}

PreparedAtUse PrepareDeferredAbis(const ShaderSnapshot& snapshot, std::unique_lock<std::mutex>& lock) {
    if (GuestMemory::RefusingWaits()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    GuestMemory::NoteWaitPoint();
    auto& prepared = *snapshot.prepared;
    if (prepared.deferredPreparing) {
        const HostStall::Scope stall;
        prepared.settled.wait(lock, [&] { return !prepared.deferredPreparing; });
        return std::nullopt;
    }
    if (prepared.deferredAbis.empty()) return std::nullopt;
    std::vector<PreparedShaders::DeferredAbi> deferred;
    deferred.swap(prepared.deferredAbis);
    prepared.deferredPreparing = true;
    struct Preparing {
        PreparedShaders& prepared;
        std::unique_lock<std::mutex>& lock;
        ~Preparing() {
            if (!lock.owns_lock()) lock.lock();
            prepared.deferredPreparing = false;
            prepared.settled.notify_all();
        }
    } preparing{prepared, lock};
    lock.unlock();
    std::vector<PreparedShaders::Entry> entries;
    for (const auto& abi : deferred) {
        const auto device = abi.device.lock();
        if (device == nullptr || snapshot.registeredState == nullptr) continue;
        QueueState state{};
        state.shader = snapshot.registeredState->shader.Expand();
        state.context = snapshot.registeredState->context.Expand();
        state.userConfig = snapshot.registeredState->userConfig.Expand();
        for (const auto& [offset, value] : abi.context) state.context[offset] = value;
        for (const auto& [offset, value] : abi.primitive) state.userConfig[offset] = value;
        try {
            const auto plan = PlanRegistered(snapshot, *device, state, false);
            if (plan == nullptr) continue;
            plan->prebuildDevice = device;
            auto made = PrepareRegistered(*plan);
            std::ranges::move(made, std::back_inserter(entries));
        } catch (const std::exception& error) {
            APS5_LOG_ERR("Shader 0x%llx could not be prepared at its first use for its resolved ABI (%s); preparing it for the use instead", static_cast<unsigned long long>(snapshot.codeAddress), CapRequestDump(snapshot.codeAddress, error.what()).c_str());
            continue;
        }
    }
    lock.lock();
    std::vector<const ShaderRecompiler::SourceHandle*> added;
    for (auto& entry : entries) {
        const auto duplicate = std::ranges::any_of(prepared.entries, [&](const auto& existing) { return existing.codeOffset == entry.codeOffset && existing.handle->artifact == entry.handle->artifact; });
        if (duplicate) continue;
        entry.fromDeferredAbi = true;
        added.push_back(entry.handle.get());
        prepared.entries.push_back(std::move(entry));
    }
    DeferredAbiCounters().entries.fetch_add(added.size(), std::memory_order_relaxed);
    return added;
}

std::optional<std::vector<const ShaderRecompiler::SourceHandle*>> StartDeferredAbisInBackground(const ShaderSnapshot& snapshot, std::unique_lock<std::mutex>& lock) {
    if (GuestMemory::RefusingWaits()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    GuestMemory::NoteWaitPoint();
    auto& prepared = *snapshot.prepared;
    if (prepared.deferredPreparing) {
        lock.unlock();
        static_cast<void>(AwaitBackgroundJob(prepared.mutex, prepared.deferredPreparing, prepared.deferredWaited, false));
        lock.lock();
        if (prepared.deferredPreparing) {
            lock.unlock();
            throw DrawCompilePending("the draw's deferred ABI is still being prepared in the background");
        }
        if (prepared.deferredAbis.empty()) return std::nullopt;
    }
    if (prepared.deferredAbis.empty()) return std::nullopt;
    std::vector<PreparedShaders::DeferredAbi> deferred;
    deferred.swap(prepared.deferredAbis);
    prepared.deferredPreparing = true;
    prepared.deferredWaited = false;
    lock.unlock();
    bool submitted = false;
    struct ResetPreparing {
        std::shared_ptr<PreparedShaders> prepared;
        bool& submitted;
        ~ResetPreparing() {
            if (submitted) return;
            std::lock_guard guard(prepared->mutex);
            prepared->deferredPreparing = false;
            prepared->settled.notify_all();
        }
    } reset{snapshot.prepared, submitted};
    struct OwnedDeferredPlans {
        ShaderSnapshot snapshot;
        std::vector<std::unique_ptr<RegisteredPreparation>> plans;
    };
    auto owned = std::make_shared<OwnedDeferredPlans>(OwnedDeferredPlans{snapshot, {}});
    for (const auto& abi : deferred) {
        const auto device = abi.device.lock();
        if (device == nullptr || owned->snapshot.registeredState == nullptr) continue;
        QueueState state{};
        state.shader = owned->snapshot.registeredState->shader.Expand();
        state.context = owned->snapshot.registeredState->context.Expand();
        state.userConfig = owned->snapshot.registeredState->userConfig.Expand();
        for (const auto& [offset, value] : abi.context) state.context[offset] = value;
        for (const auto& [offset, value] : abi.primitive) state.userConfig[offset] = value;
        try {
            auto plan = PlanRegistered(owned->snapshot, *device, state, false);
            if (plan == nullptr) continue;
            plan->prebuildDevice = device;
            owned->plans.push_back(std::move(plan));
        } catch (const std::exception& error) {
            APS5_LOG_ERR("Shader 0x%llx could not be prepared at its first use for its resolved ABI (%s); preparing it for the use instead", static_cast<unsigned long long>(owned->snapshot.codeAddress), CapRequestDump(owned->snapshot.codeAddress, error.what()).c_str());
        }
    }
    if (owned->plans.empty()) {
        submitted = true;
        lock.lock();
        prepared.deferredPreparing = false;
        prepared.settled.notify_all();
        return std::nullopt;
    }
    submitted = true;
    const auto preparedPtr = snapshot.prepared;
    const auto codeAddress = snapshot.codeAddress;
    try {
        SubmitLibraryPrebuild([preparedPtr, codeAddress, owned = std::move(owned)] {
            std::vector<PreparedShaders::Entry> entries;
            struct Finish {
                std::shared_ptr<PreparedShaders> prepared;
                std::vector<PreparedShaders::Entry>& entries;
                ~Finish() {
                    std::lock_guard finishLock(prepared->mutex);
                    std::size_t added = 0;
                    for (auto& entry : entries) {
                        const auto duplicate = std::ranges::any_of(prepared->entries, [&](const auto& existing) { return existing.codeOffset == entry.codeOffset && existing.handle->artifact == entry.handle->artifact; });
                        if (duplicate) continue;
                        entry.fromDeferredAbi = true;
                        prepared->entries.push_back(std::move(entry));
                        ++added;
                    }
                    if (added != 0) DeferredAbiCounters().entries.fetch_add(added, std::memory_order_relaxed);
                    prepared->deferredPreparing = false;
                    prepared->settled.notify_all();
                }
            } finish{preparedPtr, entries};
            for (const auto& plan : owned->plans) {
                try {
                    auto made = PrepareRegistered(*plan);
                    std::ranges::move(made, std::back_inserter(entries));
                } catch (const std::exception& error) {
                    APS5_LOG_ERR("Shader 0x%llx could not be prepared at its first use for its resolved ABI (%s); preparing it for the use instead", static_cast<unsigned long long>(codeAddress), CapRequestDump(codeAddress, error.what()).c_str());
                }
            }
        }, codeAddress);
    } catch (...) {
        std::lock_guard errorLock(preparedPtr->mutex);
        preparedPtr->deferredPreparing = false;
        preparedPtr->settled.notify_all();
        throw;
    }
    static_cast<void>(AwaitBackgroundJob(preparedPtr->mutex, preparedPtr->deferredPreparing, preparedPtr->deferredWaited, false));
    lock.lock();
    if (preparedPtr->deferredPreparing) {
        lock.unlock();
        throw DrawCompilePending("the draw's deferred ABI is still being prepared in the background");
    }
    return std::nullopt;
}

void DeferPipelineStage(PreparedShaderState& prepared, const ShaderSnapshot& snapshot, const char* reason) {
    if (!prepared.deferred) APS5_LOG_ERR("Shader 0x%llx could not be prepared when the title created its pipeline (%s); preparing it when it is used", static_cast<unsigned long long>(snapshot.codeAddress), CapRequestDump(snapshot.codeAddress, reason).c_str());
    prepared.deferred = true;
}

class ResolvingAbi {
public:
    explicit ResolvingAbi(std::shared_ptr<const ShaderSnapshot> owner) : snapshot(std::move(owner)) {
        std::lock_guard lock(snapshot->prepared->mutex);
        ++snapshot->prepared->resolving;
    }

    ResolvingAbi(const ResolvingAbi&) = delete;
    ResolvingAbi& operator=(const ResolvingAbi&) = delete;

    ~ResolvingAbi() {
        std::lock_guard lock(snapshot->prepared->mutex);
        --snapshot->prepared->resolving;
    }

    const ShaderSnapshot& Snapshot() const {
        return *snapshot;
    }

private:
    std::shared_ptr<const ShaderSnapshot> snapshot;
};

void PrepareResolvedAbi(const ResolvingAbi& resolving, RegisteredPreparation& plan) {
    PerformanceContext timingContext(FrameTiming::Preparation());
    const auto& snapshot = resolving.Snapshot();
    std::vector<PreparedShaders::Entry> entries;
    std::optional<std::string> failure;
    try {
        if (RegistrationPrepareWithinMemoryBudget()) entries = PrepareRegistered(plan);
        else LogRegistrationPrepareDeferred();
    } catch (const std::exception& error) {
        failure = error.what();
    }
    std::lock_guard lock(snapshot.prepared->mutex);
    if (failure) {
        DeferPipelineStage(*snapshot.prepared, snapshot, failure->c_str());
        return;
    }
    for (auto& entry : entries) {
        const auto duplicate = std::ranges::any_of(snapshot.prepared->entries, [&](const auto& existing) { return existing.codeOffset == entry.codeOffset && existing.handle->artifact == entry.handle->artifact; });
        if (!duplicate) snapshot.prepared->entries.push_back(std::move(entry));
    }
}

std::optional<std::string> FailedRegistration(const ShaderSnapshot& snapshot) {
    std::unique_lock lock(snapshot.prepared->mutex);
    try {
        AwaitRegisteredPreparation(*snapshot.prepared, lock);
    } catch (const std::exception& error) {
        return error.what();
    }
    return std::nullopt;
}

bool DeferFailedRegistration(const ShaderSnapshot& snapshot) {
    const auto failure = FailedRegistration(snapshot);
    if (!failure) return false;
    std::lock_guard lock(snapshot.prepared->mutex);
    DeferPipelineStage(*snapshot.prepared, snapshot, failure->c_str());
    return true;
}

#ifdef __GLIBC__
void trimFreedMemory() {
    static std::atomic<std::int64_t> last{0};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = last.load(std::memory_order_relaxed);
    if (now - previous < 1000 || !last.compare_exchange_strong(previous, now, std::memory_order_relaxed)) return;
    malloc_trim(0);
}
#endif

class RegistrationPreparePool {
public:
    static RegistrationPreparePool& Instance() {
        static auto* pool = [] {
            std::lock_guard lifecycle(Lifecycle());
            auto* created = new RegistrationPreparePool(Closing() ? 0u : std::max(2u, std::thread::hardware_concurrency() / 2u));
            PreparationSlot().store(created);
            return created;
        }();
        return *pool;
    }

    static RegistrationPreparePool* Existing() {
        return PreparationSlot().load();
    }

    static RegistrationPreparePool& Prebuild() {
        static auto* pool = [] {
            const char* text = std::getenv("APS5_PREBUILD_THREADS");
            std::lock_guard lifecycle(Lifecycle());
            auto* created = new RegistrationPreparePool(Closing() ? 0u : text != nullptr ? std::max(1u, static_cast<unsigned>(std::strtoul(text, nullptr, 10))) : std::max(2u, std::thread::hardware_concurrency() / 2u));
            PrebuildSlot().store(created);
            return created;
        }();
        return *pool;
    }

    static RegistrationPreparePool* ExistingPrebuild() {
        return PrebuildSlot().load();
    }

    static unsigned LiveWorkers() {
        return liveWorkers.load(std::memory_order_acquire);
    }

    static std::optional<std::size_t> Pending() {
        std::size_t pending = 0;
        for (auto* pool : {Existing(), ExistingPrebuild()}) {
            if (pool == nullptr) continue;
            std::unique_lock lock(pool->mutex, std::try_to_lock);
            if (!lock.owns_lock()) return std::nullopt;
            pending += pool->tasks.size() + pool->background.size() + pool->idleTasks.size() + pool->running;
        }
        return pending;
    }

    static void CloseAll() {
        std::array<RegistrationPreparePool*, 2> pools{};
        {
            std::lock_guard lifecycle(Lifecycle());
            Closing() = true;
            pools = {Existing(), ExistingPrebuild()};
        }
        if (pools[0] != nullptr) pools[0]->Close(false);
        if (pools[1] != nullptr) pools[1]->Close(true);
        MarkPreparationClosed();
    }

private:
    static std::mutex& Lifecycle() {
        static auto* lifecycle = new std::mutex;
        return *lifecycle;
    }

    static bool& Closing() {
        static bool closing = false;
        return closing;
    }

    static std::atomic<RegistrationPreparePool*>& PreparationSlot() {
        static std::atomic<RegistrationPreparePool*> slot{nullptr};
        return slot;
    }

    static std::atomic<RegistrationPreparePool*>& PrebuildSlot() {
        static std::atomic<RegistrationPreparePool*> slot{nullptr};
        return slot;
    }

public:

    void Submit(std::function<void()> task, const PreparedShaders* prepared = nullptr, bool budgeted = false, std::uint64_t program = 0, bool urgent = false) {
        {
            std::unique_lock lock(mutex);
            if (threads != 0 && !closed) {
                const auto sequence = submitted + 1;
                const auto position = unfinished.insert(sequence).first;
                auto owner = owned.end();
                try {
                    if (prepared != nullptr) owner = owned.emplace(prepared, sequence);
                    if (urgent || (prepared != nullptr && prepared->demanded.load())) tasks.push_front({std::move(task), prepared, sequence, budgeted, program});
                    else tasks.push_back({std::move(task), prepared, sequence, budgeted, program});
                } catch (...) {
                    if (owner != owned.end()) owned.erase(owner);
                    unfinished.erase(position);
                    throw;
                }
                submitted = sequence;
                if (program != 0) waitingPrograms.fetch_add(1, std::memory_order_relaxed);
                lock.unlock();
                ready.notify_one();
                return;
            }
        }
        task();
    }

    bool TrySubmit(std::function<void()>& task, bool budgeted, std::uint64_t program, bool wait) {
        std::unique_lock lock(mutex, std::defer_lock);
        if (wait) lock.lock();
        else if (!lock.try_lock()) return false;
        if (threads == 0 || closed || tasks.size() >= std::size_t{threads} * SpeculativeTasksPerThread) return false;
        const auto sequence = submitted + 1;
        const auto entry = unfinished.insert(sequence);
        try {
            tasks.push_back({std::move(task), nullptr, sequence, budgeted, program});
        } catch (...) {
            unfinished.erase(entry.first);
            throw;
        }
        submitted = sequence;
        if (program != 0) waitingPrograms.fetch_add(1, std::memory_order_relaxed);
        lock.unlock();
        ready.notify_one();
        return true;
    }

    bool Offer(std::function<void()>& task, bool budgeted) {
        {
            std::lock_guard lock(mutex);
            if (threads == 0 || closed) return false;
            const auto sequence = submitted + 1;
            const auto position = unfinished.insert(sequence).first;
            try {
                tasks.push_back({std::move(task), nullptr, sequence, budgeted, 0});
            } catch (...) {
                unfinished.erase(position);
                throw;
            }
            submitted = sequence;
        }
        ready.notify_one();
        return true;
    }

    void SubmitBackground(std::function<void()> task) {
        {
            std::unique_lock lock(mutex);
            if (threads != 0 && !closed) {
                background.push_back({std::move(task), nullptr, 0});
                lock.unlock();
                ready.notify_one();
                return;
            }
        }
        task();
    }

    bool TakesIdle() const {
        return threads >= budgetedLimit + 2u;
    }

    bool SubmitIdle(std::function<void()> task) {
        {
            std::unique_lock lock(mutex, std::defer_lock);
            if (!GuestMemory::RefusingWaits()) lock.lock();
            else if (!lock.try_lock()) return false;
            if (closed || !TakesIdle()) return false;
            idleTasks.push_back({std::move(task)});
        }
        ready.notify_one();
        return true;
    }

    void DropIdle() {
        std::deque<Task> dropped;
        std::lock_guard lock(mutex);
        dropped.swap(idleTasks);
    }

    void Prioritize(const PreparedShaders& prepared) {
        std::lock_guard lock(mutex);
        moveToFront(prepared);
    }

    void AwaitOwned(const PreparedShaders& prepared) {
        std::unique_lock lock(mutex);
        const auto [first, last] = owned.equal_range(&prepared);
        if (first == last) return;
        std::vector<std::uint64_t> sequences;
        for (auto entry = first; entry != last; ++entry) sequences.push_back(entry->second);
        moveToFront(prepared);
        idle.wait(lock, [&] { return std::ranges::none_of(sequences, [&](const auto sequence) { return unfinished.contains(sequence); }); });
    }

    void Prioritize(std::span<const std::uint64_t> programs) {
        const auto bound = [&](const Task& task) { return task.program != 0 && std::ranges::binary_search(programs, task.program); };
        std::lock_guard lock(mutex);
        if (std::ranges::any_of(tasks, bound)) std::stable_partition(tasks.begin(), tasks.end(), bound);
    }

    bool ProgramsWaiting() const {
        return waitingPrograms.load(std::memory_order_relaxed) != 0;
    }

    void AwaitSubmitted() {
        std::unique_lock lock(mutex);
        const auto ticket = submitted;
        idle.wait(lock, [&] { return unfinished.empty() || *unfinished.begin() > ticket; });
    }

    void Close(bool dropQueued) {
        std::vector<Worker> joined;
        std::deque<Task> dropped;
        {
            std::unique_lock lock(mutex);
            closed = true;
            if (dropQueued) {
                dropped.swap(tasks);
                waitingPrograms.store(0, std::memory_order_relaxed);
                for (const auto& task : dropped) {
                    unfinished.erase(task.sequence);
                    disown(task.prepared, task.sequence);
                }
                idle.notify_all();
            }
            std::ranges::move(background, std::back_inserter(dropped));
            background.clear();
            std::ranges::move(idleTasks, std::back_inserter(dropped));
            idleTasks.clear();
            idle.wait(lock, [&] { return tasks.empty() && running == 0; });
            joined.swap(workers);
        }
        ready.notify_all();
        for (const auto& worker : joined) Join(worker);
    }

private:
    static constexpr std::size_t StackBytes = 64u << 20u;
    static constexpr unsigned ForegroundBeforeBackground = 8;

    void moveToFront(const PreparedShaders& prepared) {
        const auto found = std::ranges::find_if(tasks, [&](const auto& task) { return task.prepared == &prepared; });
        if (found == tasks.end()) return;
        if (std::getenv("APS5_TRACE_PREPARATION_WAIT") != nullptr) std::fprintf(stderr, "[shader-prepare] demanded queued task at position %zu of %zu\n", static_cast<std::size_t>(std::distance(tasks.begin(), found)), tasks.size());
        std::rotate(tasks.begin(), found, std::next(found));
    }

    void disown(const PreparedShaders* prepared, std::uint64_t sequence) {
        if (prepared == nullptr) return;
        const auto [first, last] = owned.equal_range(prepared);
        const auto found = std::find_if(first, last, [&](const auto& entry) { return entry.second == sequence; });
        if (found != last) owned.erase(found);
    }

#ifdef _WIN32
    struct Worker {
        HANDLE handle;
        unsigned id;
    };

    static void Join(const Worker& worker) {
        if (worker.id != GetCurrentThreadId()) WaitForSingleObject(worker.handle, INFINITE);
        CloseHandle(worker.handle);
    }
#else
    using Worker = pthread_t;

    static void Join(Worker worker) {
        if (!pthread_equal(worker, pthread_self())) pthread_join(worker, nullptr);
    }
#endif

    explicit RegistrationPreparePool(unsigned count) {
#ifdef _WIN32
        for (unsigned index = 0; index < count; ++index) {
            unsigned id = 0;
            const auto thread = _beginthreadex(nullptr, static_cast<unsigned>(StackBytes), &RegistrationPreparePool::WindowsMain, this, STACK_SIZE_PARAM_IS_A_RESERVATION, &id);
            if (thread != 0) {
                workers.push_back({reinterpret_cast<HANDLE>(thread), id});
                ++threads;
                liveWorkers.fetch_add(1, std::memory_order_acq_rel);
            }
        }
#else
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, StackBytes);
        for (unsigned index = 0; index < count; ++index) {
            pthread_t thread;
            if (pthread_create(&thread, &attributes, &RegistrationPreparePool::Main, this) == 0) {
                workers.push_back(thread);
                ++threads;
                liveWorkers.fetch_add(1, std::memory_order_acq_rel);
            }
        }
        pthread_attr_destroy(&attributes);
#endif
        budgetedLimit = std::max(1u, threads / 2u);
    }

#ifdef _WIN32
    static unsigned __stdcall WindowsMain(void* argument) {
        Main(argument);
        return 0;
    }
#endif

    static void* Main(void* argument) {
        Libc::SetHostMxcsr();
        auto& pool = *static_cast<RegistrationPreparePool*>(argument);
        NameDriverThread("shader prepare");
        PerformanceTrace::BindThread("shader prepare", TraceThread::DefaultCapacity / 8);
        for (;;) {
            Task task;
            bool fromIdle = false;
            {
                std::unique_lock lock(pool.mutex);
                auto next = pool.tasks.end();
                bool fromBackground = false;
                pool.ready.wait(lock, [&] {
                    next = std::ranges::find_if(pool.tasks, [&](const Task& queued) { return !queued.budgeted || pool.budgetedRunning < pool.budgetedLimit; });
                    fromBackground = !pool.background.empty() && (next == pool.tasks.end() || pool.foregroundRun >= ForegroundBeforeBackground);
                    fromIdle = !pool.idleTasks.empty() && !pool.idleRunning && pool.tasks.empty() && pool.background.empty() && pool.budgetedRunning == 0;
                    return fromBackground || fromIdle || next != pool.tasks.end() || (pool.closed && pool.tasks.empty());
                });
                if (fromBackground) {
                    task = std::move(pool.background.front());
                    pool.background.pop_front();
                    pool.foregroundRun = 0;
                } else if (fromIdle) {
                    task = std::move(pool.idleTasks.front());
                    pool.idleTasks.pop_front();
                    pool.idleRunning = true;
                    task.sequence = ++pool.submitted;
                    pool.unfinished.insert(task.sequence);
                } else if (next == pool.tasks.end()) {
                    liveWorkers.fetch_sub(1, std::memory_order_acq_rel);
                    return nullptr;
                } else {
                    task = std::move(*next);
                    pool.tasks.erase(next);
                    if (!pool.background.empty()) ++pool.foregroundRun;
                    if (task.program != 0) pool.waitingPrograms.fetch_sub(1, std::memory_order_relaxed);
                }
                ++pool.running;
                if (task.budgeted) ++pool.budgetedRunning;
            }
            const auto sequence = task.sequence;
            const bool budgeted = task.budgeted;
            const auto* const prepared = task.prepared;
            task.function();
            task = {};
            bool drained = false;
            {
                std::lock_guard lock(pool.mutex);
                --pool.running;
                if (budgeted) --pool.budgetedRunning;
                if (fromIdle) pool.idleRunning = false;
                pool.unfinished.erase(sequence);
                pool.disown(prepared, sequence);
                drained = pool.tasks.empty() && pool.background.empty() && pool.idleTasks.empty() && pool.running == 0;
                pool.idle.notify_all();
            }
            if (budgeted) pool.ready.notify_all();
#ifdef __GLIBC__
            if (drained) trimFreedMemory();
#endif
        }
        return nullptr;
    }

    struct Task {
        std::function<void()> function;
        const PreparedShaders* prepared = nullptr;
        std::uint64_t sequence = 0;
        bool budgeted = false;
        std::uint64_t program = 0;
    };

    std::mutex mutex;
    std::condition_variable ready;
    std::condition_variable idle;
    std::deque<Task> tasks;
    std::atomic<std::size_t> waitingPrograms{0};
    std::deque<Task> background;
    std::deque<Task> idleTasks;
    bool idleRunning = false;
    unsigned foregroundRun = 0;
    std::vector<Worker> workers;
    unsigned threads = 0;
    inline static std::atomic<unsigned> liveWorkers{0};
    unsigned running = 0;
    unsigned budgetedRunning = 0;
    unsigned budgetedLimit = 1;
    std::uint64_t submitted = 0;
    std::set<std::uint64_t> unfinished;
    std::unordered_multimap<const PreparedShaders*, std::uint64_t> owned;
    bool closed = false;
};

bool AsyncRegistrationPrepare() {
    static const bool sync = std::getenv("APS5_SYNC_SHADER_PREPARE") != nullptr;
    return !sync;
}

std::uint64_t RegistrationPrepareCommitBudgetBytes() {
    static const std::uint64_t budget = [] {
        if (const auto* text = std::getenv("APS5_REGISTRATION_PREPARE_COMMIT_GB")) {
            return RegistrationPreparationCommitBudgetBytes(text, 0);
        }
        const auto physicalBytes = ReadPhysicalMemoryBytes();
        const auto defaultBudget = physicalBytes ? *physicalBytes / 2 : std::numeric_limits<std::uint64_t>::max();
        return RegistrationPreparationCommitBudgetBytes(nullptr, defaultBudget);
    }();
    return budget;
}

bool RegistrationPrepareWithinMemoryBudget() {
    const auto privateBytes = ReadProcessPrivateBytes();
    return !privateBytes || RegistrationPreparationAllowed(RegistrationPreparationHeldBytes(*privateBytes, ShaderRecompiler::ShaderDiskCache::MappedBytes()), RegistrationPrepareCommitBudgetBytes());
}

void LogRegistrationPrepareDeferred() {
    static std::atomic<bool> reported{false};
    if (reported.exchange(true, std::memory_order_relaxed)) return;
    APS5_LOG_OUT("%s", "process private memory and mapped shader cache files reached the registered shader preparation budget; later registrations are prepared when first used (APS5_REGISTRATION_PREPARE_COMMIT_GB)");
}

void PrepareRegisteredInBackground(std::shared_ptr<const ShaderSnapshot> snapshot, std::shared_ptr<RegisteredPreparation> plan) {
    const auto* preparedKey = snapshot->prepared.get();
    try {
        SubmitRegistrationPreparation([snapshot, plan = std::move(plan)] {
            PerformanceContext timingContext(FrameTiming::Preparation());
            std::vector<PreparedShaders::Entry> entries;
            std::exception_ptr failure;
            bool programDeferred = false;
            bool overBudget = false;
            try {
                std::optional<std::string> deferral;
                if (plan->backgroundProgramChecks) deferral = RegisteredProgramDeferral(*plan);
                if (deferral) {
                    LogRegistrationDeferral(snapshot->codeAddress, deferral->c_str());
                    programDeferred = true;
                } else if (RegistrationPrepareWithinMemoryBudget()) {
                    entries = PrepareRegistered(*plan);
                } else {
                    overBudget = true;
                }
            } catch (const std::exception& error) {
                APS5_LOG_ERR("Shader 0x%llx snapshot=0x%llx could not be prepared after registration: %s", static_cast<unsigned long long>(snapshot->codeAddress), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(snapshot.get())), CapRequestDump(snapshot->codeAddress, error.what()).c_str());
                failure = std::current_exception();
            } catch (...) {
                failure = std::current_exception();
            }
            const bool deferred = programDeferred || overBudget;
            auto& prepared = *snapshot->prepared;
            {
                std::lock_guard lock(prepared.mutex);
                prepared.entries.insert(prepared.entries.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
                if (failure == nullptr && !deferred && !plan->abiKey.empty()) prepared.registeredAbis.push_back(std::move(plan->abiKey));
                prepared.deferred = prepared.deferred || deferred;
                prepared.failure = failure;
                prepared.pending = false;
            }
            if (overBudget) LogRegistrationPrepareDeferred();
            prepared.settled.notify_all();
        }, preparedKey);
    } catch (...) {
        {
            std::lock_guard lock(snapshot->prepared->mutex);
            snapshot->prepared->failure = std::current_exception();
            snapshot->prepared->pending = false;
        }
        snapshot->prepared->settled.notify_all();
        throw;
    }
}

}

void SubmitRegistrationPreparation(std::function<void()> task, const PreparedShaders* prepared) {
    RegistrationPreparePool::Instance().Submit(std::move(task), prepared);
}

void PrioritizeRegistrationPreparation(PreparedShaders& prepared) {
    prepared.demanded.store(true);
    if (auto* pool = RegistrationPreparePool::Existing()) pool->Prioritize(prepared);
}

void AwaitRegistrationPreparation() {
    if (auto* pool = RegistrationPreparePool::Existing()) pool->AwaitSubmitted();
}

void AwaitReferencedPreparations(const ShaderRegistry& registry, std::span<const std::uint64_t> addresses) {
    for (const auto address : addresses) {
        auto found = registry.upper_bound(address);
        if (found == registry.begin()) continue;
        --found;
        for (const auto& snapshot : found->second) {
            if (address - snapshot->codeAddress >= snapshot->code.size() * sizeof(std::uint32_t)) continue;
            auto& prepared = *snapshot->prepared;
            {
                std::lock_guard lock(prepared.mutex);
                if (!prepared.pending) continue;
            }
            prepared.demanded.store(true);
            const HostStall::Scope stall;
            if (auto* pool = RegistrationPreparePool::Existing()) pool->AwaitOwned(prepared);
        }
    }
}

void SubmitLibraryPrebuild(std::function<void()> task, std::uint64_t program) {
    RegistrationPreparePool::Prebuild().Submit(std::move(task), nullptr, false, program);
}

void SubmitUrgentLibraryPrebuild(std::function<void()> task) {
    RegistrationPreparePool::Prebuild().Submit(std::move(task), nullptr, false, 0, true);
}

bool LibraryPrebuildsWaiting() {
    auto* pool = RegistrationPreparePool::ExistingPrebuild();
    return pool != nullptr && pool->ProgramsWaiting();
}

void PrioritizeLibraryPrebuilds(std::span<const std::uint64_t> programs) {
    if (auto* pool = RegistrationPreparePool::ExistingPrebuild(); pool != nullptr && !programs.empty()) pool->Prioritize(programs);
}

void SubmitComputePrebuild(std::function<void()> task) {
    RegistrationPreparePool::Prebuild().Submit(std::move(task), nullptr, true);
}

bool TrySubmitComputePrebuild(std::function<void()> task) {
    return RegistrationPreparePool::Prebuild().TrySubmit(task, true, 0, true);
}

bool SubmitPipelinePrebuild(std::function<void()> task) {
    return RegistrationPreparePool::Prebuild().Offer(task, true);
}

bool SubmitIdleComputePrebuild(std::function<void()> task) {
    return RegistrationPreparePool::Prebuild().SubmitIdle(std::move(task));
}

bool IdleComputePrebuildsPossible() {
    const auto* pool = RegistrationPreparePool::ExistingPrebuild();
    return pool == nullptr || pool->TakesIdle();
}

void DropIdleComputePrebuilds() {
    if (auto* pool = RegistrationPreparePool::ExistingPrebuild()) pool->DropIdle();
}

void StartSkippedDispatchPrebuilds() {
    if (SkippedDispatchPrebuildEnabled()) static_cast<void>(RegistrationPreparePool::Prebuild());
}

namespace {
thread_local SpeculativePreparation* speculativePreparation = nullptr;
}

SpeculativePreparation::SpeculativePreparation(Admit admit, std::function<void()> started, std::shared_ptr<const void> owner) : admit(std::move(admit)), started(std::move(started)), owner(std::move(owner)), previous(std::exchange(speculativePreparation, this)) {}

SpeculativePreparation::~SpeculativePreparation() {
    speculativePreparation = previous;
}

namespace {

std::size_t SpeculativeBytes(const ShaderRecompiler::RecompileRequest& source) {
    std::size_t bytes = source.shader.code.size() * sizeof(std::uint32_t) + source.shader.header.size() + source.context.userData.size() * sizeof(std::uint32_t) + source.context.linkedCallFallbacks.size() * sizeof(std::uint32_t);
    for (const auto& region : source.context.memory) bytes += region.bytes.size();
    if (source.graphics) {
        for (const auto& program : source.graphics->linkedPrograms) bytes += program.binary.code.size() * sizeof(std::uint32_t) + program.binary.header.size() + program.userData.size() * sizeof(std::uint32_t);
    }
    return bytes;
}

}

void PrepareSpeculatively(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& source) {
    auto* speculative = speculativePreparation;
    auto* pool = RegistrationPreparePool::ExistingPrebuild();
    if (speculative == nullptr || pool == nullptr) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    auto& prepared = *snapshot.prepared;
    if (std::ranges::find(prepared.speculating, codeOffset) != prepared.speculating.end() || std::ranges::find(prepared.speculationFailed, codeOffset) != prepared.speculationFailed.end()) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    auto ticket = speculative->admit(SpeculativeBytes(source));
    if (ticket == nullptr) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    std::shared_ptr<const OwnedRecompileRequest> owned = OwnRecompileRequest(source, source.context.memory);
    std::function<void()> task = [prepared = snapshot.prepared, codeOffset, owned, ticket = std::move(ticket), started = speculative->started, owner = speculative->owner] {
        std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
        try {
            if (started) started();
            handle = PrepareShaderWithDiagnostics(owned->request);
        } catch (...) {
            handle = nullptr;
        }
        try {
            std::lock_guard lock(prepared->mutex);
            if (handle == nullptr) {
                prepared->speculationFailed.push_back(codeOffset);
            } else if (std::ranges::none_of(prepared->entries, [&](const auto& entry) { return entry.codeOffset == codeOffset && entry.handle->artifact == handle->artifact; })) {
                prepared->entries.push_back({codeOffset, std::move(handle)});
            }
            std::erase(prepared->speculating, codeOffset);
        } catch (...) {
        }
    };
    prepared.speculating.push_back(codeOffset);
    bool submitted = false;
    try {
        submitted = pool->TrySubmit(task, false, source.shader.codeAddress, false);
    } catch (...) {
        std::erase(prepared.speculating, codeOffset);
        throw;
    }
    if (!submitted) {
        std::erase(prepared.speculating, codeOffset);
        GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    }
    throw DrawCompilePending("the program is being prepared in the background for a speculative capture");
}

void LoadPlanSpeculatively(const ShaderRecompiler::PreparedShaderInvocation& invocation) {
    auto* speculative = speculativePreparation;
    auto* pool = RegistrationPreparePool::ExistingPrebuild();
    if (speculative == nullptr || pool == nullptr) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    const auto& source = invocation.Request();
    auto ticket = speculative->admit(SpeculativeBytes(source));
    if (ticket == nullptr) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    std::shared_ptr<const OwnedRecompileRequest> owned = OwnRecompileRequest(source, source.context.memory);
    std::function<void()> task = [owned, rebound = invocation.Rebound(owned->request), ticket = std::move(ticket), started = speculative->started, owner = speculative->owner] {
        try {
            if (started) started();
            rebound.LoadPlan();
        } catch (...) {
            return;
        }
    };
    if (!pool->TrySubmit(task, false, source.shader.codeAddress, false)) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::Preparation);
    throw DrawCompilePending("the resource plan is being loaded in the background for a speculative capture");
}

void AwaitLibraryPrebuilds() {
    if (auto* pool = RegistrationPreparePool::ExistingPrebuild()) pool->AwaitSubmitted();
}

void CloseRegistrationPreparation() {
    RegistrationPreparePool::CloseAll();
}

unsigned RegistrationPreparationThreads() {
    return RegistrationPreparePool::LiveWorkers();
}

std::optional<std::size_t> RegistrationPreparationsPending() {
    return RegistrationPreparePool::Pending();
}

namespace {

void RequireLinkedStages(const DrawDecode& decoded) {
    require(decoded.programs.size() == decoded.roles.size(), "graphics ABI program roles are incomplete");
    for (const auto& program : decoded.programs) require(program.snapshot != nullptr, "graphics ABI has no registered shader snapshot");
    std::vector<ShaderRecompiler::ProgramRole> expected;
    if (decoded.state.stages.path == Graphics::ShaderPath::Tessellation || decoded.state.stages.path == Graphics::ShaderPath::TessellationGeometry) {
        if (!decoded.roles.empty() && decoded.roles.front() == ShaderRecompiler::ProgramRole::Local) expected.push_back(ShaderRecompiler::ProgramRole::Local);
        expected.insert(expected.end(), {ShaderRecompiler::ProgramRole::Hull, ShaderRecompiler::ProgramRole::Domain});
        if (decoded.state.stages.path == Graphics::ShaderPath::TessellationGeometry) expected.push_back(ShaderRecompiler::ProgramRole::Main);
    } else {
        expected.push_back(ShaderRecompiler::ProgramRole::Main);
        if (decoded.state.stages.path == Graphics::ShaderPath::Geometry && !decoded.programs.empty() && decoded.programs.front().snapshot->type == 4) expected.push_back(ShaderRecompiler::ProgramRole::GeometryBack);
    }
    if (!decoded.roles.empty() && decoded.roles.back() == ShaderRecompiler::ProgramRole::Fragment) expected.push_back(ShaderRecompiler::ProgramRole::Fragment);
    require(expected == decoded.roles, "graphics ABI linked programs do not match the stage routing");
    for (const auto& program : decoded.programs) {
        require(program.snapshot != nullptr && program.codeOffset < program.snapshot->code.size(), "graphics ABI has an invalid registered entry point");
        const auto code = std::span(program.snapshot->code).subspan(program.codeOffset);
        require(program.binary.code.data() == code.data() && program.binary.code.size() == code.size() && program.binary.codeAddress == program.snapshot->codeAddress + program.codeOffset * sizeof(std::uint32_t), "graphics ABI entry point differs from its snapshot");
    }
}

std::shared_ptr<const ShaderRecompiler::SourceHandle> FindPreparedStage(const std::vector<PreparedShaders::Entry>& entries, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, std::span<const std::uint64_t> key) {
    const auto found = std::ranges::find_if(entries, [&](const auto& entry) { return entry.codeOffset == codeOffset && ShaderRecompiler::MatchesPreparedShader(request, *entry.handle, key); });
    return found != entries.end() ? found->handle : nullptr;
}

void AppendPreparedStage(std::vector<PreparedShaders::Entry>& entries, PreparedShaders::Entry entry) {
    const auto duplicate = std::ranges::any_of(entries, [&](const auto& existing) { return existing.codeOffset == entry.codeOffset && existing.handle->artifact == entry.handle->artifact; });
    if (!duplicate) entries.push_back(std::move(entry));
}

class TransactionStages {
public:
    void Defer(const ShaderSnapshot& snapshot, const char* reason) {
        DeferPipelineStage(transaction.Edit(snapshot), snapshot, reason);
    }

    std::shared_ptr<const ShaderRecompiler::SourceHandle> Find(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, std::span<const std::uint64_t> key) const {
        return FindPreparedStage(transaction.Read(snapshot).entries, codeOffset, request, key);
    }

    void Commit() {
        transaction.Commit();
    }

private:
    ShaderPreparationTransaction transaction;
};

class BackgroundStages {
public:
    void Defer(const ShaderSnapshot& snapshot, const char* reason) {
        std::lock_guard lock(snapshot.prepared->mutex);
        DeferPipelineStage(*snapshot.prepared, snapshot, reason);
    }

    std::shared_ptr<const ShaderRecompiler::SourceHandle> Find(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, std::span<const std::uint64_t> key) const {
        std::lock_guard lock(snapshot.prepared->mutex);
        return FindPreparedStage(snapshot.prepared->entries, codeOffset, request, key);
    }
};

template<typename TStages>
std::vector<PreparedGraphicsStage> PrepareLinkedStages(const DrawDecode& decoded, const ShaderRecompiler::SpirvTarget& target, bool deferUnprepared, TStages& stages) {
    std::vector<ShaderRecompiler::LinkedProgram> linked;
    std::vector<ShaderRecompiler::MemoryRegion> memory;
    AppendProgramMemory(memory, decoded.programs);
    for (std::size_t index = 0; index < decoded.programs.size(); ++index) {
        const auto& program = decoded.programs[index];
        linked.push_back({decoded.roles[index], program.binary, program.userDataBase, program.firstUserSgpr, program.userData});
    }
    std::vector<PreparedGraphicsStage> prepared;
    std::uint32_t pushOffset = 0;
    const bool fixedSlots = target.fixedPushSlots;
    const bool hasFragment = !decoded.roles.empty() && decoded.roles.back() == ShaderRecompiler::ProgramRole::Fragment;
    for (std::size_t index = 0; index < decoded.programs.size(); ++index) {
        if (decoded.roles[index] == ShaderRecompiler::ProgramRole::GeometryBack) continue;
        const auto& program = decoded.programs[index];
        const bool fragment = program.binary.stage == ShaderRecompiler::ShaderStage::Fragment;
        const auto wave = Graphics::StageWaveSize(decoded.state.stages, program.binary.stage);
        pushOffset = Graphics::StagePushOffset(pushOffset, program.binary.stage, fixedSlots);
        const auto offset = pushOffset;
        require(pushOffset <= Graphics::PushBlockBytes(fixedSlots), "prepared stage push constant offset exceeds the pipeline push constant block");
        const auto room = Graphics::StagePushBudget(Graphics::StagePushLimit(decoded.state.stages, pushOffset, decoded.state.depthRemap.mode != 0u), pushOffset, program.binary.stage, fixedSlots, hasFragment);
        if (deferUnprepared && DeferFailedRegistration(*program.snapshot)) {
            prepared.push_back({program.snapshot, {program.codeOffset, nullptr}, program.binary.stage, offset, nullptr});
            continue;
        }
        std::optional<ShaderRecompiler::ShaderVertexStageInfo> vertex;
        try {
            if (!fragment) vertex = Graphics::DecodeVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, nullptr, true, program.hiddenUserWords);
        } catch (const std::exception& error) {
            if (!deferUnprepared) throw;
            stages.Defer(*program.snapshot, error.what());
            prepared.push_back({program.snapshot, {program.codeOffset, nullptr}, program.binary.stage, offset, nullptr});
            continue;
        }
        if (vertex) {
            vertex->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, decoded.state.paClVsOutCntl, program.tailContinuation.get()) | decoded.state.layerExports | decoded.state.viewportExports;
            vertex->depthRemapMode = decoded.state.depthRemap.mode;
            Graphics::ApplyPointSize(decoded.state, *vertex);
            Graphics::ApplyInstanceStepRate(decoded.state, *vertex);
        }
        ShaderRecompiler::RecompileRequest request{program.binary, {wave, program.firstUserSgpr, program.userData, {}, fragment ? std::optional(decoded.pixel) : std::nullopt, vertex, memory, RegisteredFloatMode(*program.snapshot)}, target, {0, 0, offset, room}, ShaderRecompiler::GraphicsCompileContext{program.firstUserSgpr, linked, Graphics::StageMeshConfiguration(decoded.state.stages, program.binary.stage), decoded.state.stages.tessellation, {}}};
        std::vector<std::uint64_t> key;
        ShaderRecompiler::BuildPreparedShaderKey(request, key);
        auto handle = stages.Find(*program.snapshot, program.codeOffset, request, key);
        if (handle == nullptr) {
            PerformanceTimer timing("Shader.PrepareArtifact");
            try {
                handle = PrepareShaderWithDiagnostics(request);
            } catch (const std::exception& error) {
                if (!deferUnprepared) throw;
                stages.Defer(*program.snapshot, error.what());
                prepared.push_back({program.snapshot, {program.codeOffset, nullptr}, program.binary.stage, offset, nullptr});
                continue;
            }
        }
        const auto bytes = handle->artifact->bindings.pushConstantSizeBytes;
        require(bytes <= room, "prepared graphics stages exceed the push constant block");
        std::shared_ptr<const ShaderRecompiler::RecompileResult> registration;
        if (target.registrationModules && LibraryPrebuildEnabled()) {
            try {
                registration = ShaderRecompiler::RegistrationResult(request, *handle);
            } catch (const std::exception& error) {
                APS5_LOG_OUT("shader library prebuild skipped: %s", error.what());
            }
        }
        prepared.push_back({program.snapshot, {program.codeOffset, handle}, program.binary.stage, offset, std::move(registration)});
        pushOffset += bytes;
    }
    return prepared;
}

void PrebuildLinkedStages(const std::shared_ptr<VulkanDevice>& device, const DrawDecode& decoded, const std::vector<PreparedGraphicsStage>& prepared) {
    if (decoded.state.stages.path != Graphics::ShaderPath::Vertex) return;
    for (const auto& stage : prepared) {
        if (stage.registration != nullptr) PrebuildStageLibrary(device, decoded.state.stages, stage.stage, stage.registration, stage.pushOffset, stage.snapshot->codeAddress + stage.entry.codeOffset * sizeof(std::uint32_t));
    }
}

bool BackgroundStagePreparation() {
    static const bool enabled = std::getenv("APS5_NO_BACKGROUND_STAGE_PREPARE") == nullptr;
    return enabled && AsyncRegistrationPrepare() && !LazyShaderPreparation();
}

struct LinkedStages {
    std::shared_ptr<VulkanDevice> device;
    DrawDecode decoded;
    std::vector<std::unique_ptr<ResolvingAbi>> resolving;
};

void PrepareLinkedStagesInBackground(LinkedStages& linked) {
    PerformanceContext timingContext(FrameTiming::Preparation());
    BackgroundStages stages;
    std::vector<PreparedGraphicsStage> prepared;
    try {
        prepared = PrepareLinkedStages(linked.decoded, linked.device->Target(), true, stages);
    } catch (const std::exception& error) {
        for (const auto& program : linked.decoded.programs) stages.Defer(*program.snapshot, error.what());
        return;
    }
    PrebuildLinkedStages(linked.device, linked.decoded, prepared);
    for (auto& stage : prepared) {
        if (stage.entry.handle == nullptr) continue;
        ShaderRecompiler::ReleaseUndrawnResourcePlan(*stage.entry.handle);
        std::lock_guard lock(stage.snapshot->prepared->mutex);
        AppendPreparedStage(stage.snapshot->prepared->entries, std::move(stage.entry));
    }
}

}

std::vector<PreparedGraphicsStage> PrepareGraphicsStages(const DrawDecode& decoded, const ShaderRecompiler::SpirvTarget& target, bool deferUnprepared) {
    TransactionStages stages;
    RequireLinkedStages(decoded);
    auto prepared = PrepareLinkedStages(decoded, target, deferUnprepared, stages);
    stages.Commit();
    return prepared;
}

namespace {

void BindTitleThread() {
    if (PerformanceTrace::Configured()) PerformanceTrace::BindThread("title", TraceThread::DefaultCapacity / 8);
}

}

void Driver::ResolveGraphicsStagesAbi(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    BindTitleThread();
    PerformanceContext timingContext(FrameTiming::Preparation());
    PerformanceTimer timing("Shader.ResolveGraphicsStagesAbi");
    ShaderPreparationTransaction transaction;
    CheckFailure();
    require(!stages.empty(), "graphics ABI has no shader headers");
    QueueState state{};
    std::shared_ptr<const ShaderRegistry> registry;
    std::shared_ptr<const ShaderSnapshot> owner;
    std::vector<std::shared_ptr<const ShaderSnapshot>> selectedStages;
    {
        std::lock_guard lock(mutex);
        registry = shaders;
    }
    for (const auto* shader : stages) {
        const auto fields = GuestShaderFields(shader);
        const auto address = reinterpret_cast<std::uintptr_t>(const_cast<const void*>(fields.code));
        require(registry != nullptr && registry->contains(address), "graphics ABI refers to an unregistered shader");
        const auto selected = RegisteredHeader(*registry, shader);
        require(selected != nullptr, "graphics ABI refers to a replaced shader header");
        selectedStages.push_back(selected);
        const auto& snapshot = *selected;
        require(snapshot.registeredState != nullptr, "registered shader state is missing");
        const auto registered = DecodeRegisteredState(snapshot, {});
        registered.shader.ForEach([&](std::uint32_t offset, std::uint32_t value) { state.shader.insert_or_assign(offset, value); });
        registered.context.ForEach([&](std::uint32_t offset, std::uint32_t value) { state.context.insert_or_assign(offset, value); });
        registered.userConfig.ForEach([&](std::uint32_t offset, std::uint32_t value) { state.userConfig.insert_or_assign(offset, value); });
        if (fields.type != snapshot.type) {
            const std::size_t count = fields.num_sh_registers;
            GuestMemory::CheckRange(fields.sh_registers, count * sizeof(ShaderRegister), alignof(ShaderRegister));
            for (std::size_t index = 0; index < count; ++index) state.shader.insert_or_assign(fields.sh_registers[index].offset, fields.sh_registers[index].value);
        }
    }
    for (const auto reg : context) state.context.insert_or_assign(reg.offset, reg.value);
    for (const auto reg : primitive) state.userConfig.insert_or_assign(reg.offset, reg.value);
    const auto localDevice = device.Load();
    require(localDevice != nullptr, "graphics ABI device is missing");
    for (const auto& selected : selectedStages) {
        if (!DeferFailedRegistration(*selected) && owner == nullptr) owner = selected;
    }
    if (owner == nullptr) {
        transaction.Commit();
        return;
    }
    struct GraphicsAbiKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, GraphicsAbiKeyStorage>();
    BuildRegisteredAbiKey(state, *localDevice, key);
    const auto primitiveType = state.userConfig.find(0x242u);
    const auto resolveStages = [&](const std::vector<std::weak_ptr<const ShaderSnapshot>>& stages) {
        const auto stagesEn = state.context.find(0x2d5u);
        const bool vertexPath = (stagesEn == state.context.end() || (stagesEn->second & 0x24u) == 0u) && !VertexWorkgroupRequired(state, *registry);
        if (vertexPath) {
            for (const auto& stage : stages) {
                const auto snapshot = stage.lock();
                require(snapshot != nullptr, "prepared graphics ABI lost a registered stage");
                if (snapshot->type != 1) ResolvePreparedGraphics(*snapshot, {}, primitiveType == state.userConfig.end() ? 0u : primitiveType->second, localDevice->Target(), true, true);
            }
        }
        transaction.Commit();
    };
    if (!transaction.Tracks(*owner)) {
        if (const auto committed = CommittedGraphicsAbi(*owner, key, registry)) {
            resolveStages(*committed);
            return;
        }
    }
    for (const auto& abi : transaction.Read(*owner).graphicsAbis) {
        if (abi.key != key || abi.registry.lock() != registry) continue;
        resolveStages(abi.stages);
        return;
    }
    DrawDecode decoded{};
    try {
        decoded.state.stages = Graphics::DecodeShaderStages(state, VertexWorkgroupRequired(state, *registry));
        DecodeGraphicsPrograms(decoded, state, *registry, true, false);
    } catch (const std::exception& error) {
        for (const auto& selected : selectedStages) DeferPipelineStage(transaction.Edit(*selected), *selected, error.what());
        transaction.Commit();
        return;
    }
    const auto recordAbi = [&](std::vector<std::weak_ptr<const ShaderSnapshot>> resolved) {
        auto& graphicsAbis = transaction.Edit(*owner).graphicsAbis;
        std::erase_if(graphicsAbis, [](const auto& entry) { return entry.registry.expired(); });
        graphicsAbis.push_back({key, registry, std::move(resolved)});
        transaction.Commit();
    };
    const auto rectangleRequested = [&] {
        if (decoded.state.stages.path != Graphics::ShaderPath::Vertex) return false;
        if (primitiveType != state.userConfig.end() && (primitiveType->second == 7u || primitiveType->second == 17u)) return true;
        return std::ranges::any_of(decoded.programs, [&](const auto& program) { return !DeferFailedRegistration(*program.snapshot) && transaction.Read(*program.snapshot).rectangleRequested; });
    };
    if (BackgroundStagePreparation() && !rectangleRequested()) {
        RequireLinkedStages(decoded);
        auto linked = std::make_shared<LinkedStages>();
        std::vector<std::weak_ptr<const ShaderSnapshot>> resolved;
        for (std::size_t index = 0; index < decoded.programs.size(); ++index) {
            const auto& snapshot = decoded.programs[index].snapshot;
            static_cast<void>(DeferFailedRegistration(*snapshot));
            linked->resolving.push_back(std::make_unique<ResolvingAbi>(snapshot));
            if (decoded.roles[index] != ShaderRecompiler::ProgramRole::GeometryBack) resolved.push_back(snapshot);
        }
        linked->device = localDevice;
        linked->decoded = std::move(decoded);
        recordAbi(std::move(resolved));
        RegistrationPreparePool::Instance().SubmitBackground([linked = std::move(linked)] { PrepareLinkedStagesInBackground(*linked); });
        return;
    }
    auto prepared = PrepareGraphicsStages(decoded, localDevice->Target(), true);
    PrebuildLinkedStages(localDevice, decoded, prepared);
    for (auto& stage : prepared) {
        if (stage.entry.handle == nullptr) continue;
        ShaderRecompiler::ReleaseUndrawnResourcePlan(*stage.entry.handle);
        AppendPreparedStage(transaction.Edit(*stage.snapshot).entries, std::move(stage.entry));
    }
    if (decoded.state.stages.path == Graphics::ShaderPath::Vertex) {
        for (const auto& stage : prepared) {
            if (stage.snapshot->type == 1) continue;
            ResolvePreparedGraphics(*stage.snapshot, {}, primitiveType == state.userConfig.end() ? 0u : primitiveType->second, localDevice->Target(), true, true);
        }
    }
    std::vector<std::weak_ptr<const ShaderSnapshot>> resolved;
    for (const auto& stage : prepared) resolved.push_back(stage.snapshot);
    recordAbi(std::move(resolved));
}

std::size_t Driver::PreparedEntries(const Shader* shader) {
    std::shared_ptr<const ShaderSnapshot> snapshot;
    {
        std::lock_guard lock(mutex);
        if (shaders == nullptr) return 0;
        snapshot = RegisteredHeader(*shaders, shader);
    }
    if (snapshot == nullptr) return 0;
    std::unique_lock lock(snapshot->prepared->mutex);
    AwaitRegisteredPreparation(*snapshot->prepared, lock);
    return snapshot->prepared->entries.size();
}

Driver::DeferredAbiUseCounts Driver::DeferredAbiUses() {
    auto& counters = DeferredAbiCounters();
    const auto entries = counters.entries.load(std::memory_order_relaxed);
    const auto matched = counters.matchedEntries.load(std::memory_order_relaxed);
    return {counters.firstUses.load(std::memory_order_relaxed), counters.found.load(std::memory_order_relaxed), counters.own.load(std::memory_order_relaxed), entries, entries - std::min(entries, matched)};
}

std::vector<std::array<std::uint64_t, 2>> Driver::PreparedEntryHashes(const Shader* shader) {
    std::shared_ptr<const ShaderSnapshot> snapshot;
    {
        std::lock_guard lock(mutex);
        if (shaders == nullptr) return {};
        snapshot = RegisteredHeader(*shaders, shader);
    }
    if (snapshot == nullptr) return {};
    std::unique_lock lock(snapshot->prepared->mutex);
    AwaitRegisteredPreparation(*snapshot->prepared, lock);
    std::vector<std::array<std::uint64_t, 2>> hashes;
    for (const auto& entry : snapshot->prepared->entries) {
        if (entry.handle == nullptr || entry.handle->artifact == nullptr) continue;
        const auto hash = entry.handle->artifact->artifact.spirv.ContentHash();
        std::uint64_t key = 0xcbf29ce484222325ull;
        for (const auto word : entry.handle->staticKey) key = (key ^ word) * 0x100000001b3ull;
        hashes.push_back({hash.low, hash.high ^ key});
    }
    std::ranges::sort(hashes);
    return hashes;
}

std::array<std::uint64_t, 4> Driver::PrebuiltLibraries() {
    if (auto* pool = RegistrationPreparePool::ExistingPrebuild()) pool->AwaitSubmitted();
    const auto localDevice = device.Load();
    if (localDevice == nullptr) return {};
    return Graphics::PipelineLibraryCountersOf(localDevice->Device()).built;
}

std::uint64_t Driver::SettledPipelineLibraryWork() {
    AwaitRegistrationPreparation();
    if (auto* pool = RegistrationPreparePool::ExistingPrebuild()) pool->AwaitSubmitted();
    const auto localDevice = device.Load();
    if (localDevice == nullptr) return 0;
    Graphics::WaitForOptimizedPipelines(localDevice->Device());
    const auto counters = Graphics::PipelineLibraryCountersOf(localDevice->Device());
    std::uint64_t work = counters.linked + counters.optimized;
    for (const auto parts : counters.built) work += parts;
    return work;
}

void Driver::ResolveShaderAbi(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    BindTitleThread();
    PerformanceContext timingContext(FrameTiming::Preparation());
    PerformanceTimer timing("Shader.ResolveAbi");
    ShaderPreparationTransaction transaction;
    CheckFailure();
    const auto fields = GuestShaderFields(shader);
    if (fields.type != 0 && fields.type != 1) {
        const std::array<const Shader*, 1> stages{shader};
        ResolveGraphicsStagesAbi(stages, context, primitive);
        transaction.Commit();
        return;
    }
    std::shared_ptr<const ShaderRegistry> registry;
    {
        std::lock_guard lock(mutex);
        registry = shaders;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(const_cast<const void*>(fields.code));
    require(registry != nullptr && registry->contains(address), "static ABI refers to an unregistered shader");
    const auto snapshot = RegisteredHeader(*registry, shader);
    require(snapshot != nullptr, "static ABI refers to a replaced shader header");
    require(snapshot->registeredState != nullptr, "registered shader state is missing");
    QueueState state{};
    state.shader = snapshot->registeredState->shader.Expand();
    state.context = snapshot->registeredState->context.Expand();
    state.userConfig = snapshot->registeredState->userConfig.Expand();
    for (const auto reg : context) state.context[reg.offset] = reg.value;
    for (const auto reg : primitive) state.userConfig[reg.offset] = reg.value;
    const auto localDevice = device.Load();
    require(localDevice != nullptr, "shader registration device is missing");
    if (DeferFailedRegistration(*snapshot)) {
        transaction.Commit();
        return;
    }
    struct RegisteredAbiKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, RegisteredAbiKeyStorage>();
    BuildRegisteredAbiKey(state, *localDevice, key);
    if (LazyShaderPreparation() || AsyncRegistrationPrepare()) {
        if (CommittedAbi(*snapshot, key) && !transaction.Tracks(*snapshot)) {
            transaction.Commit();
            return;
        }
        const auto& resolved = transaction.Read(*snapshot).registeredAbis;
        if (std::ranges::find(resolved, key) != resolved.end()) {
            transaction.Commit();
            return;
        }
        std::optional<std::string> invalid;
        std::unique_ptr<RegisteredPreparation> plan;
        try {
            plan = PlanRegistered(*snapshot, *localDevice, state, false);
        } catch (const std::exception& error) {
            invalid = error.what();
        }
        auto& prepared = transaction.Edit(*snapshot);
        if (invalid) DeferPipelineStage(prepared, *snapshot, invalid->c_str());
        prepared.registeredAbis.push_back(key);
        if (LazyShaderPreparation()) prepared.deferred = true;
        transaction.Commit();
        if (invalid) return;
        if (!LazyShaderPreparation()) {
            if (plan == nullptr) return;
            plan->prebuildDevice = localDevice;
            RegistrationPreparePool::Instance().SubmitBackground([resolving = std::make_shared<ResolvingAbi>(snapshot), plan = std::shared_ptr<RegisteredPreparation>(std::move(plan))] { PrepareResolvedAbi(*resolving, *plan); });
            return;
        }
        PreparedShaders::DeferredAbi deferred{key, {}, {}, localDevice};
        for (const auto reg : context) deferred.context.emplace_back(reg.offset, reg.value);
        for (const auto reg : primitive) deferred.primitive.emplace_back(reg.offset, reg.value);
        std::lock_guard lock(snapshot->prepared->mutex);
        snapshot->prepared->deferredAbis.push_back(std::move(deferred));
        return;
    }
    std::optional<std::string> deferral;
    const auto prepare = [&] {
        try {
            const auto plan = PlanRegistered(*snapshot, *localDevice, state, false);
            if (plan == nullptr) return std::vector<PreparedShaders::Entry>{};
            plan->prebuildDevice = localDevice;
            return PrepareRegistered(*plan);
        } catch (const std::exception& error) {
            deferral = error.what();
            return std::vector<PreparedShaders::Entry>{};
        }
    };
    const bool committedAbi = CommittedAbi(*snapshot, key);
    if (committedAbi && !transaction.Tracks(*snapshot)) {
        transaction.Commit();
        return;
    }
    auto entries = committedAbi ? std::vector<PreparedShaders::Entry>{} : prepare();
    const auto& registeredAbis = transaction.Read(*snapshot).registeredAbis;
    if (std::ranges::find(registeredAbis, key) != registeredAbis.end()) {
        transaction.Commit();
        return;
    }
    if (committedAbi) entries = prepare();
    auto& prepared = transaction.Edit(*snapshot);
    for (auto& entry : entries) {
        const auto duplicate = std::ranges::any_of(prepared.entries, [&](const auto& existing) { return existing.handle->artifact == entry.handle->artifact; });
        if (!duplicate) prepared.entries.push_back(std::move(entry));
    }
    if (deferral) DeferPipelineStage(prepared, *snapshot, deferral->c_str());
    prepared.registeredAbis.push_back(key);
    transaction.Commit();
}

alignas(256) static const std::uint32_t NullPixelCode[64] = {0xbf810000u};
static const Shader NullPixelShader = [] {
    Shader shader{};
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.code = NullPixelCode;
    shader.header_size = sizeof(Shader);
    shader.shader_size = sizeof(NullPixelCode);
    shader.type = 1;
    return shader;
}();

std::uint64_t NullPixelProgramAddress() {
    return reinterpret_cast<std::uintptr_t>(NullPixelCode);
}

alignas(256) static const std::uint32_t DepthCopyMultisamplePixelCode[64] = {0x360604ffu, 0x0000ffffu, 0x2c080490u, 0x7e0a0208u, 0xf0000130u, 0x00000603u, 0xbf8c3f70u, 0xf8001801u, 0x00000006u, 0xbf810000u};
alignas(256) static const std::uint32_t DepthCopySinglePixelCode[64] = {0x360604ffu, 0x0000ffffu, 0x2c080490u, 0xf0000108u, 0x00000603u, 0xbf8c3f70u, 0xf8001801u, 0x00000006u, 0xbf810000u};
alignas(256) static const std::uint32_t StencilCopyMultisamplePixelCode[64] = {0x360604ffu, 0x0000ffffu, 0x2c080490u, 0x7e0a0208u, 0xf0000130u, 0x00000603u, 0xbf8c3f70u, 0xf8001803u, 0x00000606u, 0xbf810000u};
alignas(256) static const std::uint32_t StencilCopySinglePixelCode[64] = {0x360604ffu, 0x0000ffffu, 0x2c080490u, 0xf0000108u, 0x00000603u, 0xbf8c3f70u, 0xf8001803u, 0x00000606u, 0xbf810000u};
static Shader StencilCopyPixelHeader(const std::uint32_t* code) {
    Shader shader{};
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.code = code;
    shader.header_size = sizeof(Shader);
    shader.shader_size = 64u * sizeof(std::uint32_t);
    shader.type = 1;
    return shader;
}
static const Shader StencilCopyMultisamplePixelShader = StencilCopyPixelHeader(StencilCopyMultisamplePixelCode);
static const Shader StencilCopySinglePixelShader = StencilCopyPixelHeader(StencilCopySinglePixelCode);
static const Shader DepthCopyMultisamplePixelShader = [] {
    Shader shader{};
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.code = DepthCopyMultisamplePixelCode;
    shader.header_size = sizeof(Shader);
    shader.shader_size = sizeof(DepthCopyMultisamplePixelCode);
    shader.type = 1;
    return shader;
}();
static const Shader DepthCopySinglePixelShader = [] {
    Shader shader{};
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.code = DepthCopySinglePixelCode;
    shader.header_size = sizeof(Shader);
    shader.shader_size = sizeof(DepthCopySinglePixelCode);
    shader.type = 1;
    return shader;
}();

std::uint64_t DepthCopyPixelProgramAddress(bool multisampled) {
    return reinterpret_cast<std::uintptr_t>(multisampled ? DepthCopyMultisamplePixelCode : DepthCopySinglePixelCode);
}

std::uint64_t StencilCopyPixelProgramAddress(bool multisampled) {
    return reinterpret_cast<std::uintptr_t>(multisampled ? StencilCopyMultisamplePixelCode : StencilCopySinglePixelCode);
}

std::uint32_t DepthCopyPixelUserWords(bool multisampled) {
    return multisampled ? 9u : 8u;
}

bool DriverOwnedProgram(std::uint64_t codeAddress) {
    return codeAddress == NullPixelProgramAddress() || codeAddress == DepthCopyPixelProgramAddress(false) || codeAddress == DepthCopyPixelProgramAddress(true) || codeAddress == StencilCopyPixelProgramAddress(false) || codeAddress == StencilCopyPixelProgramAddress(true);
}

void Driver::ResolveGraphicsAbi(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType) {
    BindTitleThread();
    PerformanceContext timingContext(FrameTiming::Preparation());
    PerformanceTimer timing("Shader.ResolveGraphicsAbi");
    CheckFailure();
    if ((primitiveType != 0 && primitiveType != 7 && primitiveType != 17) || pixel == nullptr) return;
    ShaderPreparationTransaction transaction;
    require(vertex != nullptr && pixel != nullptr, "rectangle ABI requires vertex and fragment shaders");
    std::shared_ptr<const ShaderRegistry> registry;
    {
        std::lock_guard lock(mutex);
        registry = shaders;
    }
    const auto lookup = [&](const Shader* shader) {
        const auto address = reinterpret_cast<std::uintptr_t>(const_cast<const void*>(GuestShaderFields(shader).code));
        require(registry != nullptr && registry->contains(address), "rectangle ABI refers to an unregistered shader");
        const auto snapshot = RegisteredHeader(*registry, shader);
        require(snapshot != nullptr, "rectangle ABI refers to a replaced shader header");
        return snapshot;
    };
    const auto front = lookup(vertex);
    const auto fragment = lookup(pixel);
    require(front != fragment, "rectangle stages refer to the same shader");
    const auto localDevice = device.Load();
    require(localDevice != nullptr, "shader registration device is missing");
    ResolvePreparedGraphics(*front, fragment, primitiveType, localDevice->Target(), true);
    transaction.Commit();
}

void Driver::SettleShaderPreparations(std::span<const Shader* const> stages) {
    std::vector<std::shared_ptr<const ShaderSnapshot>> snapshots;
    {
        std::lock_guard lock(mutex);
        if (shaders == nullptr) return;
        for (const auto* shader : stages) {
            if (shader == nullptr) continue;
            if (auto snapshot = RegisteredHeader(*shaders, shader)) snapshots.push_back(std::move(snapshot));
        }
    }
    for (const auto& snapshot : snapshots) static_cast<void>(FailedRegistration(*snapshot));
}

void ResolvePreparedGraphics(const ShaderSnapshot& front, const std::shared_ptr<const ShaderSnapshot>& fragment, std::uint32_t primitiveType, const ShaderRecompiler::SpirvTarget& target, bool deferUnprepared, std::optional<bool> allowRectangle) {
    ShaderPreparationTransaction transaction;
    require(fragment.get() != &front, "rectangle stages refer to the same shader");
    if (deferUnprepared) {
        const bool frontFailed = DeferFailedRegistration(front);
        if ((fragment != nullptr && DeferFailedRegistration(*fragment)) || frontFailed) {
            transaction.Commit();
            return;
        }
    }
    const bool rectangleFront = allowRectangle.value_or(RectListFrontStage(front));
    if (!transaction.Tracks(front) && CommittedLink(front, fragment, primitiveType, rectangleFront)) {
        transaction.Commit();
        return;
    }
    std::vector<std::shared_ptr<const ShaderSnapshot>> fragments;
    {
        const auto& current = transaction.Read(front);
        const bool newFragment = fragment && !std::ranges::any_of(current.fragments, [&](const auto& entry) { return entry.lock() == fragment; });
        const bool newRequest = !current.rectangleRequested && (primitiveType == 7 || primitiveType == 17) && rectangleFront;
        const bool expiredFragment = std::ranges::any_of(current.fragments, [](const auto& entry) { return entry.expired(); });
        if (newFragment || newRequest || expiredFragment) {
            auto& prepared = transaction.Edit(front);
            std::erase_if(prepared.fragments, [](const auto& entry) { return entry.expired(); });
            std::erase_if(prepared.rectangleProgress, [](const auto& entry) { return entry.fragment.expired(); });
            if (newFragment) prepared.fragments.push_back(fragment);
            prepared.rectangleRequested |= newRequest;
        }
        const auto& prepared = transaction.Read(front);
        if (!prepared.rectangleRequested) {
            transaction.Commit();
            return;
        }
        for (const auto& entry : prepared.fragments) {
            if (auto snapshot = entry.lock()) fragments.push_back(std::move(snapshot));
        }
    }
    for (const auto& pixel : fragments) {
        const auto& current = transaction.Read(front);
        const auto& pixelPrepared = transaction.Read(*pixel);
        if ((current.entries.empty() && current.deferred) || (pixelPrepared.entries.empty() && pixelPrepared.deferred)) continue;
        if (current.entries.empty() || pixelPrepared.entries.empty()) {
            require(deferUnprepared || pixel != fragment, "rectangle ABI has missing stage artifacts");
            continue;
        }
        const auto progress = std::ranges::find_if(current.rectangleProgress, [&](const auto& entry) { return entry.fragment.lock() == pixel; });
        const auto vertexCount = progress == current.rectangleProgress.end() ? 0u : progress->vertexCount;
        const auto fragmentCount = progress == current.rectangleProgress.end() ? 0u : progress->fragmentCount;
        if (vertexCount == current.entries.size() && fragmentCount == pixelPrepared.entries.size()) continue;
        auto& prepared = transaction.Edit(front);
        std::vector<PreparedShaders::Rectangle> rectangles;
        try {
            for (std::size_t vertexIndex = 0; vertexIndex < prepared.entries.size(); ++vertexIndex) {
                const auto& vertexEntry = prepared.entries[vertexIndex];
                for (std::size_t fragmentIndex = vertexIndex < vertexCount ? fragmentCount : 0u; fragmentIndex < pixelPrepared.entries.size(); ++fragmentIndex) {
                    const auto& fragmentEntry = pixelPrepared.entries[fragmentIndex];
                    const auto& vertexArtifact = ShaderRecompiler::GetPreparedArtifact(*vertexEntry.handle);
                    const auto& fragmentArtifact = ShaderRecompiler::GetPreparedArtifact(*fragmentEntry.handle);
                    const auto exists = [&](const auto& entry) { return entry.vertexId == vertexArtifact.variantId && entry.fragmentId == fragmentArtifact.variantId; };
                    if (std::ranges::any_of(prepared.rectangles, exists) || std::ranges::any_of(rectangles, exists)) continue;
                    ShaderRecompiler::RecompileResult vertexResult;
                    ShaderRecompiler::RecompileResult fragmentResult;
                    static_cast<ShaderRecompiler::CompiledShaderArtifact&>(vertexResult) = vertexArtifact;
                    static_cast<ShaderRecompiler::CompiledShaderArtifact&>(fragmentResult) = fragmentArtifact;
                    rectangles.push_back({vertexArtifact.variantId, fragmentArtifact.variantId, std::make_shared<const ShaderRecompiler::RectListShaders>(ShaderRecompiler::BuildRectListShaders(vertexResult, fragmentResult, target))});
                }
            }
        } catch (const std::exception& error) {
            if (!deferUnprepared && pixel == fragment) throw;
            if (deferUnprepared) DeferPipelineStage(transaction.Edit(*pixel), *pixel, error.what());
            continue;
        }
        prepared.rectangles.insert(prepared.rectangles.end(), std::make_move_iterator(rectangles.begin()), std::make_move_iterator(rectangles.end()));
        std::erase_if(prepared.rectangleProgress, [&](const auto& entry) { return entry.fragment.expired() || entry.fragment.lock() == pixel; });
        prepared.rectangleProgress.push_back({pixel, prepared.entries.size(), pixelPrepared.entries.size()});
    }
    transaction.Commit();
}

ShaderSnapshot PrepareNullPixelProgram(const VulkanDevice& device) {
    ShaderSnapshot null{NullPixelProgramAddress(), reinterpret_cast<std::uintptr_t>(&NullPixelShader), NullPixelShader.type, {}, {}};
    null.code.assign(std::begin(NullPixelCode), std::end(NullPixelCode));
    null.header.resize(sizeof(Shader));
    std::memcpy(null.header.data(), &NullPixelShader, sizeof(Shader));
    auto nullRegisteredState = DecodeRegisteredState(null);
    nullRegisteredState.shader.insert_or_assign(0x008u, static_cast<std::uint32_t>(null.codeAddress >> 8u));
    nullRegisteredState.shader.insert_or_assign(0x009u, static_cast<std::uint32_t>(null.codeAddress >> 40u));
    nullRegisteredState.shader.insert_or_assign(0x00bu, 0u);
    nullRegisteredState.context.insert_or_assign(0x1b3u, 0x2u);
    nullRegisteredState.context.insert_or_assign(0x1b4u, 0x2u);
    null.registeredState = std::make_shared<const RegisteredShaderState>(std::move(nullRegisteredState));
    QueueState nullState{};
    nullState.shader = null.registeredState->shader.Expand();
    nullState.context = null.registeredState->context.Expand();
    nullState.userConfig = null.registeredState->userConfig.Expand();
    null.prepared->entries = PrepareRegistered(null, device, nullState, true);
    return null;
}

ShaderSnapshot PrepareDepthCopyPixelProgram(bool multisampled) {
    const auto& shader = multisampled ? DepthCopyMultisamplePixelShader : DepthCopySinglePixelShader;
    const auto* code = multisampled ? DepthCopyMultisamplePixelCode : DepthCopySinglePixelCode;
    ShaderSnapshot copy{DepthCopyPixelProgramAddress(multisampled), reinterpret_cast<std::uintptr_t>(&shader), shader.type, {}, {}};
    copy.code.assign(code, code + 64);
    copy.header.resize(sizeof(Shader));
    std::memcpy(copy.header.data(), &shader, sizeof(Shader));
    auto state = DecodeRegisteredState(copy);
    state.shader.insert_or_assign(0x008u, static_cast<std::uint32_t>(copy.codeAddress >> 8u));
    state.shader.insert_or_assign(0x009u, static_cast<std::uint32_t>(copy.codeAddress >> 40u));
    state.shader.insert_or_assign(0x00bu, DepthCopyPixelUserWords(multisampled) << 1u);
    state.context.insert_or_assign(0x1b3u, 0x8002u);
    state.context.insert_or_assign(0x1b4u, 0x8002u);
    state.context.insert_or_assign(0x1c5u, 1u);
    copy.registeredState = std::make_shared<const RegisteredShaderState>(std::move(state));
    copy.prepared->deferred = true;
    return copy;
}

ShaderSnapshot PrepareStencilCopyPixelProgram(bool multisampled) {
    const auto& shader = multisampled ? StencilCopyMultisamplePixelShader : StencilCopySinglePixelShader;
    const auto* code = multisampled ? StencilCopyMultisamplePixelCode : StencilCopySinglePixelCode;
    ShaderSnapshot copy{StencilCopyPixelProgramAddress(multisampled), reinterpret_cast<std::uintptr_t>(&shader), shader.type, {}, {}};
    copy.code.assign(code, code + 64);
    copy.header.resize(sizeof(Shader));
    std::memcpy(copy.header.data(), &shader, sizeof(Shader));
    auto state = DecodeRegisteredState(copy);
    state.shader.insert_or_assign(0x008u, static_cast<std::uint32_t>(copy.codeAddress >> 8u));
    state.shader.insert_or_assign(0x009u, static_cast<std::uint32_t>(copy.codeAddress >> 40u));
    state.shader.insert_or_assign(0x00bu, DepthCopyPixelUserWords(multisampled) << 1u);
    state.context.insert_or_assign(0x1b3u, 0x8002u);
    state.context.insert_or_assign(0x1b4u, 0x8002u);
    state.context.insert_or_assign(0x1c5u, 2u);
    copy.registeredState = std::make_shared<const RegisteredShaderState>(std::move(state));
    copy.prepared->deferred = true;
    return copy;
}

std::shared_ptr<const ShaderRegistry> Driver::RegisteredShaders() {
    std::lock_guard lock(mutex);
    return shaders;
}

void Driver::RegisterShader(const Shader* shader) {
    BindTitleThread();
    PerformanceContext timingContext(FrameTiming::Preparation());
    PerformanceTimer timing("Shader.Register");
    CheckFailure();
    GuestMemory::CheckRange(shader, sizeof(Shader), 1);
    Shader fields;
    std::memcpy(&fields, static_cast<const void*>(shader), sizeof(Shader));
    require(fields.file_header == 0x34333231u && fields.version == 0x18u, "invalid shader header");
    require(fields.header_size >= sizeof(Shader), "shader header is smaller than its fixed fields");
    require(fields.shader_size != 0 && (fields.shader_size & 3u) == 0, "invalid shader size");
    GuestMemory::CheckRange(shader, fields.header_size, 1);
    const auto* code = const_cast<const void*>(fields.code);
    GuestMemory::CheckRange(code, fields.shader_size, 256);
    require(!RawGraphicsDrawnIn(reinterpret_cast<std::uintptr_t>(code), reinterpret_cast<std::uintptr_t>(code) + fields.shader_size), "a shader was registered over a graphics program that was drawn without registration");
    ShaderSnapshot snapshot{reinterpret_cast<std::uintptr_t>(code), reinterpret_cast<std::uintptr_t>(shader), fields.type, {}, {}};
    snapshot.code.resize(fields.shader_size / sizeof(std::uint32_t));
    std::memcpy(snapshot.code.Mutable().data(), code, fields.shader_size);
    snapshot.header.resize(fields.header_size);
    std::memcpy(snapshot.header.data(), static_cast<const void*>(shader), fields.header_size);

    std::shared_ptr<const ShaderSnapshot> duplicate;
    {
        std::lock_guard lock(mutex);
        rethrowFailure();
        if (shaders != nullptr) {
            const auto found = shaders->find(snapshot.codeAddress);
            if (found != shaders->end()) {
                for (const auto& current : found->second) {
                    if (current->headerAddress == snapshot.headerAddress && current->type == snapshot.type && current->code == snapshot.code && current->header == snapshot.header && !RegisteredPreparationFailed(*current)) {
                        duplicate = current;
                        break;
                    }
                }
            }
        }
    }
    if (duplicate != nullptr) {
        ShaderPreparationTransaction reuse;
        reuse.Hold();
        std::lock_guard lock(mutex);
        rethrowFailure();
        if (shaders != nullptr) {
            const auto found = shaders->find(snapshot.codeAddress);
            if (found != shaders->end() && std::ranges::find(found->second, duplicate) != found->second.end() && !RegisteredPreparationFailed(*duplicate)) {
                PublishRegisteredShader(shaders, duplicate);
                reuse.Commit();
                return;
            }
        }
    }
    ShaderPreparationTransaction transaction;

    std::shared_ptr<VulkanDevice> localDevice = device.Load();
    if (localDevice == nullptr) {
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;
    }
    snapshot.registeredState = std::make_shared<const RegisteredShaderState>(DecodeRegisteredState(snapshot));
    {
        std::lock_guard lock(mutex);
        if (shaders != nullptr) {
            if (const auto found = shaders->find(snapshot.codeAddress); found != shaders->end()) {
                for (const auto& current : found->second) {
                    if (current->code != snapshot.code) continue;
                    snapshot.code = current->code;
                    if (current->registeredState == nullptr || current->type != snapshot.type || *current->registeredState != *snapshot.registeredState) continue;
                    snapshot.registeredState = current->registeredState;
                    break;
                }
            }
        }
    }
    QueueState registered{};
    registered.shader = snapshot.registeredState->shader.Expand();
    registered.context = snapshot.registeredState->context.Expand();
    registered.userConfig = snapshot.registeredState->userConfig.Expand();
    std::shared_ptr<RegisteredPreparation> preparation;
    if (LazyShaderPreparation()) {
        static_cast<void>(PlanRegistered(snapshot, *localDevice, registered, true, &snapshot.prepared->deferred));
        snapshot.prepared->deferred = true;
    } else if (AsyncRegistrationPrepare()) {
        try {
            preparation = PlanRegistered(snapshot, *localDevice, registered, true, &snapshot.prepared->deferred, ProgramChecks::Background);
        } catch (const std::exception&) {
            preparation = PlanRegistered(snapshot, *localDevice, registered, true, &snapshot.prepared->deferred, ProgramChecks::Inline);
        }
        if (preparation != nullptr) preparation->prebuildDevice = localDevice;
        if (preparation != nullptr && (snapshot.type == 0 || snapshot.type == 1)) BuildRegisteredAbiKey(registered, *localDevice, preparation->abiKey);
        snapshot.prepared->pending = preparation != nullptr;
    } else {
        snapshot.prepared->entries = PrepareRegistered(snapshot, *localDevice, registered, true, &snapshot.prepared->deferred);
        if ((snapshot.type == 0 || snapshot.type == 1) && !snapshot.prepared->entries.empty()) {
            std::vector<std::uint64_t> key;
            BuildRegisteredAbiKey(registered, *localDevice, key);
            snapshot.prepared->registeredAbis.push_back(std::move(key));
        }
    }
    static const char* traceRegs = std::getenv("APS5_TRACE_SHADER_REGS");
    if (traceRegs != nullptr && (std::string(traceRegs) == "all" || std::strtoull(traceRegs, nullptr, 16) == snapshot.codeAddress)) {
        const auto print = [](const ShaderRegister* registers, std::uint32_t count) {
            for (std::uint32_t i = 0; i < count && registers != nullptr; ++i) {
                ShaderRegister value;
                std::memcpy(&value, static_cast<const void*>(registers + i), sizeof(value));
                std::fprintf(stderr, " %x=%08x", value.offset, value.value);
            }
        };
        std::fprintf(stderr, "[shader] 0x%llx type %u cx", static_cast<unsigned long long>(snapshot.codeAddress), fields.type);
        print(fields.cx_registers, fields.num_cx_registers);
        std::fprintf(stderr, " sh");
        print(fields.sh_registers, fields.num_sh_registers);
        std::fprintf(stderr, "\n");
    }
    const auto published = std::make_shared<const ShaderSnapshot>(std::move(snapshot));
    transaction.Hold();
    std::lock_guard lock(mutex);
    rethrowFailure();
    try {
        if (shaders != nullptr) {
            const auto found = shaders->find(published->codeAddress);
            if (found != shaders->end()) {
                for (const auto& current : found->second) {
                    if (current->headerAddress == published->headerAddress && current->type == published->type && current->code == published->code && current->header == published->header && !RegisteredPreparationFailed(*current)) {
                        PublishRegisteredShader(shaders, current);
                        transaction.Commit();
                        return;
                    }
                }
            }
        }
        PublishRegisteredShader(shaders, published);
        if (shaders->find(NullPixelProgramAddress()) == shaders->end()) {
            PublishRegisteredShader(shaders, std::make_shared<const ShaderSnapshot>(PrepareNullPixelProgram(*localDevice)));
        }
        for (const bool multisampled : {false, true}) {
            if (shaders->find(DepthCopyPixelProgramAddress(multisampled)) == shaders->end()) PublishRegisteredShader(shaders, std::make_shared<const ShaderSnapshot>(PrepareDepthCopyPixelProgram(multisampled)));
            if (shaders->find(StencilCopyPixelProgramAddress(multisampled)) == shaders->end()) PublishRegisteredShader(shaders, std::make_shared<const ShaderSnapshot>(PrepareStencilCopyPixelProgram(multisampled)));
        }
        transaction.Commit();
    } catch (...) {
        const auto failure = std::current_exception();
        auto& prepared = *published->prepared;
        bool pending = false;
        {
            std::lock_guard preparedLock(prepared.mutex);
            pending = prepared.pending;
            if (pending) {
                prepared.failure = failure;
                prepared.pending = false;
            }
        }
        if (pending) prepared.settled.notify_all();
        throw;
    }
    if (preparation != nullptr) PrepareRegisteredInBackground(published, std::move(preparation));
}

}

extern "C" AgcDriver::DriverDetail::ShaderPreparationTransaction* AgcDriverBeginShaderPreparation_nid_postfix(const Shader* const* shaders, std::size_t count) {
    AgcDriver::DriverDetail::Driver::Get().SettleShaderPreparations({shaders, count});
    return new AgcDriver::DriverDetail::ShaderPreparationTransaction();
}

extern "C" void AgcDriverCommitShaderPreparation_nid_postfix(AgcDriver::DriverDetail::ShaderPreparationTransaction* transaction) {
    transaction->Commit();
}

extern "C" void AgcDriverEndShaderPreparation_nid_postfix(AgcDriver::DriverDetail::ShaderPreparationTransaction* transaction) noexcept {
    delete transaction;
}
