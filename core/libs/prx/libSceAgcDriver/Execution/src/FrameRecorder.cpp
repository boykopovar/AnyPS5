#include "prx/libSceAgcDriver/State/include/Configuration.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/TraceRevision.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
extern char** environ;
#endif
#ifdef __linux__
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <sys/uio.h>
#elif defined(__APPLE__)
#include "prx/libc/include/specifics/macos/HostMapping.hpp"
#endif

namespace AgcDriver {
namespace {

thread_local FrameRecorder* acceptingRecorder = nullptr;

std::uint64_t readNumber(const char* text, std::uint64_t fallback) {
    if (text == nullptr || *text == '\0') return fallback;
    std::uint64_t value = 0;
    const std::string_view view(text);
    const auto [last, error] = std::from_chars(view.data(), view.data() + view.size(), value);
    if (error != std::errc{} || last != view.data() + view.size()) throw std::runtime_error("frame capture: '" + std::string(view) + "' is not a number");
    return value;
}

std::string jsonString(std::string_view text) {
    std::string result = "\"";
    for (const char character : text) {
        if (character == '"' || character == '\\') {
            result += '\\';
            result += character;
        } else if (static_cast<unsigned char>(character) < 0x20) {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(character)));
            result += escaped;
        } else {
            result += character;
        }
    }
    return result + "\"";
}

std::string warningLine(std::string_view text) {
    constexpr std::size_t MaximumBytes = 4096;
    auto length = std::min(text.find_first_of("\r\n"), text.size());
    if (length > MaximumBytes) {
        length = MaximumBytes;
        while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xc0u) == 0x80u) --length;
    }
    return std::string(text.substr(0, length));
}

std::vector<std::pair<std::string, std::string>> captureEnvironment() {
#ifdef _WIN32
    char** entries = _environ;
#else
    char** entries = environ;
#endif
    std::vector<std::pair<std::string, std::string>> result;
    for (; entries != nullptr && *entries != nullptr; ++entries) {
        const std::string_view entry = *entries;
        const auto equals = entry.find('=');
        if (!entry.starts_with("APS5_") || equals == std::string_view::npos) continue;
        result.emplace_back(std::string(entry.substr(0, equals)), std::string(entry.substr(equals + 1)));
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::uint64_t threadId() {
    return static_cast<std::uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
}

std::vector<ShaderRegister> copyRegisters(std::span<const ShaderRegister> registers) {
    return {registers.begin(), registers.end()};
}

std::uint64_t pointer(const void* value) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(value));
}

std::uint64_t flipValue(std::int64_t value) {
    return static_cast<std::uint64_t>(value);
}

bool gpuHostRange(const auto& range) {
    return range.kind == FrameRangeKind::Host && range.readable && (range.access & FrameRangeAccess::Gpu) != 0;
}

#if defined(__linux__) || defined(__APPLE__)
std::uint32_t windowsProtection(const HostMapping::Mapping& mapping) {
    if (mapping.executable) return mapping.writable ? 0x40u : mapping.readable ? 0x20u : 0x10u;
    if (mapping.writable) return 0x04u;
    return mapping.readable ? 0x02u : 0x01u;
}

bool pageReadable(std::uint64_t address) {
#ifdef __APPLE__
    return HostMapping::Readable(address, "frame capture");
#else
    char byte = 0;
    iovec local{&byte, 1};
    iovec remote{reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)), 1};
    const auto read = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    if (read == 1) return true;
    if (read < 0 && errno == EFAULT) return false;
    throw std::runtime_error(std::string("frame capture: cannot probe a file mapping with process_vm_readv: ") + (read < 0 ? std::strerror(errno) : "nothing was read"));
#endif
}

std::uint64_t fileBackedEnd(const HostMapping::Mapping& mapping) {
    if (mapping.inode == 0 || !mapping.readable) return mapping.end;
    const auto page = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    if (pageReadable(mapping.end - page)) return mapping.end;
    if (!pageReadable(mapping.start)) return mapping.start;
    std::uint64_t readable = 0;
    std::uint64_t unreadable = (mapping.end - mapping.start) / page - 1;
    while (unreadable - readable > 1) {
        const auto middle = readable + (unreadable - readable) / 2;
        if (pageReadable(mapping.start + middle * page)) readable = middle;
        else unreadable = middle;
    }
    return mapping.start + unreadable * page;
}
#endif

std::atomic<FrameRecorder*> activeRecorder{nullptr};
thread_local bool holdsRecorder = false;
thread_local bool failureDeferred = false;
struct DeferredFailureStorage {};
std::exception_ptr& DeferredFailure() {
    return HostThreadLocal<std::exception_ptr, DeferredFailureStorage>();
}
constexpr auto FailLockLimit = std::chrono::seconds(2);
constexpr auto FailFinishLimit = std::chrono::seconds(5);

struct RecorderLockScope {
    const bool previous = std::exchange(holdsRecorder, true);
    ~RecorderLockScope() { Reset(); }
    void Reset() const { holdsRecorder = previous; }
};

struct GuestClockHold {
    GuestClockHold() { KernelPauseGuestClock_nid_no_patch(); }
    ~GuestClockHold() { KernelResumeGuestClock_nid_no_patch(); }
    GuestClockHold(const GuestClockHold&) = delete;
    GuestClockHold& operator=(const GuestClockHold&) = delete;
};

std::string failureReason(std::exception_ptr error) {
    if (error == nullptr) return "stopped: the process terminated";
    std::string what = "a non-standard exception";
    try {
        std::rethrow_exception(error);
    } catch (const std::exception& cause) {
        what = cause.what();
    } catch (const ProcessShutdown&) {
        what = "the driver shut down";
    } catch (...) {
    }
    return (DriverDetail::Driver::Get().Failed() ? "stopped: driver failure: " : "stopped: ") + what;
}

std::uint64_t contentHash(std::span<const std::byte> bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto value : bytes) hash = (hash ^ static_cast<std::uint64_t>(value)) * 0x100000001b3ull;
    return hash == 0 ? 1 : hash;
}

bool readShaderBytes(const void* source, void* destination, std::size_t bytes) {
#ifdef _WIN32
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), source, destination, bytes, &copied) && copied == bytes;
#elif defined(__linux__)
    iovec local{destination, bytes};
    iovec remote{const_cast<void*>(source), bytes};
    return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(bytes);
#else
    if (!GuestMemory::Accessible(source, bytes)) return false;
    std::memcpy(destination, source, bytes);
    return true;
#endif
}

bool readTrapped(std::uint64_t address, std::size_t bytes) {
    bool trapped = false;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(address, bytes, [](void* result, std::uintptr_t, std::uintptr_t) {
        *static_cast<bool*>(result) = true;
    }, &trapped);
    return trapped;
}

bool gpuWritable(std::uint64_t address, std::size_t bytes) {
    for (auto at = address; at < address + bytes;) {
        const auto owner = GuestAllocations::GuestAllocationsLookup_nid_postfix(at, true);
        if (!owner || owner->address >= address + bytes) break;
        if (owner->gpuWritable) return true;
        at = owner->address + owner->bytes;
    }
    return false;
}

}

FrameRecorder* FrameRecorder::Active() {
    static FrameRecorder* const recorder = []() -> FrameRecorder* {
#ifdef _WIN32
        const wchar_t* directory = _wgetenv(L"APS5_FRAME_CAPTURE");
        const wchar_t* trigger = _wgetenv(L"APS5_FRAME_CAPTURE_TRIGGER");
#else
        const char* directory = std::getenv("APS5_FRAME_CAPTURE");
        const char* trigger = std::getenv("APS5_FRAME_CAPTURE_TRIGGER");
#endif
        if (directory == nullptr || *directory == 0) return nullptr;
        const auto atBoundary = readNumber(std::getenv("APS5_FRAME_CAPTURE_AT_FLIP"), 0);
        const auto frames = readNumber(std::getenv("APS5_FRAME_CAPTURE_FRAMES"), DefaultFrames);
        if (frames == 0) throw std::runtime_error("frame capture: APS5_FRAME_CAPTURE_FRAMES must be at least 1");
        std::unique_ptr<FrameRecorder> created(new FrameRecorder(directory, trigger != nullptr ? std::filesystem::path(trigger) : std::filesystem::path(), atBoundary, frames));
        LibcRegisterFailureReport_nid_no_patch([]() noexcept { ReportCaptureFailure(nullptr); });
        auto* const instance = created.release();
        activeRecorder.store(instance, std::memory_order_release);
        return instance;
    }();
    return recorder;
}

FrameRecorder::FrameRecorder(std::filesystem::path directory, std::filesystem::path trigger, std::uint64_t atBoundary, std::uint64_t frames)
    : directory(std::move(directory)), trigger(std::move(trigger)), atBoundary(atBoundary), frames(frames), beforeFirstSubmit(readNumber(std::getenv("APS5_FRAME_CAPTURE_BEFORE_FIRST_SUBMIT"), 0) != 0),
      origin(std::chrono::steady_clock::now()) {
    const auto busyMilliseconds = readNumber(std::getenv("APS5_FRAME_CAPTURE_BUSY_START_MS"), 0);
    constexpr std::uint64_t MaximumBusyStartMilliseconds = 86400000;
    if (busyMilliseconds > MaximumBusyStartMilliseconds) throw std::runtime_error("frame capture: APS5_FRAME_CAPTURE_BUSY_START_MS must be from 0 to 86400000");
    busyStart = std::chrono::milliseconds(busyMilliseconds);
    const auto stallMilliseconds = readNumber(std::getenv("APS5_FRAME_CAPTURE_STALL_MS"), DefaultStallMilliseconds);
    if (stallMilliseconds == 0 || stallMilliseconds > MaximumStallMilliseconds) throw std::runtime_error("frame capture: APS5_FRAME_CAPTURE_STALL_MS must be from 1 to 86400000");
    stall = std::chrono::milliseconds(stallMilliseconds);
}

bool FrameRecorder::WaitWhileProgressing(const std::function<bool(std::chrono::milliseconds)>& wait, const std::function<std::pair<std::uint64_t, std::uint64_t>()>& progress, std::chrono::milliseconds stall) {
    auto seen = progress();
    while (!wait(stall)) {
        const auto now = progress();
        if (now == seen) return false;
        seen = now;
    }
    return true;
}

FrameCall FrameRecorder::make(FrameCallKind kind) {
    FrameCall call;
    call.kind = kind;
    call.timeNs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - origin).count());
    call.thread = threadId();
    return call;
}

