#include "prx/libc/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include "prx/libc/include/General.hpp"
#include "BacktraceInternal.hpp"

#if defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#include <execinfo.h>
#elif defined(_WIN32)
#include <windows.h>
#include "prx/libc/include/exceptions/Unwind.hpp"
extern "C" {

std::string BacktraceModulePath_nid_no_patch(HMODULE handle, std::size_t initialCapacity) {
    std::wstring module;
    std::size_t capacity = initialCapacity == 0 ? 1 : initialCapacity;
    while (true) {
        module.resize(capacity);
        SetLastError(ERROR_SUCCESS);
        const DWORD length = GetModuleFileNameW(handle, module.data(), static_cast<DWORD>(module.size()));
        if (length == 0) return {};
        if (length < capacity && GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            const int bytes = WideCharToMultiByte(CP_UTF8, 0, module.data(), static_cast<int>(length), nullptr, 0, nullptr, nullptr);
            if (bytes == 0) return {};
            std::string utf8(bytes, '\0');
            if (!WideCharToMultiByte(CP_UTF8, 0, module.data(), static_cast<int>(length), utf8.data(), bytes, nullptr, nullptr)) return {};
            return utf8;
        }
        if (capacity >= 32768) return {};
        capacity *= 2;
    }
}
}
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace {

constexpr int MaxFrames = 256;
constexpr std::size_t NameOffset = 0x10;
constexpr char GuestSuffix[] = ".guest.prx";

struct FrameRecord {
    FrameRecord* next;
    std::uint32_t offset;
    std::uint32_t reserved;
};
static_assert(sizeof(FrameRecord) == NameOffset);

[[gnu::noinline]] std::vector<LibcBacktrace::Frame> CaptureFramesImpl(int limit, const void* caller) {
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    void* addresses[MaxFrames];
#if defined(__linux__) || defined(__APPLE__)
    const int captured = backtrace(addresses, MaxFrames);
#elif defined(_WIN32)
    struct TraceState {
        void** addrs;
        int max;
        int count;
    };
    static const auto traceCallback = [](_Unwind_Context* ctx, void* arg) APS5_VABI -> _Unwind_Reason_Code {
        auto* s = static_cast<TraceState*>(arg);
        if (s->count < s->max) {
            s->addrs[s->count++] = reinterpret_cast<void*>(_Unwind_GetIP_nid_postfix(ctx));
        }
        return (s->count >= s->max) ? _URC_NORMAL_STOP : _URC_NO_REASON;
    };
    TraceState state{addresses, MaxFrames, 0};
    _Unwind_Backtrace_nid_postfix(traceCallback, &state);

    const int captured = state.count;
#endif
    std::vector<LibcBacktrace::Frame> frames;
    int first = 2;
    for (int index = 0; index < captured; ++index) {
        if (addresses[index] != caller) continue;
        first = index;
        break;
    }
    for (int index = first; index < captured && (limit < 0 || static_cast<int>(frames.size()) < limit); ++index) {
#if defined(__linux__) || defined(__APPLE__)
        Dl_info info{};
        if (dladdr(addresses[index], &info) == 0 || info.dli_fbase == nullptr || info.dli_fname == nullptr) continue;
        const auto offset = reinterpret_cast<std::uintptr_t>(addresses[index]) - reinterpret_cast<std::uintptr_t>(info.dli_fbase);
        if (offset > UINT32_MAX) continue;
        std::string module = info.dli_fname;
#elif defined(_WIN32)
        HMODULE handle = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                static_cast<LPCSTR>(addresses[index]), &handle) || handle == nullptr) {
            continue;
        }
        const auto offset = reinterpret_cast<std::uintptr_t>(addresses[index]) - reinterpret_cast<std::uintptr_t>(handle);
        if (offset > UINT32_MAX) continue;
        std::string module = BacktraceModulePath_nid_no_patch(handle, MAX_PATH);
        if (module.empty()) continue;
#endif
        if (const auto slash = module.find_last_of("/\\"); slash != std::string::npos) module.erase(0, slash + 1);
        frames.push_back({static_cast<std::uint32_t>(offset), std::move(module)});
    }
    return frames;
