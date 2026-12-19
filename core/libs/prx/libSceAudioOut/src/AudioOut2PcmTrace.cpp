#include "AudioOut2Internal.hpp"
#include "prx/libc/include/HostThread.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <utility>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace {

constexpr std::size_t MaxFileBytes = 1u << 20;
constexpr std::size_t MaxQueuedBytes = 64u << 10;

struct RestoreErrno {
    int saved = errno;
    ~RestoreErrno() { errno = saved; }
};

bool PinTraceModule() {
#ifdef _WIN32
    HMODULE module = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                              reinterpret_cast<LPCWSTR>(&AudioOut2DrainPcmTrace), &module) != 0;
#else
    Dl_info info{};
    return dladdr(reinterpret_cast<const void*>(&AudioOut2DrainPcmTrace), &info) != 0 &&
           dlopen(info.dli_fname, RTLD_NOW) != nullptr;
#endif
}

class PcmTraceSink {
public:
    explicit PcmTraceSink(const char* path) : path(path) {}

    void Start() {
        Libc::StartHostThread([this] { Run(); }).detach();
    }

    bool Halted() const noexcept {
        return halted.load(std::memory_order_acquire);
    }

    std::uint64_t Post(std::string_view text) noexcept {
        std::lock_guard lock(mutex);
        if (stopped || text.size() > MaxQueuedBytes - queuedBytes) return 0;
        try {
            queue.emplace_back(text);
        } catch (...) {
            return 0;
        }
        queuedBytes += text.size();
        ready.notify_one();
        return ++posted;
    }

    void Drain(std::uint64_t through) noexcept {
        if (through == 0) return;
        std::unique_lock lock(mutex);
        if (idle.wait_for(lock, std::chrono::milliseconds(100), [&] { return stopped || written >= through; })) return;
        latePending = std::max<std::uint64_t>(latePending, through - written);
        ready.notify_one();
    }

private:
    bool Open() {
        std::error_code error;
        const auto status = std::filesystem::status(path, error);
        if (error && error != std::errc::no_such_file_or_directory) return false;
        if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status)) return false;
#ifdef _WIN32
        descriptor = ::_wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
        struct _stat64 info{};
        if (descriptor < 0 || _fstat64(descriptor, &info) != 0 || (info.st_mode & _S_IFMT) != _S_IFREG) return false;
#else
        descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_NONBLOCK | O_CLOEXEC, 0666);
        struct stat info{};
        if (descriptor < 0 || fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode)) return false;
#endif
        fileBytes = static_cast<std::uintmax_t>(info.st_size);
        return fileBytes < MaxFileBytes;
    }

    bool WriteAll(std::string_view text) const {
        while (!text.empty()) {
#ifdef _WIN32
            const int count = ::_write(descriptor, text.data(), static_cast<unsigned int>(std::min<std::size_t>(text.size(), INT_MAX)));
#else
            const auto count = ::write(descriptor, text.data(), text.size());
#endif
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            text.remove_prefix(static_cast<std::size_t>(count));
        }
        return true;
    }

    void Close() noexcept {
        if (descriptor < 0) return;
#ifdef _WIN32
        ::_close(descriptor);
#else
        ::close(descriptor);
#endif
        descriptor = -1;
    }

    bool WriteRecord(std::string_view text) {
        if (descriptor < 0 && !Open()) return false;
        if (text.size() > MaxFileBytes - fileBytes) return false;
        if (!WriteAll(text)) return false;
        fileBytes += text.size();
        return true;
    }

    void Write() {
        for (;;) {
            std::string text;
            std::uint64_t late = 0;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [this] { return !queue.empty() || latePending != 0; });
                late = std::exchange(latePending, 0);
                if (!queue.empty()) {
                    text = std::move(queue.front());
                    queue.pop_front();
                    queuedBytes -= text.size();
                }
            }
            if (late != 0) std::fprintf(stderr, "[audioout2-pcm] a context was destroyed after waiting 100 ms with %llu trace records up to its last one not yet written, records of other contexts included; they are written after it\n", static_cast<unsigned long long>(late));
            if (text.empty()) continue;
            if (!WriteRecord(text)) return;
            {
                std::lock_guard lock(mutex);
                ++written;
            }
            idle.notify_all();
        }
    }

    void Run() noexcept {
        try {
            Write();
        } catch (...) {
        }
        Close();
        std::lock_guard lock(mutex);
        stopped = true;
        halted.store(true, std::memory_order_release);
        queue.clear();
        queuedBytes = 0;
        idle.notify_all();
    }

    std::filesystem::path path;
    int descriptor = -1;
    std::uintmax_t fileBytes = 0;
    std::mutex mutex;
    std::condition_variable ready;
    std::condition_variable idle;
    std::deque<std::string> queue;
    std::size_t queuedBytes = 0;
    std::uint64_t posted = 0;
    std::uint64_t written = 0;
    std::uint64_t latePending = 0;
    bool stopped = false;
    std::atomic<bool> halted{false};
};