void FrameRecorder::RegisterShader(const Shader* shader) {
    auto call = make(FrameCallKind::RegisterShader);
    call.address = pointer(shader);
    const std::array<const Shader*, 1> shaders{shader};
    record(std::move(call), true, shaders);
}

void FrameRecorder::ResolveShaderAbi(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    auto call = make(FrameCallKind::ResolveShaderAbi);
    call.address = pointer(shader);
    call.context = copyRegisters(context);
    call.primitive = copyRegisters(primitive);
    const std::array<const Shader*, 1> shaders{shader};
    record(std::move(call), true, shaders);
}

void FrameRecorder::ResolveGraphicsStagesAbi(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    auto call = make(FrameCallKind::ResolveGraphicsStagesAbi);
    for (const auto* stage : stages) call.values.push_back(pointer(stage));
    call.context = copyRegisters(context);
    call.primitive = copyRegisters(primitive);
    record(std::move(call), true, stages);
}

void FrameRecorder::ResolveGraphicsAbi(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType) {
    auto call = make(FrameCallKind::ResolveGraphicsAbi);
    call.values = {pointer(vertex), pointer(pixel), primitiveType};
    const std::array<const Shader*, 2> shaders{vertex, pixel};
    record(std::move(call), true, shaders);
}

void FrameRecorder::RegisterVideoOutput(std::uint32_t handle) {
    auto call = make(FrameCallKind::RegisterVideoOutput);
    call.values = {handle};
    record(std::move(call), true);
}

void FrameRecorder::UnregisterVideoOutput(std::uint32_t handle) {
    auto call = make(FrameCallKind::UnregisterVideoOutput);
    call.values = {handle};
    record(std::move(call), true);
}

void FrameRecorder::Submit(const Packet& packet, std::uint32_t queue, const std::function<void()>& accept) {
    auto call = make(FrameCallKind::Submit);
    call.queue = queue;
    call.address = pointer(packet.addr);
    call.size = packet.dw_num;
    call.flags = packet.flags;
    record(std::move(call), false, {}, accept);
}

void FrameRecorder::Flip(const FlipInfo& info, const std::function<void()>& accept) {
    auto call = make(FrameCallKind::Flip);
    call.cpuFlip = true;
    call.values = {info.handle, flipValue(info.index), info.mode, flipValue(info.argument)};
    record(std::move(call), false, {}, accept);
}

void FrameRecorder::ReserveEopFlip(const FlipInfo& info, std::uint32_t token) {
    auto call = make(FrameCallKind::ReserveEopFlip);
    call.values = {info.handle, flipValue(info.index), info.mode, flipValue(info.argument), token};
    const RecorderLockScope held;
    const auto lock = lockAdmissions();
    if (state == State::Waiting) {
        call.ordinal = ++ordinal;
        reservations.push_back(std::move(call));
        if (reservations.size() > ReservationHistory) reservations.pop_front();
        return;
    }
    if (state != State::Recording) return;
    guarded([&] {
        emitDelta();
        if (state != State::Recording) return;
        call.ordinal = ++ordinal;
        std::tie(call.accepted, call.completed) = progress();
        writer->WriteCall(call);
        ++recordedCalls;
    });
}

void FrameRecorder::Suspend(const std::function<void()>& accept) {
    record(make(FrameCallKind::Suspend), false, {}, accept);
}

void FrameRecorder::PresentBuffer(const DisplayBuffer& buffer) {
    std::lock_guard lock(displayMutex);
    displayBuffers[buffer.address] = buffer;
}

void FrameRecorder::writeReferenceFrames() {
    std::map<std::uint64_t, DisplayBuffer> presented;
    {
        std::lock_guard lock(displayMutex);
        presented = displayBuffers;
    }
    if (presented.empty()) return;
    auto& driver = DriverDetail::Driver::Get();
    if (!WaitWhileProgressing([&](std::chrono::milliseconds timeout) { return driver.WaitIdleFor(timeout); }, [&] { return driver.WorkProgress(); }, stall)) {
        warnings.push_back("no reference frames: the driver did not go idle after the last frame and made no progress for " + std::to_string(stall.count()) + " ms");
        return;
    }
    std::uint64_t index = 0;
    for (const auto& [address, buffer] : presented) {
        try {
            const auto pixels = ReadDisplayBuffer(buffer);
            writer->WriteReference(index, address, pixels);
        } catch (const std::exception& failure) {
            warnings.push_back(warningLine(std::string("no reference frame for a display buffer: ") + failure.what()));
            continue;
        }
        auto call = make(FrameCallKind::DisplayBuffer);
        call.ordinal = ++ordinal;
        call.address = buffer.address;
        call.values = {index, buffer.pixelFormat, buffer.width, buffer.height, buffer.tilingMode, buffer.pitchInPixel, buffer.dccAddress, buffer.dccClearColor, buffer.alignment};
        writer->WriteCall(call);
        ++index;
    }
}

std::unique_lock<std::mutex> FrameRecorder::lockAdmissions() {
    std::unique_lock lock(mutex);
    if (acceptingRecorder != this) admissionsChanged.wait(lock, [&] { return !holdingAdmissions; });
    return lock;
}

void FrameRecorder::record(FrameCall call, bool prologueCall, std::span<const Shader* const> shaders, const std::function<void()>& accept) {
    const RecorderLockScope held;
    auto lock = lockAdmissions();
    if (accept && state == State::Waiting && beforeFirstSubmit && call.kind == FrameCallKind::Submit &&
        boundaries == 0 && atBoundary == 0 && unrecordedAccepts == 0 &&
        DriverDetail::Driver::Get().SerialProgress().first == 0 && (trigger.empty() || triggered())) {
        guarded([&] { start(lock); });
    }
    if (accept && !prologueCall && state != State::Recording) {
        ++unrecordedAccepts;
        const struct Accepted {
            FrameRecorder& recorder;
            FrameRecorder* previous;
            ~Accepted() {
                acceptingRecorder = previous;
                std::lock_guard lock(recorder.mutex);
                --recorder.unrecordedAccepts;
                recorder.admissionsChanged.notify_all();
            }
        } accepted{*this, std::exchange(acceptingRecorder, this)};
        lock.unlock();
        held.Reset();
        accept();
        return;
    }
    guarded([&] { recordLocked(std::move(call), prologueCall, shaders, accept); });
}

template <typename Body> void FrameRecorder::guarded(Body&& body) {
    try {
        body();
    } catch (...) {
        failureDeferred = false;
        DeferredFailure() = nullptr;
        stopAfterFailure(std::current_exception());
        throw;
    }
    if (failureDeferred) {
        failureDeferred = false;
        stopAfterFailure(std::exchange(DeferredFailure(), nullptr));
    }
}

void FrameRecorder::ReportCaptureFailure(std::exception_ptr error) noexcept {
    if (activeRecorder.load(std::memory_order_acquire) == nullptr) return;
    if (holdsRecorder) {
        if (!failureDeferred) {
            failureDeferred = true;
            DeferredFailure() = error;
        }
        return;
    }
    try {
        struct Finishing {
            std::mutex mutex;
            std::condition_variable done;
            bool finished = false;
        };
        auto finishing = std::make_shared<Finishing>();
        Libc::StartDetachedHostThread([finishing, error] {
            finishAfterFailure(error);
            {
                std::lock_guard lock(finishing->mutex);
                finishing->finished = true;
            }
            finishing->done.notify_all();
        });
        std::unique_lock lock(finishing->mutex);
        if (!finishing->done.wait_for(lock, FailFinishLimit, [&] { return finishing->finished; })) {
            std::fprintf(stderr, "[frame-capture] the capture was left unfinished: finishing it took more than %lld s after the failure\n", static_cast<long long>(FailFinishLimit.count()));
        }
    } catch (...) {
    }
}

void FrameRecorder::finishAfterFailure(std::exception_ptr error) noexcept {
    auto* const recorder = activeRecorder.load(std::memory_order_acquire);
    if (recorder == nullptr) return;
    try {
        const RecorderLockScope held;
        std::unique_lock lock(recorder->mutex, std::defer_lock);
        const auto deadline = std::chrono::steady_clock::now() + FailLockLimit;
        while (!lock.try_lock()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "[frame-capture] the capture was left unfinished: a recorded call still held the recorder %lld s after the failure\n", static_cast<long long>(FailLockLimit.count()));
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        recorder->stopAfterFailure(error);
    } catch (...) {
    }
}

void FrameRecorder::stopAfterFailure(std::exception_ptr error) noexcept {
    try {
        if (state == State::Waiting) {
            GuestMemory::SetOwnStoreCompare(false);
            GuestMemory::SetLeftWatchCompare(false);
            endGpuStores();
            if (writer == nullptr) return;
            writer.reset();
            state = State::Done;
            std::fprintf(stderr, "[frame-capture] the capture failed while starting and was not finished (%s)\n", failureReason(error).c_str());
            return;
        }
        if (writer != nullptr) stop(failureReason(error).c_str());
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "[frame-capture] %s\n", failure.what());
    } catch (...) {
    }
}

void FrameRecorder::recordLocked(FrameCall call, bool prologueCall, std::span<const Shader* const> shaders, const std::function<void()>& accept) {
    const auto accepted = [&] {
        if (accept) accept();
    };
    if (state == State::Waiting) {
        if (!prologueCall) return accepted();
        std::set<std::uint64_t> blocks;
        collectShaderPages(shaders, blocks, prologueHostPages, readShaderBytes);
        accepted();
        call.ordinal = ++ordinal;
        prologue.push_back(std::move(call));
        return;
    }
    if (state != State::Recording) return accepted();
    if (!prologueCall || !shaders.empty()) emitDelta(std::nullopt, shaders);
    if (state != State::Recording) return accepted();
    std::tie(call.accepted, call.completed) = progress();
    accepted();
    call.ordinal = ++ordinal;
    writer->WriteCall(call);
    ++recordedCalls;
}

void FrameRecorder::FrameBoundary() {
    const RecorderLockScope held;
    auto lock = lockAdmissions();
    guarded([&] { frameBoundaryLocked(lock); });
}

bool FrameRecorder::frameBoundaryLocked(std::unique_lock<std::mutex>& lock, bool mayStart) {
    ++boundaries;
    if (state == State::Recording) {
        guestClock.push_back(sceKernelGetProcessTime());
        if (++recordedFrames >= frames) finish();
        return false;
    }
    if (state != State::Waiting || holdingAdmissions || !mayStart || !triggered()) return false;
    start(lock);
    return true;
}