#else
    std::vector<LibcBacktrace::Frame> frames;
    const int required = emscripten_get_callstack(EM_LOG_C_STACK, nullptr, 0);
    std::vector<char> trace(static_cast<std::size_t>(required > 0 ? required : 0) + 1024);
    int written = emscripten_get_callstack(EM_LOG_C_STACK, trace.data(), static_cast<int>(trace.size()));
    if (written < 0) written = 0;
    if (written > static_cast<int>(trace.size()) - 1) written = static_cast<int>(trace.size()) - 1;
    int entry = 0;
    int start = 0;
    while (start < written && (limit < 0 || static_cast<int>(frames.size()) < limit)) {
        int end = start;
        while (end < written && trace[end] != '\n') ++end;
        ++entry;
        if (entry > 2 && end < written && trace[end] == '\n') {
            int cursor = start;
            while (cursor + 1 < end && !(trace[cursor] == '0' && trace[cursor + 1] == 'x')) ++cursor;
            if (cursor + 1 < end) {
                cursor += 2;
                std::uint64_t value = 0;
                bool digits = false;
                while (cursor < end) {
                    const char digit = trace[cursor];
                    std::uint64_t nibble = 0;
                    if (digit >= '0' && digit <= '9') nibble = static_cast<std::uint64_t>(digit - '0');
                    else if (digit >= 'a' && digit <= 'f') nibble = static_cast<std::uint64_t>(digit - 'a' + 10);
                    else if (digit >= 'A' && digit <= 'F') nibble = static_cast<std::uint64_t>(digit - 'A' + 10);
                    else break;
                    value = value * 16 + nibble;
                    digits = true;
                    ++cursor;
                }
                if (digits && value <= UINT32_MAX) frames.push_back({static_cast<std::uint32_t>(value), {}});
            }
        }
        start = end + 1;
    }
    return frames;
#endif
}

std::string OutputModule(const LibcBacktrace::Frame& frame) {
    std::string module = frame.module;
    if (module.size() > sizeof(GuestSuffix) - 1 && module.compare(module.size() - (sizeof(GuestSuffix) - 1), std::string::npos, GuestSuffix) == 0)
        module.resize(module.size() - (sizeof(GuestSuffix) - 1));
    return module;
}

std::size_t RecordSize(const LibcBacktrace::Frame& frame) {
    return (NameOffset + OutputModule(frame).size() + 1 + 7) & ~std::size_t{7};
}

void WriteBacktraceOutput(void* destination, const void* source, std::size_t bytes, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument(std::string(function) + ": unwritable output");
}

void WriteAtomicOutputs(
    int* count,
    int countValue,
    void* secondDestination,
    const void* secondSource,
    std::size_t secondBytes,
    const char* function
) {
    int originalCount = 0;
    const bool hadCount = GuestCopyIn_nid_no_patch(&originalCount, count, sizeof(originalCount));
    WriteBacktraceOutput(count, &countValue, sizeof(countValue), function);
    if (secondBytes != 0 && !GuestCopyOut_nid_no_patch(secondDestination, secondSource, secondBytes)) {
        if (hadCount) GuestCopyOut_nid_no_patch(count, &originalCount, sizeof(originalCount));
        throw std::invalid_argument(std::string(function) + ": unwritable output");
    }
}

}  // namespace

namespace LibcBacktrace {
std::vector<Frame> CaptureFrames(int limit, const void* caller) {
    return CaptureFramesImpl(limit, caller);
}
}

extern "C" {

int APS5_VABI sceLibcBacktraceGetBufferSize_nid_postfix(int limit, int* count, std::size_t* size) {
    if (count == nullptr || size == nullptr) return 1;
    const auto frames = LibcBacktrace::CaptureFrames(limit, __builtin_return_address(0));
    std::size_t total = 0;
    for (const auto& frame : frames) total += RecordSize(frame);
    const int frameCount = static_cast<int>(frames.size());
    WriteAtomicOutputs(count, frameCount, size, &total, sizeof(total), __func__);
    return 0;
}

int APS5_VABI sceLibcBacktraceSelf_nid_postfix(int limit, void* buffer, std::size_t size, int* count) {
    if (buffer == nullptr || count == nullptr) return 1;
    const auto frames = LibcBacktrace::CaptureFrames(limit, __builtin_return_address(0));
    const auto base = reinterpret_cast<std::uintptr_t>(buffer);
    std::size_t used = 0;
    bool hasPrevious = false;
    std::size_t previousOffset = 0;
    int written = 0;
    std::vector<unsigned char> staged;
    for (const auto& frame : frames) {
        const auto module = OutputModule(frame);
        const auto bytes = RecordSize(frame);
        if (bytes > size - used) break;
        if (used > UINTPTR_MAX - base || bytes > UINTPTR_MAX - base - used)
            throw std::invalid_argument("sceLibcBacktraceSelf: output range wraps");
        auto* record = reinterpret_cast<FrameRecord*>(base + used);
        const FrameRecord value{nullptr, frame.offset, 0};
        staged.resize(used + bytes, 0);
        std::memcpy(staged.data() + used, &value, sizeof(value));
        if (!module.empty())
            std::memcpy(staged.data() + used + NameOffset, module.data(), module.size());
        if (hasPrevious) std::memcpy(staged.data() + previousOffset, &record, sizeof(record));
        hasPrevious = true;
        previousOffset = used;
        used += bytes;
        ++written;
    }
    WriteAtomicOutputs(count, written, buffer, staged.data(), staged.size(), __func__);
    return 0;
}

}