PcmTraceSink* Sink() noexcept {
    static auto* const sink = []() noexcept -> PcmTraceSink* {
        const char* path = std::getenv("APS5_TRACE_AUDIOOUT2_PCM_FILE");
        if (path == nullptr || *path == '\0') return nullptr;
        try {
            auto created = std::make_unique<PcmTraceSink>(path);
            if (!PinTraceModule()) return nullptr;
            created->Start();
            return created.release();
        } catch (...) {
            return nullptr;
        }
    }();
    return sink;
}

}

void AudioOut2TracePcm(const char* stage, std::size_t handle, const AudioOut2Port& port, const void* data, std::uint32_t frames) noexcept {
    const RestoreErrno restore;
    auto* sink = Sink();
    if (sink == nullptr || sink->Halted()) return;
    const auto* samples = static_cast<const std::byte*>(data);
    const auto count = static_cast<std::size_t>(frames) * port.channels;
    double peak = 0.0;
    double squares = 0.0;
    std::size_t nonfinite = 0;
    for (std::size_t index = 0; index < count; ++index) {
        double sample = 0.0;
        if (port.int16) {
            std::int16_t value = 0;
            std::memcpy(&value, samples + index * sizeof(value), sizeof(value));
            sample = value / 32768.0;
        } else {
            float value = 0.0f;
            std::memcpy(&value, samples + index * sizeof(value), sizeof(value));
            sample = value;
        }
        if (!std::isfinite(sample)) {
            ++nonfinite;
            continue;
        }
        peak = std::max(peak, std::abs(sample));
        squares += sample * sample;
    }
    const auto finite = count - nonfinite;
    const double rms = finite == 0 ? 0.0 : std::sqrt(squares / static_cast<double>(finite));
    char text[256];
    const int size = std::snprintf(text, sizeof(text), "[audioout2-pcm] stage=%s port=%zu generation=%llu rate=%u channels=%u format=%s frames=%u peak=%g rms=%g nonfinite=%zu\n",
                                   stage, handle, static_cast<unsigned long long>(port.generation), port.samplingFreq, port.channels, port.int16 ? "s16" : "f32", frames, peak, rms, nonfinite);
    if (size <= 0 || static_cast<std::size_t>(size) >= sizeof(text)) return;
    const auto sequence = sink->Post({text, static_cast<std::size_t>(size)});
    if (sequence == 0 || port.context == nullptr) return;
    auto& through = port.context->pcmTraceThrough;
    for (auto seen = through.load(std::memory_order_relaxed); seen < sequence && !through.compare_exchange_weak(seen, sequence, std::memory_order_relaxed);) {
    }
}

void AudioOut2DrainPcmTrace(const AudioOut2Context& context) noexcept {
    const RestoreErrno restore;
    auto* sink = Sink();
    if (sink == nullptr) return;
    sink->Drain(context.pcmTraceThrough.load(std::memory_order_relaxed));
}