void FrameRecorder::RewindTailFlips(std::uint64_t flips) {
    const RecorderLockScope held;
    auto lock = lockAdmissions();
    bool startedBusy = false;
    guarded([&] {
        while (rewindTailFlips < flips) {
            ++rewindTailFlips;
            if (frameBoundaryLocked(lock, !startedBusy)) startedBusy = busyStart.count() != 0;
        }
    });
}

void FrameRecorder::RewindReleased(std::uint32_t queue) {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        releasesLeftToNextCall.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (state == State::Recording) emitDelta(queue);
}

bool FrameRecorder::triggered() {
    if (!trigger.empty()) {
        std::error_code error;
        if (!std::filesystem::exists(trigger, error)) return false;
        std::ifstream file(trigger);
        std::uint64_t requested = 0;
        if (file >> requested && requested != 0) frames = requested;
        return true;
    }
    return boundaries >= std::max<std::uint64_t>(atBoundary, 1);
}

bool FrameRecorder::settle(std::optional<std::uint32_t> releasing) {
    auto& driver = DriverDetail::Driver::Get();
    const auto [accepted, completed] = progress();
    if (completed >= accepted || driver.SettledHeld()) return true;
    const auto wait = [&](std::chrono::milliseconds timeout) {
        if (settlementWaitObserver) settlementWaitObserver();
        return releasing ? driver.WaitSettledAtReleasedRewindFor(*releasing, timeout) : driver.WaitSettledFor(timeout);
    };
    if (WaitWhileProgressing(wait, [&] { return driver.WorkProgress(); }, stall)) return true;
    const auto reason = "stopped: the GPU work submitted before a memory delta neither finished nor waited for the title, and made no progress for " + std::to_string(stall.count()) + " ms" + (releasing ? " after a REWIND release" : "");
    stop(reason.c_str());
    return false;
}

void FrameRecorder::emitDelta(std::optional<std::uint32_t> releasing, std::span<const Shader* const> shaders) {
    const GuestClockHold clock;
    if (abandonIfDiskLow()) return;
    auto& driver = DriverDetail::Driver::Get();
    const struct Hold {
        DriverDetail::Driver& driver;
        ~Hold() { driver.ReleaseSettled(); }
    } hold{driver};
    std::vector<Span> spans;
    if (!shaders.empty()) {
        const auto [accepted, completed] = progress();
        const auto read = [&](const void* source, void* destination, std::size_t bytes) {
            if (state != State::Recording) return false;
            const auto address = pointer(source);
            const bool trapped = readTrapped(address, bytes);
            if (!trapped && !GuestMemory::Accessible(source, bytes)) return false;
            if (trapped || !Graphics::Recorder::CanReadWithoutFlush(address, bytes) || (completed < accepted && gpuWritable(address, bytes))) {
                if (!settle(releasing)) return false;
                GuestMemory::FlushGpuWrites(address, bytes);
            }
            if (readShaderBytes(source, destination, bytes)) return true;
            if (trapped || !readTrapped(address, bytes) || !settle(releasing)) return false;
            GuestMemory::FlushGpuWrites(address, bytes);
            return readShaderBytes(source, destination, bytes);
        };
        std::set<std::uint64_t> blocks;
        std::set<std::uint64_t> hostPages;
        collectShaderPages(shaders, blocks, hostPages, read);
        if (state != State::Recording || (blocks.empty() && hostPages.empty())) return;
        const auto added = newRanges();
        if (!added.empty() && !settle(releasing)) return;
        CapturedSpans captured;
        for (const auto& range : ranges) {
            if (range.readable) captured.Add(range.address, range.address + range.bytes);
        }
        for (const auto block : blocks) {
            const auto since = blockSince(block);
            captured.Covering(block, block + FrameCaptureWriter::BlockBytes, [&](std::uint64_t first, std::uint64_t stop) { spans.push_back({first, stop - first, since}); });
        }
        std::vector<std::pair<std::uint64_t, std::uint64_t>> hostSpans;
        for (const auto page : hostPages) captured.Covering(page, page + HostPageBytes, [&](std::uint64_t first, std::uint64_t stop) { hostSpans.emplace_back(first, stop); });
        std::vector<std::pair<std::uint64_t, std::uint64_t>> changed;
        std::vector<std::byte> sample;
        for (const auto& [first, stop] : hostSpans) {
            sample.resize(static_cast<std::size_t>(stop - first));
            if (!read(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first)), sample.data(), sample.size())) {
                if (state != State::Recording) return;
                continue;
            }
            const auto known = hostPageHashes.find(first);
            if (known == hostPageHashes.end() || known->second != contentHash(sample)) changed.emplace_back(first, stop);
        }
        writeDelta(spans, changed, added, releasing);
        std::map<std::uint64_t, std::uint64_t> marks;
        for (const auto& span : spans) {
            const auto block = span.address & ~std::uint64_t{FrameCaptureWriter::BlockBytes - 1};
            const auto [found, inserted] = marks.try_emplace(block, span.since);
            if (!inserted) found->second = std::min(found->second, span.since);
        }
        for (const auto& [block, since] : marks) shaderMarks[block] = since;
        return;
    }
    if (releasing && !settle(releasing)) return;
    auto added = newRanges();
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        auto& range = ranges[index];
        if (range.directAlias && !range.readable && aliasReadable(range)) {
            added.push_back(index);
        }
    }
    if ((!added.empty() || std::ranges::any_of(ranges, [](const Range& range) { return gpuHostRange(range); })) && !settle(releasing)) return;
    std::ranges::sort(added);
    std::vector<std::size_t> owners;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto& range = ranges[index];
        if (!collectsDeltas(range) || std::binary_search(added.begin(), added.end(), index)) continue;
        if (gpuHostRange(range)) GuestMemory::FlushGpuWrites(range.address, range.bytes);
        spans.push_back({range.address, range.bytes, range.since});
        owners.push_back(index);
    }
    writeDelta(spans, {}, added, releasing);
    for (std::size_t index = 0; index < owners.size(); ++index) ranges[owners[index]].since = spans[index].since;
}

std::map<std::size_t, FrameRecorder::AliasFragments> FrameRecorder::identifyDirectAliases() {
    constexpr std::uint64_t MappingAlignment = 65536;
    constexpr auto RequiredAccess = FrameRangeAccess::Readable | FrameRangeAccess::Writable |
                                   FrameRangeAccess::Gpu | FrameRangeAccess::GpuWritable;
    const auto readableView = [&](const Range& range) {
        return range.kind != FrameRangeKind::Host && range.readable && (range.access & RequiredAccess) == RequiredAccess;
    };
    std::map<std::pair<std::uint64_t, std::uint64_t>, AliasFragments> sharedRanges;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto address = ranges[index].address;
        if (address % MappingAlignment != 0 || !readableView(ranges[index])) continue;
        std::uintptr_t end = 0;
        std::uint64_t offset = 0;
        if (!KernelDirectReadWriteView_nid_no_patch(address, &end, &offset) ||
            end <= address || end % MappingAlignment != 0 || offset % MappingAlignment != 0) continue;
        auto cursor = address;
        auto next = index;
        while (next < ranges.size() && cursor < end) {
            const auto& fragment = ranges[next];
            if (fragment.address != cursor || fragment.bytes > end - cursor || !readableView(fragment)) break;
            cursor += fragment.bytes;
            ++next;
        }
        if (cursor == end) {
            sharedRanges[{offset, end - address}].emplace_back(index, next);
            index = next - 1;
        }
    }
    std::lock_guard lock(gpuStoresMutex);
    std::map<std::size_t, AliasFragments> aliases;
    for (auto& [key, mappings] : sharedRanges) {
        if (mappings.size() < 2) continue;
        for (const auto& [first, end] : mappings) {
            aliasViews.Add(ranges[first].address, key.second, ranges[mappings.front().first].address);
            bool watched = false;
#if defined(__linux__) || defined(__APPLE__)
            watched = GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(ranges[first].address, key.second);
#endif
            ranges[first].directAlias = Range::DirectAlias{key.first, key.second, watched};
            for (auto index = first + 1; index < end; ++index) ranges[index].directAlias = Range::DirectAlias{};
        }
        const auto first = mappings.front().first;
        aliases.emplace(first, std::move(mappings));
    }
    return aliases;
}

void FrameRecorder::writeRange(Range& range) {
    if (const auto& alias = range.directAlias) {
        if (alias->bytes == 0) return;
        const auto access = range.access | (alias->watched ? FrameRangeAccess::AliasWatched : 0u);
        range.recordOffset = writer->WriteRange(range.address, alias->bytes, FrameRangeKind::DirectAlias, 0x04u, access, range.recordOffset, alias->offset);
        return;
    }
    range.recordOffset = writer->WriteRange(range.address, range.bytes, range.kind, range.protection, range.access, range.recordOffset);
}

std::vector<std::size_t> FrameRecorder::newRanges() {
    const auto current = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (current == allocationsGeneration) return {};
    allocationsGeneration = current;
    struct Covered {
        std::uint64_t end = 0;
        std::size_t index = 0;
    };
    std::map<std::uint64_t, Covered> covered;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        auto& entry = covered[ranges[index].address];
        const auto end = ranges[index].address + ranges[index].bytes;
        if (end > entry.end) entry = {end, index};
    }
    const auto split = [&](auto entry, std::uint64_t at) {
        auto& left = ranges[entry->second.index];
        auto right = left;
        right.address = at;
        right.bytes = entry->second.end - at;
        right.recordOffset = -1;
        left.bytes = at - left.address;
        writeRange(left);
        writeRange(right);
        const auto tail = covered.emplace(at, Covered{entry->second.end, ranges.size()}).first;
        entry->second.end = at;
        ranges.push_back(right);
        return tail;
    };
    std::vector<std::size_t> added;
    for (const auto& range : committedRanges()) {
        const auto end = range.address + range.bytes;
        for (auto at = range.address; at < end;) {
            const auto next = covered.upper_bound(at);
            if (next != covered.begin() && std::prev(next)->second.end > at) {
                auto entry = std::prev(next);
                const auto stop = std::min(end, entry->second.end);
                const auto& original = ranges[entry->second.index];
                if ((original.access | range.access) != original.access) {
                    if (original.kind == FrameRangeKind::Host) {
                        if (entry->first < at) entry = split(entry, at);
                        if (stop < entry->second.end) split(entry, stop);
                    }
                    auto& stored = ranges[entry->second.index];
                    const bool compared = collectsDeltas(stored);
                    stored.access |= range.access;
                    if (!compared && collectsDeltas(stored)) added.push_back(entry->second.index);
                    else writeRange(stored);
                }
                at = stop;
                continue;
            }
            auto piece = range;
            piece.address = at;
            piece.bytes = (next == covered.end() ? end : std::min(end, next->first)) - at;
            added.push_back(ranges.size());
            ranges.push_back(piece);
            ++lateRanges;
            at += piece.bytes;
        }
    }
    return added;
}

