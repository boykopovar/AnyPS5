#include "prx/libSceAgcDriver/State/include/Configuration.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/TraceRevision.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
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

bool collectsDeltas(const auto& range) {
    return range.kind == FrameRangeKind::Watched || range.kind == FrameRangeKind::Unwatched || gpuHostRange(range);
}

bool comparesPages(const auto& range) {
    return range.kind == FrameRangeKind::Unwatched || gpuHostRange(range);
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
            warnings.push_back(std::string("no reference frame for a display buffer: ") + failure.what());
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
        std::thread([finishing, error] {
            finishAfterFailure(error);
            {
                std::lock_guard lock(finishing->mutex);
                finishing->finished = true;
            }
            finishing->done.notify_all();
        }).detach();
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
        if (state != State::Recording) return;
        for (const auto block : blocks) spans.push_back({block, FrameCaptureWriter::BlockBytes, blockSince(block)});
        std::vector<std::uint64_t> changed;
        std::array<std::byte, HostPageBytes> sample;
        for (const auto page : hostPages) {
            const auto* source = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(page));
            if (!read(source, sample.data(), sample.size())) {
                if (state != State::Recording) return;
                continue;
            }
            const auto known = hostPageHashes.find(page);
            if (known == hostPageHashes.end() || known->second != contentHash(sample)) changed.push_back(page);
        }
        writeDelta(spans, changed);
        for (const auto& span : spans) shaderMarks[span.address] = span.since;
        return;
    }
    if (releasing && !settle(releasing)) return;
    auto added = newRanges();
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

void FrameRecorder::writeRange(Range& range) {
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
                    const bool compared = comparesPages(stored);
                    stored.access |= range.access;
                    if (!compared && comparesPages(stored)) added.push_back(entry->second.index);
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

void FrameRecorder::writeDelta(std::span<Span> spans, std::span<const std::uint64_t> hostPages, std::span<const std::size_t> added, std::optional<std::uint32_t> releasing) {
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
            span.since = GuestMemory::CollectWrittenBlocks(span.address, static_cast<std::size_t>(span.bytes), span.since, written);
            blocks.insert(blocks.end(), written.begin(), written.end());
            GuestMemory::ChangedComparedPages(span.address, static_cast<std::size_t>(span.bytes), written);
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
    if ((!blocks.empty() || !deferred.empty() || !hostPages.empty()) && !settle(releasing)) return;
    auto& driver = DriverDetail::Driver::Get();
    const auto [accepted, completed] = progress();
    std::vector<std::uint64_t> parked;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> releaseControls;
    for (const auto& wait : driver.AwaitedWaits()) {
        parked.push_back(wait.address);
        if (releasing && wait.bytes == 0) releaseControls.emplace_back(wait.address, static_cast<std::uint32_t>(Pm4::LoadLabel(wait.address, sizeof(std::uint32_t))));
    }
    std::ranges::sort(parked);
    if (releasing) collectBlocks();
    for (const auto& edge : deferred) compareEdge(edge, true);
    std::ranges::sort(blocks);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& [begin, end] : blocks) {
        if (!merged.empty() && merged.back().second >= begin) merged.back().second = std::max(merged.back().second, end);
        else merged.emplace_back(begin, end);
    }
    const auto controlsMatch = [&](std::uint64_t address, std::span<const std::byte> bytes) {
        for (const auto& [control, sampled] : releaseControls) {
            if (control < address || control - address >= bytes.size() || sizeof(sampled) > bytes.size() - (control - address)) continue;
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + (control - address), sizeof(value));
            if (value != sampled) {
                stop("stopped: a REWIND control changed while recording its release delta");
                return false;
            }
        }
        return true;
    };
    const auto group = deltaGroups + 1;
    bool any = false;
    std::vector<std::byte> bytes;
    for (const auto index : added) {
        auto& range = ranges[index];
        settleTrapped(range);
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
            if (comparesPages(range)) seedComparedBytes(range.address + at, bytes);
            const bool zero = std::all_of(bytes.begin(), bytes.end(), [](std::byte value) { return value == std::byte{0}; });
            if (!zero || collected) {
                updateCapturedBytes(range.address + at, bytes);
                writer->WriteDelta(group, completed, range.address + at, bytes);
                deltaBytes += bytes.size();
                any = true;
            }
            at += bytes.size();
        }
    }
    for (const auto page : hostPages) {
        bytes.resize(HostPageBytes);
        if (!readShaderBytes(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(page)), bytes.data(), bytes.size())) continue;
        const auto hash = contentHash(bytes);
        const auto known = hostPageHashes.find(page);
        if (known != hostPageHashes.end() && known->second == hash) continue;
        updateCapturedBytes(page, bytes);
        hostPageHashes[page] = hash;
        writer->WriteDelta(group, completed, page, bytes);
        deltaBytes += bytes.size();
        any = true;
    }
    for (const auto& [begin, end] : merged) {
        bytes.resize(static_cast<std::size_t>(end - begin));
        readGuest(begin, bytes);
        if (!controlsMatch(begin, bytes)) return;
        updateCapturedBytes(begin, bytes);
        writer->WriteDelta(group, completed, begin, bytes);
        deltaBytes += bytes.size();
        any = true;
    }
    if (!any) return;
    deltaGroups = group;
    auto call = make(FrameCallKind::Memory);
    call.ordinal = ++ordinal;
    call.accepted = accepted;
    call.completed = completed;
    call.values = {group, parked.size()};
    call.values.insert(call.values.end(), parked.begin(), parked.end());
    writer->WriteCall(call);
}