void FrameRecorder::collectShaderPages(std::span<const Shader* const> shaders, std::set<std::uint64_t>& blocks, std::set<std::uint64_t>& hostPages, const std::function<bool(const void*, void*, std::size_t)>& read) {
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    const auto note = [&](const void* address, std::uint64_t bytes = 0) {
        if (address == nullptr) return;
        const auto at = pointer(address);
        const bool arena = at >= arenaBase && at - arenaBase < arenaBytes;
        const auto blockBytes = arena ? FrameCaptureWriter::BlockBytes : HostPageBytes;
        const auto begin = at & ~std::uint64_t{blockBytes - 1};
        const auto count = bytes != 0 ? (at - begin + bytes + blockBytes - 1) / blockBytes : 2;
        auto& pages = arena ? blocks : hostPages;
        for (std::uint64_t index = 0; index < count; ++index) pages.insert(begin + index * blockBytes);
    };
    for (const auto* shader : shaders) {
        Shader header;
        if (!shader || !read(shader, &header, sizeof(header))) continue;
        note(shader);
        note(const_cast<const void*>(header.code), header.shader_size);
        note(header.user_data);
        note(header.cx_registers);
        note(header.sh_registers);
        note(header.specials);
        note(header.input_semantics);
        note(header.output_semantics);
        ShaderUserData data;
        if (!header.user_data || !read(header.user_data, &data, sizeof(data))) continue;
        note(data.direct_resource_offset);
        for (const auto* sharps : data.sharp_resource_offset) note(sharps);
    }
}

bool FrameRecorder::collectsDeltas(const Range& range) {
    return gpuHostRange(range) || (range.readable && ((range.access & FrameRangeAccess::Writable) != 0 || range.kind == FrameRangeKind::Watched || range.kind == FrameRangeKind::Unwatched));
}

void FrameRecorder::seedUnwatchedPages(std::uint64_t address, std::span<const std::byte> bytes) {
    for (std::size_t at = 0; at < bytes.size();) {
        const auto block = static_cast<std::size_t>(std::min<std::uint64_t>(FrameCaptureWriter::BlockBytes - (address + at) % FrameCaptureWriter::BlockBytes, bytes.size() - at));
        if (!GuestMemory::Watched(address + at, block)) {
            for (std::size_t page = at; page < at + block;) {
                const auto size = std::min<std::size_t>(HostPageBytes - (address + page) % HostPageBytes, at + block - page);
                if (!GuestMemory::Watched(address + page, size)) GuestMemory::SeedComparedPages(address + page, bytes.subspan(page, size));
                page += size;
            }
        }
        at += block;
    }
}

std::uint64_t FrameRecorder::blockSince(std::uint64_t block) const {
    const auto end = block + FrameCaptureWriter::BlockBytes;
    const auto found = shaderMarks.find(block);
    const std::uint64_t mark = found != shaderMarks.end() ? found->second : startGeneration;
    std::uint64_t covered = 0;
    auto since = std::numeric_limits<std::uint64_t>::max();
    for (const auto& range : ranges) {
        if ((range.kind != FrameRangeKind::Watched && range.kind != FrameRangeKind::Unwatched) || range.address >= end || block >= range.address + range.bytes) continue;
        covered += std::min(end, range.address + range.bytes) - std::max(block, range.address);
        since = std::min(since, range.since);
    }
    return covered == FrameCaptureWriter::BlockBytes ? std::max(mark, since) : mark;
}

void FrameRecorder::CapturedSpans::Add(std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) return;
    auto next = spans.upper_bound(begin);
    if (next != spans.begin() && std::prev(next)->second >= begin) --next;
    while (next != spans.end() && next->first <= end) {
        begin = std::min(begin, next->first);
        end = std::max(end, next->second);
        next = spans.erase(next);
    }
    spans.emplace(begin, end);
}

void FrameRecorder::MergeOverlappingBlocks(std::vector<std::pair<std::uint64_t, std::uint64_t>>& blocks) {
    std::ranges::sort(blocks);
    std::size_t merged = 0;
    for (const auto& block : blocks) {
        const bool aligned = block.first % 4 == 0 && block.second % 4 == 0 && merged != 0 && blocks[merged - 1].first % 4 == 0 && blocks[merged - 1].second % 4 == 0;
        if (aligned && block.first < blocks[merged - 1].second) blocks[merged - 1].second = std::max(blocks[merged - 1].second, block.second);
        else blocks[merged++] = block;
    }
    blocks.resize(merged);
}

void FrameRecorder::writeDelta(std::span<Span> spans, std::span<const std::pair<std::uint64_t, std::uint64_t>> hostSpans, std::span<const std::size_t> added, std::optional<std::uint32_t> releasing) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> blocks;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    struct Edge {
        std::uint64_t address;
        std::span<const std::byte> baseline;
    };
    std::vector<Edge> deferred;
    std::vector<std::byte> edgeBytes;
    const auto compareEdge = [&](const Edge& edge, bool settled) {
        edgeBytes.resize(edge.baseline.size());
        if (settled) readGuest(edge.address, edgeBytes);
        else hostOnlySampleBytes += ReadAroundRanges(edge.address, edgeBytes, Graphics::HostOnlySampleRanges(edge.address, edgeBytes.size()), GuestMemory::ReadCommittedUnsynced);
        if (!std::ranges::equal(edgeBytes, edge.baseline)) blocks.emplace_back(edge.address, edge.address + edgeBytes.size());
    };
    const auto collectBlocks = [&] {
        for (auto& span : spans) {
            if (const auto since = GuestMemory::CollectWrittenBlocks(span.address, static_cast<std::size_t>(span.bytes), span.since, written); since != 0) span.since = since;
            blocks.insert(blocks.end(), written.begin(), written.end());
            const auto compare = std::chrono::steady_clock::now();
            GuestMemory::ChangedComparedPages(span.address, static_cast<std::size_t>(span.bytes), written);
            unwatchedCompareSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - compare).count();
            for (const auto& [begin, end] : written) unwatchedChangedBytes += end - begin;
            blocks.insert(blocks.end(), written.begin(), written.end());
        }
        for (const auto& span : spans) {
            const auto end = span.address + span.bytes;
            for (auto edge = comparedEdges.lower_bound(span.address & ~std::uint64_t{HostPageBytes - 1}); edge != comparedEdges.end() && edge->first < end; ++edge) {
                const auto begin = std::max(span.address, edge->first);
                const auto stop = std::min(end, edge->first + edge->second.size());
                if (begin >= stop) continue;
                const Edge sample{begin, std::span(edge->second).subspan(begin - edge->first, stop - begin)};
                if (releasing) compareEdge(sample, true);
                else if (Graphics::Recorder::CanReadWithoutFlush(begin, sample.baseline.size())) compareEdge(sample, false);
                else deferred.push_back(sample);
            }
        }
    };
    if (!releasing) collectBlocks();
    if ((!blocks.empty() || !deferred.empty() || !hostSpans.empty()) && !settle(releasing)) return;
    auto& driver = DriverDetail::Driver::Get();
    const auto [accepted, completed] = progress();
    std::vector<std::array<std::uint64_t, 4>> parked;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> releaseControls;
    for (const auto& wait : driver.AwaitedWaits()) {
        if (wait.bytes == 0) parked.push_back({wait.address, 0, 0, 0});
        else parked.push_back({wait.address, wait.reference, wait.mask, wait.function | (std::uint64_t{wait.bytes} << 32u)});
        if (releasing && wait.bytes == 0) releaseControls.emplace_back(wait.address, static_cast<std::uint32_t>(Pm4::LoadLabel(wait.address, sizeof(std::uint32_t))));
    }
    std::ranges::sort(parked);
    if (releasing) collectBlocks();
    for (const auto& edge : deferred) compareEdge(edge, true);
    for (const auto& [control, value] : releaseControls) {
        const auto end = control + sizeof(value);
        if (std::ranges::any_of(spans, [&](const Span& span) { return span.address <= control && end <= span.address + span.bytes; })) blocks.emplace_back(control, end);
    }
    MergeOverlappingBlocks(blocks);
    const auto controlsMatch = [&](std::uint64_t address, std::span<const std::byte> bytes) {
        for (const auto& [control, sampled] : releaseControls) {
            const auto translated = aliasViews.Address(control);
            bool matches = true;
            aliasViews.ForEach(address, bytes.size(), [&](auto canonical, auto offset, auto length) {
                if (translated < canonical || translated - canonical >= length || sizeof(sampled) > length - (translated - canonical)) return;
                std::uint32_t value = 0;
                std::memcpy(&value, bytes.data() + offset + (translated - canonical), sizeof(value));
                matches = matches && value == sampled;
            });
            if (!matches) {
                stop("stopped: a REWIND control changed while recording its release delta");
                return false;
            }
        }
        return true;
    };
    const auto group = deltaGroups + 1;
    bool any = false;
    std::vector<std::byte> bytes;
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    const auto writeTitleWords = [&](std::uint64_t address, bool zero = false) {
        keepTitleWords(address, bytes, runs, zero, releaseControls);
        for (const auto& [offset, length] : runs) {
            writer->WriteDelta(group, completed, address + offset, std::span<const std::byte>(bytes).subspan(offset, length));
            deltaBytes += length;
            any = true;
        }
    };
    for (const auto index : added) {
        auto& range = ranges[index];
        settleTrapped(range);
        if (range.directAlias && !range.readable) range.readable = aliasReadable(range);
        writeRange(range);
        const bool collected = collectsDeltas(range);
        if (collected) range.since = GuestMemory::CollectWrittenBlocks(range.address, static_cast<std::size_t>(range.bytes), std::numeric_limits<std::uint64_t>::max(), written);
        if (!range.readable) {
            unreadableBytes += range.bytes;
            continue;
        }
        for (std::uint64_t at = 0; at < range.bytes;) {
            bytes.resize(static_cast<std::size_t>(std::min<std::uint64_t>(FrameCaptureWriter::BlockBytes, range.bytes - at)));
            readGuest(range.address + at, bytes);
            if (!controlsMatch(range.address + at, bytes)) return;
            if (collected) seedComparedBytes(range.address + at, bytes);
            const bool zero = std::all_of(bytes.begin(), bytes.end(), [](std::byte value) { return value == std::byte{0}; });
            if (!zero || collected) updateCapturedBytes(range.address + at, bytes);
            writeTitleWords(range.address + at, zero && !collected);
            at += bytes.size();
        }
    }
    for (const auto& [begin, end] : hostSpans) {
        bytes.resize(static_cast<std::size_t>(end - begin));
        if (!readShaderBytes(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(begin)), bytes.data(), bytes.size())) continue;
        const auto hash = contentHash(bytes);
        const auto known = hostPageHashes.find(begin);
        if (known != hostPageHashes.end() && known->second == hash) continue;
        updateCapturedBytes(begin, bytes);
        hostPageHashes[begin] = hash;
        writeTitleWords(begin);
    }
    for (const auto& [begin, end] : blocks) {
        bytes.resize(static_cast<std::size_t>(end - begin));
        readGuest(begin, bytes);
        if (!controlsMatch(begin, bytes)) return;
        updateCapturedBytes(begin, bytes);
        writeTitleWords(begin);
    }
    if (!any) return;
    deltaGroups = group;
    auto call = make(FrameCallKind::Memory);
    call.ordinal = ++ordinal;
    call.accepted = accepted;
    call.completed = completed;
    call.values = {group, parked.size()};
    for (const auto& wait : parked) call.values.insert(call.values.end(), wait.begin(), wait.end());
    writer->WriteCall(call);
}

void FrameRecorder::endGpuStores() {
    notingGpuStores = false;
    std::lock_guard lock(gpuStoresMutex);
    gpuStores.words.clear();
    gpuStores.fills.clear();
}

void FrameRecorder::noteGpuStore(std::uint64_t address, std::span<const std::byte> bytes) {
    std::lock_guard lock(gpuStoresMutex);
    aliasViews.ForEach(address, bytes.size(), [&](auto canonical, auto offset, auto length) {
        if (bytes.size() > GpuStores::WordLimit) gpuStores.Forget(canonical, canonical + length);
        else gpuStores.Store(canonical, bytes.subspan(offset, length));
    });
}

void FrameRecorder::noteGpuFill(std::uint64_t address, std::uint64_t bytes, const std::array<std::uint32_t, 4>& pattern) {
    std::lock_guard lock(gpuStoresMutex);
    aliasViews.ForEach(address, bytes, [&](auto canonical, auto offset, auto length) {
        if (address % 4 != 0 || bytes % 4 != 0) {
            gpuStores.Forget(canonical, canonical + length);
            return;
        }
        auto rotated = pattern;
        std::ranges::rotate(rotated, rotated.begin() + (offset % 16) / 4);
        gpuStores.Fill(canonical, length, rotated);
    });
}

void FrameRecorder::keepTitleWords(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::pair<std::size_t, std::size_t>>& runs, bool zero, std::span<const std::pair<std::uint64_t, std::uint32_t>> controls) {
    std::lock_guard lock(gpuStoresMutex);
    runs.clear();
    std::vector<std::pair<std::size_t, std::size_t>> piece;
    std::uint64_t driverBytes = 0;
    aliasViews.ForEach(address, bytes.size(), [&](auto canonical, auto offset, auto length) {
        if (length == bytes.size()) {
            driverBytes += gpuStores.KeepTitleWords(canonical, bytes, runs, zero);
            return;
        }
        driverBytes += gpuStores.KeepTitleWords(canonical, bytes.subspan(offset, length), piece, zero);
        for (const auto& [first, count] : piece) runs.emplace_back(offset + first, count);
    });
    std::uint64_t kept = 0;
    for (const auto& [offset, length] : runs) kept += length;
    bool forced = false;
    for (const auto& [control, value] : controls) {
        const auto translated = aliasViews.Address(control);
        aliasViews.ForEach(address, bytes.size(), [&](auto canonical, auto offset, auto length) {
            const auto first = std::max(canonical, translated);
            const auto stop = std::min(canonical + length, translated + sizeof(value));
            if (first >= stop) return;
            runs.emplace_back(offset + first - canonical, stop - first);
            gpuStores.Forget(first, stop);
            forced = true;
        });
    }
    if (forced) {
        std::ranges::sort(runs);
        std::size_t merged = 0;
        for (const auto& run : runs) {
            if (merged != 0 && run.first <= runs[merged - 1].first + runs[merged - 1].second) runs[merged - 1].second = std::max(runs[merged - 1].first + runs[merged - 1].second, run.first + run.second) - runs[merged - 1].first;
            else runs[merged++] = run;
        }
        runs.resize(merged);
        std::uint64_t recorded = 0;
        for (const auto& [offset, length] : runs) recorded += length;
        driverBytes -= std::min(driverBytes, recorded - kept);
    }
    gpuStoreBytes += driverBytes;
}

void FrameRecorder::GpuStores::Store(std::uint64_t address, std::span<const std::byte> bytes) {
    if (bytes.empty()) return;
    const auto end = address + bytes.size();
    Forget(address, end);
    if (bytes.size() > WordLimit) return;
    for (auto at = address; at < end;) {
        const auto word = at & ~std::uint64_t{3};
        auto& stored = words[word];
        for (; at < end && at < word + 4; ++at) {
            const auto shift = static_cast<std::uint32_t>(at - word) * 8u;
            stored.value = (stored.value & ~(0xffu << shift)) | (std::to_integer<std::uint32_t>(bytes[at - address]) << shift);
            stored.known |= static_cast<std::uint8_t>(1u << (at - word));
        }
    }
}

void FrameRecorder::GpuStores::Fill(std::uint64_t address, std::uint64_t bytes, const std::array<std::uint32_t, 4>& pattern) {
    if (bytes == 0) return;
    Forget(address, address + bytes);
    if (address % 4 == 0 && bytes % 4 == 0) fills.emplace(address, FillRun{address, address + bytes, pattern});
}

std::uint32_t FrameRecorder::GpuStores::FillRun::At(std::uint64_t word) const {
    return pattern[((word - origin) % 16) / 4];
}

void FrameRecorder::GpuStores::Forget(std::uint64_t begin, std::uint64_t end) {
    const auto low = begin & ~std::uint64_t{3};
    const auto high = (end + 3) & ~std::uint64_t{3};
    const auto outside = [&](std::uint64_t word) {
        std::uint8_t mask = 0;
        for (std::uint64_t byte = 0; byte < 4; ++byte) {
            if (word + byte < begin || word + byte >= end) mask |= static_cast<std::uint8_t>(1u << byte);
        }
        return mask;
    };
    for (auto word = words.lower_bound(low); word != words.end() && word->first < end;) {
        word->second.known &= outside(word->first);
        if (word->second.known == 0) word = words.erase(word);
        else ++word;
    }
    auto fill = fills.upper_bound(begin);
    if (fill != fills.begin()) --fill;
    while (fill != fills.end() && fill->first < end) {
        if (fill->second.end <= begin) {
            ++fill;
            continue;
        }
        const auto start = fill->first;
        const auto kept = fill->second;
        fill = fills.erase(fill);
        if (start < low) fills.emplace(start, FillRun{kept.origin, low, kept.pattern});
        if (high < kept.end) fills.emplace(high, FillRun{kept.origin, kept.end, kept.pattern});
        for (const auto word : {low, high - 4}) {
            const auto mask = outside(word);
            if (mask != 0 && start <= word && word < kept.end) words[word] = StoredWord{kept.At(word), mask};
        }
    }
}

std::uint64_t FrameRecorder::GpuStores::KeepTitleWords(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::pair<std::size_t, std::size_t>>& runs, bool zero) {
    runs.clear();
    const auto end = address + bytes.size();
    auto word = words.lower_bound(address & ~std::uint64_t{3});
    auto fill = fills.upper_bound(address);
    if (fill != fills.begin()) --fill;
    if (fill != fills.end() && fill->second.end <= address) ++fill;
    const bool stored = word != words.end() && word->first < end;
    const bool filled = fill != fills.end() && fill->first < end;
    if (zero && !stored && !filled) return 0;
    if (!stored && !filled) {
        if (!bytes.empty()) runs.emplace_back(0, bytes.size());
        return 0;
    }
    std::uint64_t driverBytes = 0;
    std::size_t open = bytes.size();
    for (auto at = address & ~std::uint64_t{3}; at < end; at += 4) {
        std::uint32_t expected = 0;
        std::uint8_t known = 0;
        if (word != words.end() && word->first == at) {
            expected = word->second.value;
            known = word->second.known;
            ++word;
        } else {
            while (fill != fills.end() && fill->second.end <= at) ++fill;
            if (fill != fills.end() && fill->first <= at) {
                expected = fill->second.At(at);
                known = 0xf;
            }
        }
        const auto first = std::max(at, address);
        const auto last = std::min(at + 4, end);
        std::uint32_t current = 0;
        std::memcpy(reinterpret_cast<std::byte*>(&current) + (first - at), bytes.data() + (first - address), static_cast<std::size_t>(last - first));
        const auto differs = current ^ expected;
        for (auto byte = first; byte < last; ++byte) {
            const auto offset = static_cast<std::size_t>(byte - address);
            const bool driver = (known & (1u << (byte - at))) != 0 && ((differs >> ((byte - at) * 8u)) & 0xffu) == 0;
            if (driver) {
                ++driverBytes;
                if (open != bytes.size()) runs.emplace_back(open, offset - open);
                open = bytes.size();
            } else if (open == bytes.size()) {
                open = offset;
            }
        }
    }
    if (open != bytes.size()) runs.emplace_back(open, bytes.size() - open);
    for (const auto& [offset, length] : runs) Forget(address + offset, address + offset + length);
    return driverBytes;
}

void FrameRecorder::settleTrapped(Range& range) {
    if (!range.trapped) return;
    GuestMemory::FlushGpuWrites(range.address, static_cast<std::size_t>(range.bytes));
    range.readable = GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(range.address)), static_cast<std::size_t>(range.bytes));
    if (!range.readable) range.protection = FrameMemoryChunk::NoAccess;
}

void FrameRecorder::seedComparedBytes(std::uint64_t address, std::span<const std::byte> bytes) {
    seedUnwatchedPages(address, bytes);
    for (std::size_t offset = 0; offset < bytes.size();) {
        const auto at = address + offset;
        const auto count = std::min<std::size_t>(HostPageBytes - (at % HostPageBytes), bytes.size() - offset);
        if (count != HostPageBytes) comparedEdges[at] = std::vector<std::byte>(bytes.begin() + offset, bytes.begin() + offset + count);
        offset += count;
    }
}