void FrameRecorder::settleTrapped(Range& range) {
    if (!range.trapped) return;
    GuestMemory::FlushGpuWrites(range.address, static_cast<std::size_t>(range.bytes));
    range.readable = GuestMemory::Accessible(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(range.address)), static_cast<std::size_t>(range.bytes));
}

void FrameRecorder::seedComparedBytes(std::uint64_t address, std::span<const std::byte> bytes) {
    GuestMemory::SeedComparedPages(address, bytes);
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
        if (comparesPages(range)) seedComparedBytes(range.address + at, bytes);
        snapshotBytes += writer->WriteSnapshot(range.address + at, bytes);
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
    warnings.push_back(reason);
    std::fprintf(stderr, "[frame-capture] %s\n", reason);
    try {
        writer->Finish(header());
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "[frame-capture] %s\n", failure.what());
    }
    writer.reset();
    state = State::Done;
}

void FrameRecorder::SetSettlementWaitObserverForTest(std::function<void()> observer) {
    settlementWaitObserver = std::move(observer);
}

void FrameRecorder::SetStartIdleWaitForTest(std::function<bool()> wait) {
    startIdleWaitForTest = std::move(wait);
}

void FrameRecorder::SetBeforeSnapshotValidationForTest(std::function<void()> action, std::function<void()> before) {
    beforeSnapshotValidationForTest = std::move(action);
    beforeSnapshotForTest = std::move(before);
}

void FrameRecorder::SetSnapshotReadForTest(std::function<void(std::uint64_t, std::span<std::byte>)> action) {
    snapshotReadForTest = std::move(action);
}