void FrameRecorder::updateCapturedBytes(std::uint64_t address, std::span<const std::byte> bytes) {
    GuestMemory::UpdateComparedPages(address, bytes);
    const auto end = address + bytes.size();
    const auto first = address & ~std::uint64_t{HostPageBytes - 1};
    for (auto page = hostPageHashes.lower_bound(first); page != hostPageHashes.end() && page->first < end;) page = hostPageHashes.erase(page);
    for (auto edge = comparedEdges.lower_bound(first); edge != comparedEdges.end() && edge->first < end; ++edge) {
        const auto begin = std::max(address, edge->first);
        const auto stop = std::min(end, edge->first + edge->second.size());
        if (begin < stop) std::copy_n(bytes.begin() + (begin - address), stop - begin, edge->second.begin() + (begin - edge->first));
    }
}

void FrameRecorder::recordHostDepthPlanes() {
    if (abandonIfDiskLow()) return;
    const auto completed = progress().second;
    const auto group = deltaGroups + 1;
    const auto planes = Graphics::ReadHostDepthPlanes([&](std::uint64_t address, std::span<const std::byte> bytes) {
        writer->WriteDelta(group, completed, address, bytes);
        depthPlaneBytes += bytes.size();
    });
    depthPlanes = planes.read;
    depthPlanesLeft = planes.left;
    if (depthPlaneBytes == 0) return;
    depthPlaneGroup = group;
    deltaGroups = group;
    deltaBytes += depthPlaneBytes;
}

void FrameRecorder::snapshot(Range& range, const std::function<void(std::uint64_t, std::span<const std::byte>)>& inspect) {
    writeRange(range);
    if (!range.readable) {
        unreadableBytes += range.bytes;
        return;
    }
    std::vector<std::byte> bytes;
    for (std::uint64_t at = 0; at < range.bytes; at += SnapshotPieceBytes) {
        if (abandonIfDiskLow()) return;
        bytes.resize(static_cast<std::size_t>(std::min<std::uint64_t>(SnapshotPieceBytes, range.bytes - at)));
        readGuest(range.address + at, bytes);
        if (snapshotReadForTest) snapshotReadForTest(range.address + at, bytes);
        inspect(range.address + at, bytes);
        if (collectsDeltas(range)) seedComparedBytes(range.address + at, bytes);
        snapshotBytes += writer->WriteSnapshot(range.address + at, bytes);
    }
}

bool FrameRecorder::aliasReadable(const Range& range) {
    if (aliasReadableForTest) return aliasReadableForTest(range.address, range.bytes);
    return GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(range.address)), range.bytes);
}

void FrameRecorder::snapshotAliases(const AliasFragments& mappings, const std::function<void(std::uint64_t, std::span<const std::byte>)>& inspect) {
    const auto& canonical = ranges[mappings.front().first];
    std::vector<std::size_t> fragments;
    for (const auto& [first, end] : mappings) {
        for (auto index = first; index < end; ++index) {
            auto& fragment = ranges[index];
            settleTrapped(fragment);
            if (fragment.readable && !fragment.trapped) fragment.readable = aliasReadable(fragment);
        }
        writeRange(ranges[first]);
        fragments.push_back(first);
    }
    std::vector<std::byte> bytes;
    for (std::uint64_t offset = 0; offset < canonical.directAlias->bytes;) {
        if (abandonIfDiskLow()) return;
        auto count = std::min<std::uint64_t>(SnapshotPieceBytes, canonical.directAlias->bytes - offset);
        std::optional<std::uint64_t> source;
        for (std::size_t view = 0; view < mappings.size(); ++view) {
            const auto begin = ranges[mappings[view].first].address + offset;
            auto& index = fragments[view];
            while (ranges[index].address + ranges[index].bytes <= begin) ++index;
            const auto& fragment = ranges[index];
            count = std::min(count, fragment.address + fragment.bytes - begin);
            if (!source && fragment.readable) source = begin;
        }
        if (source) {
            bytes.resize(static_cast<std::size_t>(count));
            for (const auto& mapping : mappings) {
                const auto address = ranges[mapping.first].address + offset;
                if (address != *source) GuestMemory::FlushGpuWrites(address, bytes.size());
            }
            readGuest(*source, bytes);
            for (const auto& mapping : mappings) {
                const auto address = ranges[mapping.first].address + offset;
                inspect(address, bytes);
                seedComparedBytes(address, bytes);
                snapshotBytes += writer->WriteSnapshot(address, bytes);
            }
        } else {
            writer->WriteRange(canonical.address + offset, count, FrameRangeKind::Unwatched,
                               FrameMemoryChunk::NoAccess, FrameRangeAccess::AliasUnread);
            unreadableBytes += count;
        }
        offset += count;
    }
}

void FrameRecorder::readGuest(std::uint64_t address, std::span<std::byte> bytes) {
    hostOnlySampleBytes += ReadAroundRanges(address, bytes, Graphics::HostOnlySampleRanges(address, bytes.size()), GuestMemory::ReadCommitted);
}

bool FrameRecorder::abandonIfDiskLow() {
    std::error_code error;
    const auto space = std::filesystem::space(directory, error);
    static const auto minimumFree = readNumber(std::getenv("APS5_FRAME_CAPTURE_MIN_FREE_BYTES"), MinimumFreeBytes);
    if (error || space.available >= minimumFree) return false;
    stop("stopped: less than 4 GiB free on the capture volume");
    return true;
}

void FrameRecorder::stop(const char* reason) {
    GuestMemory::SetOwnStoreCompare(false);
    GuestMemory::SetLeftWatchCompare(false);
    const auto line = warningLine(reason);
    warnings.push_back(line);
    std::fprintf(stderr, "[frame-capture] %s\n", line.c_str());
    try {
        const GuestClockHold clock;
        writer->Finish(header());
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "[frame-capture] %s\n", failure.what());
    }
    writer.reset();
    endGpuStores();
    state = State::Done;
}

void FrameRecorder::SetSettlementWaitObserverForTest(std::function<void()> observer) {
    settlementWaitObserver = std::move(observer);
}

void FrameRecorder::SetStartIdleWaitForTest(std::function<bool()> wait) {
    startIdleWaitForTest = std::move(wait);
}

void FrameRecorder::SetBeforeSnapshotForTest(std::function<void()> observer) {
    beforeSnapshotForTest = std::move(observer);
}

void FrameRecorder::SetBeforeSnapshotValidationForTest(std::function<void()> action) {
    beforeSnapshotValidationForTest = std::move(action);
}

void FrameRecorder::SetSnapshotReadForTest(std::function<void(std::uint64_t, std::span<std::byte>)> action) {
    snapshotReadForTest = std::move(action);
}

void FrameRecorder::SetAdmissionWaitForTest(std::function<void()> wait) {
    admissionWaitForTest = std::move(wait);
}

void FrameRecorder::SetStartDiscardForTest(std::function<void()> action) {
    startDiscardForTest = std::move(action);
}

void FrameRecorder::SetAliasReadableForTest(std::function<bool(std::uint64_t, std::uint64_t)> readable) {
    aliasReadableForTest = std::move(readable);
}

bool FrameRecorder::NotingGpuStoresForTest() {
    return notingGpuStores.load(std::memory_order_relaxed);
}

std::pair<std::uint64_t, std::uint64_t> FrameRecorder::progress() const {
    auto [accepted, completed] = DriverDetail::Driver::Get().SerialProgress();
    accepted -= finishedBeforeStart.size();
    completed -= static_cast<std::uint64_t>(std::ranges::upper_bound(finishedBeforeStart, completed) - finishedBeforeStart.begin());
    return {accepted, completed};
}

void FrameRecorder::refuseStart(StartRefusal kind, const std::string& reason) {
    constexpr std::uint64_t MaxStartAttempts = 600;
    constexpr std::uint64_t WaitingReportEvery = 50;
    if (startAttempts >= MaxStartAttempts) {
        std::fprintf(stderr, "[frame-capture] giving up: %s, at all of %llu frame boundaries\n", reason.c_str(), static_cast<unsigned long long>(startAttempts));
        state = State::Done;
    } else if (startAttempts == 1 || startAttempts % WaitingReportEvery == 0 || kind != reportedRefusal) {
        std::fprintf(stderr, "[frame-capture] waiting to start the capture: %s, at %llu of up to %llu frame boundaries\n", reason.c_str(), static_cast<unsigned long long>(startAttempts),
                     static_cast<unsigned long long>(MaxStartAttempts));
    }
    reportedRefusal = kind;
}

void FrameRecorder::start(std::unique_lock<std::mutex>& lock) {
    const GuestClockHold clock;
    ++startAttempts;
    auto& driver = DriverDetail::Driver::Get();
    const bool busy = busyStart.count() != 0;
    const auto deadline = std::chrono::steady_clock::now() + busyStart;
    const auto held = " after new calls were held for " + std::to_string(busyStart.count()) + " ms";
    if (busy && unrecordedAccepts != 0) {
        holdingAdmissions = true;
        const struct AdmissionHold {
            FrameRecorder& recorder;
            ~AdmissionHold() {
                recorder.holdingAdmissions = false;
                recorder.admissionsChanged.notify_all();
            }
        } admissionHold{*this};
        if (admissionWaitForTest) admissionWaitForTest();
        admissionsChanged.wait_until(lock, deadline, [&] { return unrecordedAccepts == 0; });
    }
    if (const auto accepting = unrecordedAccepts; accepting != 0) {
        refuseStart(StartRefusal::Accepting, "a guest call was still being accepted (" + std::to_string(accepting) + " in progress)" + (busy ? held : ""));
        return;
    }
    const struct Hold {
        DriverDetail::Driver& driver;
        bool taken;
        ~Hold() {
            if (taken) driver.ReleaseSettled();
        }
    } hold{driver, busy};
    std::vector<DriverDetail::ParkedSubmission> parked;
    std::vector<std::uint64_t> finished;
    if (!busy) {
        bool titleWaited = false;
        if (!(startIdleWaitForTest ? startIdleWaitForTest() : driver.WaitIdleUnlessTitleWaitsFor(std::chrono::seconds(10), &titleWaited))) {
            const auto described = driver.DescribeBusy();
            if (titleWaited) refuseStart(StartRefusal::TitleWait, "a queue was parked on a wait only the title releases: " + described);
            else refuseStart(StartRefusal::NotIdle, "the driver was not idle within 10 s: " + described);
            return;
        }
    } else {
        const auto remaining = std::max(std::chrono::milliseconds(0), std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()));
        if (!driver.WaitSettledFor(remaining)) {
            refuseStart(StartRefusal::NotSettled, "the driver neither went idle nor parked every busy queue on a wait only the title releases" + held + ": " + driver.DescribeBusy());
            return;
        }
        std::string refusal;
        if (!driver.ParkedSubmissions(parked, finished, refusal)) {
            refuseStart(StartRefusal::NotResumable, refusal);
            return;
        }
    }
    const auto commandOrdinal = ordinal;
    const auto reportedTailFlips = rewindTailFlips;
    const auto discardStart = [&] {
        writer.reset();
        if (startDiscardForTest) startDiscardForTest();
        GuestMemory::SetOwnStoreCompare(false);
        GuestMemory::SetLeftWatchCompare(false);
        endGpuStores();
        {
            std::lock_guard lock(gpuStoresMutex);
            aliasViews = {};
        }
        ranges.clear();
        comparedEdges.clear();
        hostPageHashes.clear();
        finishedBeforeStart.clear();
        inFlightAtStart = snapshotBytes = unreadableBytes = hostOnlySampleBytes = 0;
        depthPlanes = depthPlaneBytes = depthPlaneGroup = depthPlanesLeft = deltaGroups = deltaBytes = 0;
        ordinal = commandOrdinal;
        rewindTailFlips = reportedTailFlips;
    };
    struct StartRollback {
        const decltype(discardStart)& discard;
        const int exceptions = std::uncaught_exceptions();
        bool published = false;
        ~StartRollback() {
            if (!published && std::uncaught_exceptions() > exceptions) discard();
        }
    } rollback{discardStart};
    finishedBeforeStart = std::move(finished);
    inFlightAtStart = parked.size();
    rewindTailFlips = std::max(rewindTailFlips, driver.RewindTailFlips());
    if (!GuestMemory::WriteWatched()) throw std::runtime_error("frame capture: the guest write watch is unavailable, so CPU stores during the frames cannot be recorded");
    GuestMemory::SetOwnStoreCompare(true);
    GuestMemory::SetLeftWatchCompare(true);
    startedAt = std::chrono::steady_clock::now();
    releasesLeftToNextCall.store(0, std::memory_order_relaxed);
    startBoundary = boundaries;
    allocationsGeneration = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    ranges = committedRanges();
    writer = std::make_unique<FrameCaptureWriter>(directory, 1, FrameCaptureWriter::CachedDeltaBytes, FrameCaptureWriter::CallsVersion, busy);
    const auto aliases = identifyDirectAliases();
    notingGpuStores = true;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    for (auto& range : ranges) {
        if (collectsDeltas(range)) range.since = GuestMemory::CollectWrittenBlocks(range.address, static_cast<std::size_t>(range.bytes), std::numeric_limits<std::uint64_t>::max(), written);
    }
    startGeneration = GuestMemory::TrackerGeneration();
    if (beforeSnapshotForTest) beforeSnapshotForTest();
    struct SnapshotCommandRange {
        DriverDetail::CaptureCommandRange expected;
        FrameSnapshotPieces pieces{expected.address, expected.bytes};
        std::uint64_t hash = DriverDetail::CaptureCommandRange::HashStart;
    };
    struct SnapshotWait {
        AwaitedWait expected;
        std::size_t Bytes() const { return expected.bytes == 8 ? 8 : 4; }
        std::size_t read = 0;
        std::uint64_t value = 0;
    };
    std::vector<SnapshotWait> waits;
    std::vector<SnapshotCommandRange> checked;
    for (const auto& item : parked) {
        for (const auto& range : item.commands) checked.push_back({range});
        if (item.wait.address != 0) waits.push_back({item.wait});
    }
    const std::function<void(std::uint64_t, std::span<const std::byte>)> inspect = [&](std::uint64_t address, std::span<const std::byte> bytes) {
        for (auto& wait : waits) {
            const auto next = wait.expected.address + wait.read;
            const auto end = std::min(address + bytes.size(), wait.expected.address + wait.Bytes());
            if (next < address || next >= end) continue;
            const auto piece = bytes.subspan(next - address, end - next);
            const auto value = std::as_writable_bytes(std::span(&wait.value, 1));
            std::ranges::copy(piece, value.begin() + wait.read);
            wait.read += piece.size();
        }
        for (auto& range : checked) {
            range.pieces.Add(address, bytes, [&](std::span<const std::byte> piece) { range.hash = DriverDetail::CaptureCommandRange::Hash(piece, range.hash); });
        }
    };
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        auto& range = ranges[index];
        if (const auto group = aliases.find(index); group != aliases.end()) {
            snapshotAliases(group->second, inspect);
        } else if (!range.directAlias) {
            settleTrapped(range);
            snapshot(range, inspect);
        }
        if (!writer) return;
    }
    for (const auto page : prologueHostPages) {
        const auto* address = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(page));
        if (!GuestMemory::Accessible(address, HostPageBytes)) continue;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> uncovered{{page, page + HostPageBytes}};
        for (const auto& range : ranges) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> remaining;
            for (const auto& [begin, end] : uncovered) {
                if (range.address >= end || range.address + range.bytes <= begin) {
                    remaining.emplace_back(begin, end);
                    continue;
                }
                if (begin < range.address) remaining.emplace_back(begin, range.address);
                if (range.address + range.bytes < end) remaining.emplace_back(range.address + range.bytes, end);
            }
            uncovered = std::move(remaining);
        }
        const bool writable = GuestMemory::Accessible(address, HostPageBytes, true);
        for (const auto& [begin, end] : uncovered) {
            Range range{begin, end - begin, FrameRangeKind::Host, writable ? 0x04u : 0x02u,
                FrameRangeAccess::Readable | (writable ? FrameRangeAccess::Writable : 0u), true};
            snapshot(range, inspect);
            if (!writer) return;
            ranges.push_back(range);
        }
    }
    recordHostDepthPlanes();
    if (!writer) return;
    if (busy) {
        if (beforeSnapshotValidationForTest) beforeSnapshotValidationForTest();
        std::vector<DriverDetail::ParkedSubmission> still;
        std::string refusal;
        const bool resumable = driver.ParkedSubmissions(still, finished, refusal);
        const bool commandsMatch = std::ranges::all_of(checked, [](const auto& range) {
            return range.pieces.Complete() && range.hash == range.expected.hash;
        });
        const bool waitsBlocked = std::ranges::all_of(waits, [](const auto& snapshot) {
            const auto& wait = snapshot.expected;
            if (snapshot.read != snapshot.Bytes()) return false;
            if (wait.bytes == 0) return (snapshot.value & Pm4::RewindValid) == 0;
            return !Pm4::WaitCompares(wait.function, wait.reference, wait.mask, snapshot.value);
        });
        if (!resumable || still != parked || finished != finishedBeforeStart || !commandsMatch || !waitsBlocked) {
            discardStart();
            auto kind = StartRefusal::ChangedDuringSnapshot;
            if (resumable) {
                if (!commandsMatch) {
                    kind = StartRefusal::SnapshotCommands;
                    refusal = "the snapshot does not contain the accepted command words";
                } else if (!waitsBlocked) {
                    kind = StartRefusal::SnapshotWait;
                    refusal = "the snapshot does not contain a blocked value for each parked wait";
                } else {
                    refusal = "the parked queues hold other submissions than before it";
                }
            }
            refuseStart(kind, "a submission in flight changed while the snapshot was read: " + refusal);
            return;
        }
    }
    for (const auto& call : prologue) writer->WriteCall(call);
    std::uintptr_t ringBase = 0;
    std::uint32_t ringSize = 0;
    sceAgcDriverGetTFRing(&ringBase, &ringSize);
    auto ring = make(FrameCallKind::SetTessellationFactorRing);
    ring.ordinal = ++ordinal;
    ring.address = ringBase;
    ring.size = ringSize;
    writer->WriteCall(ring);
    const auto pending = driver.PendingEopFlipTokens();
    const std::set<std::uint64_t> open(pending.begin(), pending.end());
    for (const auto& call : reservations) {
        if (open.contains(call.values.back())) writer->WriteCall(call);
    }
    for (std::size_t index = 0; index < parked.size(); ++index) {
        auto resumed = make(FrameCallKind::Submit);
        resumed.ordinal = ++ordinal;
        resumed.accepted = index;
        resumed.queue = parked[index].queue;
        resumed.address = parked[index].address;
        resumed.size = parked[index].words;
        writer->WriteCall(resumed);
    }
    auto begin = make(FrameCallKind::FrameStart);
    begin.ordinal = ++ordinal;
    std::tie(begin.accepted, begin.completed) = progress();
    begin.values = {boundaries};
    writer->WriteCall(begin);
    if (depthPlaneGroup != 0) {
        auto planes = make(FrameCallKind::Memory);
        planes.ordinal = ++ordinal;
        planes.accepted = begin.accepted;
        planes.completed = begin.completed;
        planes.values = {depthPlaneGroup, 0};
        writer->WriteCall(planes);
    }
    if (depthPlanes != 0 || depthPlanesLeft != 0) {
        std::fprintf(stderr, "[frame-capture] %llu depth and stencil planes (%.1f MiB) were only in the host's images and are recorded as the first memory delta; %llu are left out\n", static_cast<unsigned long long>(depthPlanes),
                     static_cast<double>(depthPlaneBytes) / (1024.0 * 1024.0), static_cast<unsigned long long>(depthPlanesLeft));
    }
    writer->Publish();
    rollback.published = true;
    prologueHostPages.clear();
    state = State::Recording;
    recordedFrames = 0;
    guestClock.assign(1, sceKernelGetProcessTime());
    std::fprintf(stderr, "[frame-capture] started at frame boundary %llu: %zu ranges, %.1f MiB snapshot in %.1f s, %zu submissions in flight resumed at their waits\n", static_cast<unsigned long long>(boundaries),
                 ranges.size(), static_cast<double>(snapshotBytes) / (1024.0 * 1024.0), std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count(), parked.size());
}

void FrameRecorder::finish() {
    const GuestClockHold clock;
    emitDelta();
    GuestMemory::SetOwnStoreCompare(false);
    GuestMemory::SetLeftWatchCompare(false);
    if (!writer) return;
    auto end = make(FrameCallKind::End);
    end.ordinal = ++ordinal;
    std::tie(end.accepted, end.completed) = progress();
    writer->WriteCall(end);
    writeReferenceFrames();
    writer->Finish(header());
    const auto costs = writer->Costs();
    std::fprintf(stderr, "[frame-capture] delta costs: %.1f MiB of unwatched pages changed, found by compares taking %.2f s, %llu repeated parts compared in %.2f s, %llu parts evicted from the delta cache\n",
                 static_cast<double>(unwatchedChangedBytes) / (1024.0 * 1024.0), unwatchedCompareSeconds, static_cast<unsigned long long>(costs.compared), costs.compareSeconds,
                 static_cast<unsigned long long>(costs.evicted));
    std::fprintf(stderr, "[frame-capture] %llu frames, %llu calls, %llu memory deltas (%.1f MiB), %.1f MiB raw, %.1f MiB stored in %s\n", static_cast<unsigned long long>(recordedFrames),
                 static_cast<unsigned long long>(recordedCalls), static_cast<unsigned long long>(deltaGroups), static_cast<double>(deltaBytes) / (1024.0 * 1024.0),
                 static_cast<double>(writer->RawBytes()) / (1024.0 * 1024.0), static_cast<double>(writer->StoredBytes()) / (1024.0 * 1024.0), directory.string().c_str());
    writer.reset();
    endGpuStores();
    state = State::Done;
}