void FrameRecorder::SetAdmissionWaitForTest(std::function<void()> wait) {
    admissionWaitForTest = std::move(wait);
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
        GuestMemory::SetOwnStoreCompare(false);
        GuestMemory::SetLeftWatchCompare(false);
        ranges.clear();
        finishedBeforeStart.clear();
        inFlightAtStart = snapshotBytes = unreadableBytes = hostOnlySampleBytes = 0;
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
    writer = std::make_unique<FrameCaptureWriter>(directory, 1, parked.empty() ? 2u : FrameCaptureWriter::CallsVersionResumed, busy);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    for (auto& range : ranges) {
        if (collectsDeltas(range)) range.since = GuestMemory::CollectWrittenBlocks(range.address, static_cast<std::size_t>(range.bytes), std::numeric_limits<std::uint64_t>::max(), written);
    }
    startGeneration = GuestMemory::TrackerGeneration();
    struct SnapshotCommandRange {
        DriverDetail::CaptureCommandRange expected;
        std::uint64_t read = 0;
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
            const auto next = range.expected.address + range.read;
            const auto end = std::min(address + bytes.size(), range.expected.address + range.expected.bytes);
            if (next < address || next >= end) continue;
            const auto piece = bytes.subspan(next - address, end - next);
            range.hash = DriverDetail::CaptureCommandRange::Hash(piece, range.hash);
            range.read += piece.size();
        }
    };
    if (busy && beforeSnapshotForTest) beforeSnapshotForTest();
    for (auto& range : ranges) {
        settleTrapped(range);
        snapshot(range, inspect);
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
    if (busy) {
        if (beforeSnapshotValidationForTest) beforeSnapshotValidationForTest();
        std::vector<DriverDetail::ParkedSubmission> still;
        std::string refusal;
        const bool resumable = driver.ParkedSubmissions(still, finished, refusal);
        const bool commandsMatch = std::ranges::all_of(checked, [](const auto& range) {
            return range.read == range.expected.bytes && range.hash == range.expected.hash;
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
    writer->Publish();
    rollback.published = true;
    prologueHostPages.clear();
    state = State::Recording;
    recordedFrames = 0;
    std::fprintf(stderr, "[frame-capture] started at frame boundary %llu: %zu ranges, %.1f MiB snapshot in %.1f s, %zu submissions in flight resumed at their waits\n", static_cast<unsigned long long>(boundaries),
                 ranges.size(), static_cast<double>(snapshotBytes) / (1024.0 * 1024.0), std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count(), parked.size());
}

void FrameRecorder::finish() {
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
    std::fprintf(stderr, "[frame-capture] %llu frames, %llu calls, %llu memory deltas (%.1f MiB), %.1f MiB raw, %.1f MiB stored in %s\n", static_cast<unsigned long long>(recordedFrames),
                 static_cast<unsigned long long>(recordedCalls), static_cast<unsigned long long>(deltaGroups), static_cast<double>(deltaBytes) / (1024.0 * 1024.0),
                 static_cast<double>(writer->RawBytes()) / (1024.0 * 1024.0), static_cast<double>(writer->StoredBytes()) / (1024.0 * 1024.0), directory.string().c_str());
    writer.reset();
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
    text += ",\"memory_groups\":" + std::to_string(deltaGroups) + ",\"delta_bytes\":" + std::to_string(deltaBytes);
    text += ",\"capture_seconds\":" + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count());
    text += ",\"env\":{";
    bool first = true;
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
                Range range;
                range.address = address;
                range.bytes = regionEnd - address;
                range.protection = info.Protect;
                range.access = access;
                const auto page = info.Protect & 0xffu;
                range.readable = (info.Protect & PAGE_GUARD) == 0 && (page == PAGE_READONLY || page == PAGE_READWRITE || page == PAGE_WRITECOPY || page == PAGE_EXECUTE_READ || page == PAGE_EXECUTE_READWRITE || page == PAGE_EXECUTE_WRITECOPY);
                if (host) range.kind = FrameRangeKind::Host;
                else if (info.Type == MEM_PRIVATE) range.kind = GuestMemory::Watched(range.address, static_cast<std::size_t>(range.bytes)) ? FrameRangeKind::Watched : FrameRangeKind::Unwatched;
                else range.kind = FrameRangeKind::Section;
                auto& last = result.empty() ? range : result.back();
                if (result.size() > firstRange && last.address + last.bytes == range.address && last.kind == range.kind && last.protection == range.protection && last.readable == range.readable && last.access == range.access) last.bytes += range.bytes;
                else result.push_back(range);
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