std::string FrameRecorder::header() const {
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    std::string text = "{\"magic\":\"aps5-frame-capture 1\"";
    text += ",\"commit\":" + jsonString(APS5_TRACE_COMMIT);
    text += std::string(",\"dirty\":") + (APS5_TRACE_DIRTY < 0 ? "null" : APS5_TRACE_DIRTY != 0 ? "true" : "false");
    text += ",\"arena_base\":" + std::to_string(arenaBase) + ",\"arena_bytes\":" + std::to_string(arenaBytes) + ",\"gpu_write_access\":1";
    text += ",\"start_boundary\":" + std::to_string(startBoundary) + ",\"in_flight_at_start\":" + std::to_string(inFlightAtStart) + ",\"frames\":" + std::to_string(recordedFrames);
    text += ",\"calls\":" + std::to_string(recordedCalls) + ",\"prologue_calls\":" + std::to_string(prologue.size());
    text += ",\"ranges\":" + std::to_string(ranges.size()) + ",\"late_ranges\":" + std::to_string(lateRanges) + ",\"snapshot_bytes\":" + std::to_string(snapshotBytes) + ",\"unreadable_bytes\":" + std::to_string(unreadableBytes) + ",\"host_only_sample_bytes\":" + std::to_string(hostOnlySampleBytes);
    text += ",\"depth_planes\":" + std::to_string(depthPlanes) + ",\"depth_plane_bytes\":" + std::to_string(depthPlaneBytes) + ",\"depth_plane_group\":" + std::to_string(depthPlaneGroup) + ",\"depth_planes_left\":" + std::to_string(depthPlanesLeft);
    text += ",\"memory_groups\":" + std::to_string(deltaGroups) + ",\"delta_bytes\":" + std::to_string(deltaBytes) + ",\"gpu_store_bytes\":" + std::to_string(gpuStoreBytes) + ",\"shared_delta_bytes\":" + std::to_string(writer->SharedBytes());
    text += ",\"capture_seconds\":" + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count());
    text += ",\"guest_clock_us\":[";
    bool first = true;
    for (const auto time : guestClock) {
        text += (first ? "" : ",") + std::to_string(time);
        first = false;
    }
    text += "],\"env\":{";
    first = true;
    for (const auto& [name, value] : captureEnvironment()) {
        text += (first ? "" : ",") + jsonString(name) + ":" + jsonString(value);
        first = false;
    }
    text += "},\"warnings\":[";
    first = true;
    for (const auto& warning : warnings) {
        text += (first ? "" : ",") + jsonString(warning);
        first = false;
    }
    if (const auto left = releasesLeftToNextCall.load(std::memory_order_relaxed); left != 0) {
        text += (first ? "" : ",") + jsonString(std::to_string(left) + " REWIND releases came while the recorder was in use and their stores were deferred");
        first = false;
    }
    if (hostOnlySampleBytes != 0) text += (first ? "" : ",") + jsonString(std::to_string(hostOnlySampleBytes) + " bytes under multisampled targets whose samples are only on the host are zero in the capture, so replay starts those targets without their earlier contents");
    if (depthPlanesLeft != 0) text += (first && hostOnlySampleBytes == 0 ? "" : ",") + jsonString(std::to_string(depthPlanesLeft) + " depth or stencil planes that are only in the host's images are not in the capture, so replay starts them without their earlier contents");
    return text + "]}\n";
}

std::vector<FrameRecorder::Range> FrameRecorder::committedRanges() {
#ifdef _WIN32
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    if (size == 0) throw std::runtime_error("frame capture: the guest arena is not reserved");
    std::vector<Range> result;
    for (const auto& allocation : GuestAllocations::GuestAllocationsAcquireAll_nid_postfix()) {
        if (!allocation->readable && !allocation->gpu) continue;
        const auto first = allocation->address;
        const auto end = first + allocation->bytes;
        const auto firstRange = result.size();
        const bool host = first < base || end > base + size;
        const auto access = (allocation->readable ? FrameRangeAccess::Readable : 0u) | (allocation->writable ? FrameRangeAccess::Writable : 0u) | (allocation->gpu ? FrameRangeAccess::Gpu : 0u) | (allocation->gpuWritable ? FrameRangeAccess::GpuWritable : 0u);
        for (auto address = first; address < end;) {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQuery(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)), &info, sizeof(info)) == 0) throw std::runtime_error("frame capture: VirtualQuery failed inside the guest arena");
            const auto regionEnd = std::min<std::uint64_t>(end, reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize);
            if (info.State == MEM_COMMIT) {
                const auto add = [&](std::uint64_t begin, std::uint64_t rangeEnd, bool readable, std::uint32_t protection, bool trapped) {
                    if (begin >= rangeEnd) return;
                    Range range;
                    range.address = begin;
                    range.bytes = rangeEnd - begin;
                    range.protection = protection;
                    range.access = access;
                    range.readable = readable;
                    range.trapped = trapped;
                    if (host) range.kind = FrameRangeKind::Host;
                    else if (info.Type == MEM_PRIVATE) range.kind = GuestMemory::Watched(range.address, static_cast<std::size_t>(range.bytes)) ? FrameRangeKind::Watched : FrameRangeKind::Unwatched;
                    else range.kind = FrameRangeKind::Section;
                    auto& last = result.empty() ? range : result.back();
                    if (result.size() > firstRange && last.address + last.bytes == range.address && last.kind == range.kind && last.protection == range.protection && last.readable == range.readable && last.trapped == range.trapped && last.access == range.access) last.bytes += range.bytes;
                    else result.push_back(range);
                };
                const auto page = info.Protect & 0xffu;
                const bool readable = (info.Protect & PAGE_GUARD) == 0 && (page == PAGE_READONLY || page == PAGE_READWRITE || page == PAGE_WRITECOPY || page == PAGE_EXECUTE_READ || page == PAGE_EXECUTE_READWRITE || page == PAGE_EXECUTE_WRITECOPY);
                std::vector<std::pair<std::uintptr_t, std::uintptr_t>> trapped;
                if (page == PAGE_NOACCESS) {
                    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), static_cast<std::size_t>(regionEnd - address), [](void* context, std::uintptr_t begin, std::uintptr_t trapEnd) {
                        static_cast<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>*>(context)->emplace_back(begin, trapEnd);
                    }, &trapped);
                }
                auto next = address;
                for (const auto& [begin, trapEnd] : trapped) {
                    const auto trapFirst = std::max<std::uint64_t>(begin, address);
                    const auto trapLast = std::min<std::uint64_t>(trapEnd, regionEnd);
                    add(next, trapFirst, readable, info.Protect, false);
                    add(trapFirst, trapLast, true, allocation->writable ? PAGE_READWRITE : PAGE_READONLY, true);
                    next = std::max(next, trapLast);
                }
                add(next, regionEnd, readable, info.Protect, false);
            }
            address = regionEnd;
        }
    }
    return result;
#elif defined(__linux__) || defined(__APPLE__)
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    if (size == 0) throw std::runtime_error("frame capture: the guest arena is not reserved");
    std::vector<Range> result;
    for (const auto& allocation : GuestAllocations::GuestAllocationsAcquireAll_nid_postfix()) {
        if (!allocation->readable && !allocation->gpu) continue;
        const auto first = allocation->address;
        const auto end = first + allocation->bytes;
        const auto firstRange = result.size();
        const bool host = first < base || end > base + size;
        const auto access = (allocation->readable ? FrameRangeAccess::Readable : 0u) | (allocation->writable ? FrameRangeAccess::Writable : 0u) | (allocation->gpu ? FrameRangeAccess::Gpu : 0u) | (allocation->gpuWritable ? FrameRangeAccess::GpuWritable : 0u);
        HostMapping::Walk(first, end, "frame capture", [&](const HostMapping::Mapping& mapping) {
            const auto add = [&](std::uint64_t address, std::uint64_t regionEnd, bool readable, std::uint32_t protection, bool trapped) {
                if (address >= regionEnd) return;
                Range range;
                range.address = address;
                range.bytes = regionEnd - address;
                range.protection = protection;
                range.access = access;
                range.readable = readable;
                range.trapped = trapped;
                if (host) range.kind = FrameRangeKind::Host;
                else if (GuestMemory::Watched(range.address, static_cast<std::size_t>(range.bytes))) range.kind = FrameRangeKind::Watched;
                else if (!mapping.shared && mapping.inode == 0) range.kind = FrameRangeKind::Unwatched;
                else range.kind = FrameRangeKind::Section;
                auto& last = result.empty() ? range : result.back();
                if (result.size() > firstRange && last.address + last.bytes == range.address && last.kind == range.kind && last.protection == range.protection && last.readable == range.readable && last.trapped == range.trapped && last.access == range.access) last.bytes += range.bytes;
                else result.push_back(range);
            };
            const auto address = std::max<std::uint64_t>(first, mapping.start);
            const auto regionEnd = std::min<std::uint64_t>(end, mapping.end);
            if (!mapping.readable && !mapping.writable && !mapping.executable) {
                std::vector<std::pair<std::uintptr_t, std::uintptr_t>> trapped;
                GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), static_cast<std::size_t>(regionEnd - address), [](void* context, std::uintptr_t begin, std::uintptr_t trapEnd) {
                    static_cast<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>*>(context)->emplace_back(begin, trapEnd);
                }, &trapped);
                for (const auto& [begin, trapEnd] : trapped) add(std::max<std::uint64_t>(begin, address), std::min<std::uint64_t>(trapEnd, regionEnd), true, allocation->writable ? 0x04u : 0x02u, true);
                return;
            }
            const auto backed = std::clamp(fileBackedEnd(mapping), address, regionEnd);
            add(address, backed, mapping.readable, windowsProtection(mapping), false);
            add(backed, regionEnd, false, windowsProtection(mapping), false);
        });
    }
    return result;
#else
    throw std::runtime_error("frame capture: guest memory capture is implemented on Windows, Linux and macOS only");
#endif
}

}
