#include "prx/libSceHmd2/include/Api.hpp"
#include "prx/libSceHmd2/Hmd2.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t InvalidHandle = static_cast<std::int32_t>(0x8a720003);
constexpr std::int32_t ParameterNull = static_cast<std::int32_t>(0x8a720008);
constexpr std::int32_t ParameterInvalid = static_cast<std::int32_t>(0x8a720009);

constexpr std::uint8_t Sentinel = 0x5a;
constexpr std::size_t ProbeSize = 16 * 1024;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

struct Probe {
    unsigned char* bytes;
    Probe() : bytes(new unsigned char[ProbeSize]) {
        for (std::size_t index = 0; index < ProbeSize; ++index) bytes[index] = Sentinel;
    }
    ~Probe() { delete[] bytes; }
    bool Untouched() const { return UntouchedFrom(0); }
    bool UntouchedFrom(std::size_t offset) const {
        for (std::size_t index = offset; index < ProbeSize; ++index) {
            if (bytes[index] != Sentinel) return false;
        }
        return true;
    }
};

struct ReadOnlyPage {
    ReadOnlyPage(const void* initial, std::size_t size) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size_ = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        page_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(page_ != nullptr, "read-only page allocation");
        std::memcpy(page_, initial, size);
        DWORD previous = 0;
        Require(VirtualProtect(page_, size_, PAGE_READONLY, &previous) != 0, "read-only page protection");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        size_ = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        page_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page_ != MAP_FAILED, "read-only page mapping");
        std::memcpy(page_, initial, size);
        Require(mprotect(page_, size_, PROT_READ) == 0, "read-only page protection");
#endif
    }
    ~ReadOnlyPage() {
        if (!page_) return;
#ifdef _WIN32
        VirtualFree(page_, 0, MEM_RELEASE);
#else
        munmap(page_, size_);
#endif
    }
    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
    template<typename T> T* As() const { return static_cast<T*>(page_); }
    bool SentinelFrom(std::size_t offset, std::size_t end) const {
        const auto* bytes = static_cast<const unsigned char*>(page_);
        for (std::size_t index = offset; index < end; ++index) {
            if (bytes[index] != Sentinel) return false;
        }
        return true;
    }

private:
    void* page_ = nullptr;
    std::size_t size_ = 0;
};

}

int main() {
    Probe first;
    Probe second;
    Require(sceHmd2GazeObjectSelectionQueryMemory(nullptr, nullptr) == ParameterNull, "query memory with null arguments");
    Require(sceHmd2GazeObjectSelectionQueryMemory(nullptr, reinterpret_cast<Hmd2::GazeObjectSelectionMemoryInfo*>(second.bytes)) == ParameterNull,
            "query memory with a null parameter");
    Require(second.Untouched(), "query memory left the output buffer untouched with a null parameter");
    Require(sceHmd2GazeObjectSelectionQueryMemory(reinterpret_cast<const Hmd2::GazeObjectSelectionMemoryParameter*>(first.bytes), nullptr) == ParameterNull,
            "query memory with a null info");
    Require(first.Untouched(), "query memory left the parameter buffer untouched with a null info");
    Require(sceHmd2GazeObjectSelectionQueryMemory(reinterpret_cast<const Hmd2::GazeObjectSelectionMemoryParameter*>(first.bytes),
                                                  reinterpret_cast<Hmd2::GazeObjectSelectionMemoryInfo*>(second.bytes)) == ParameterInvalid,
            "query memory before initialization with present arguments");
    Require(first.Untouched() && second.Untouched(), "query memory wrote nothing before initialization");

    Require(sceHmd2GazeObjectSelectionGetSelectedObject(nullptr, nullptr) == ParameterNull, "get selected object with null arguments");
    Require(sceHmd2GazeObjectSelectionGetSelectedObject(nullptr, reinterpret_cast<Hmd2::GazeObjectSelectionResult*>(second.bytes)) == ParameterNull,
            "get selected object with a null parameter");
    Require(sceHmd2GazeObjectSelectionGetSelectedObject(reinterpret_cast<const Hmd2::GazeObjectSelectionParameter*>(first.bytes), nullptr) == ParameterNull,
            "get selected object with a null result");
    Require(sceHmd2GazeObjectSelectionGetSelectedObject(reinterpret_cast<const Hmd2::GazeObjectSelectionParameter*>(first.bytes),
                                                        reinterpret_cast<Hmd2::GazeObjectSelectionResult*>(second.bytes)) == ParameterInvalid,
            "get selected object before initialization with present arguments");
    Require(first.Untouched() && second.Untouched(), "get selected object wrote nothing before initialization");

    Require(sceHmd2GazeGetCalibrationDataMaxSize(0, nullptr) == ParameterNull, "calibration data max size with a null output");
    Require(sceHmd2GazeGetCalibrationDataMaxSize(0, reinterpret_cast<std::uint32_t*>(first.bytes)) == ParameterInvalid,
            "calibration data max size before initialization with a present output");
    Require(first.Untouched(), "calibration data max size wrote nothing before initialization");

    Require(sceHmd2GazeInsertRawDataWithHandle(0, nullptr) == ParameterNull, "insert raw data with a null buffer");
    Require(sceHmd2GazeInsertRawDataWithHandle(0, reinterpret_cast<Hmd2::GazeRawData*>(first.bytes)) == InvalidHandle,
            "insert raw data before initialization with a present buffer");
    Require(first.Untouched(), "insert raw data wrote nothing before initialization");

    Probe gazeResult;
    const std::uint32_t gazeResultSize = 0x38;
    std::memcpy(gazeResult.bytes, &gazeResultSize, sizeof(gazeResultSize));
    Require(sceHmd2GazeGetResult(reinterpret_cast<const Hmd2::GazeResultParameter*>(0x10),
                                 reinterpret_cast<Hmd2::GazeResult*>(gazeResult.bytes)) == ParameterNull,
            "gaze get result with an unreadable parameter");
    std::uint32_t keptSize = 0;
    std::memcpy(&keptSize, gazeResult.bytes, sizeof(keptSize));
    Require(keptSize == gazeResultSize && gazeResult.UntouchedFrom(sizeof(keptSize)),
            "gaze get result wrote nothing for an unreadable parameter");

    Probe gazeParam;
    const Hmd2::GazeResultParameter readableParam{sizeof(Hmd2::GazeResultParameter), 0x12345678, {}};
    std::memcpy(gazeParam.bytes, &readableParam, sizeof(readableParam));
    Require(sceHmd2GazeGetResult(reinterpret_cast<const Hmd2::GazeResultParameter*>(gazeParam.bytes),
                                 reinterpret_cast<Hmd2::GazeResult*>(0x10)) == ParameterNull,
            "gaze get result with an unreadable result");

    Probe foveatedResult;
    const std::uint32_t foveatedResultSize = 0x18;
    std::memcpy(foveatedResult.bytes, &foveatedResultSize, sizeof(foveatedResultSize));
    Require(sceHmd2GazeGetResultForFoveatedRendering(reinterpret_cast<const Hmd2::GazeResultParameter*>(0x10),
                                                     reinterpret_cast<Hmd2::FoveatedRenderingResult*>(foveatedResult.bytes)) == ParameterNull,
            "foveated gaze get result with an unreadable parameter");
    keptSize = 0;
    std::memcpy(&keptSize, foveatedResult.bytes, sizeof(keptSize));
    Require(keptSize == foveatedResultSize && foveatedResult.UntouchedFrom(sizeof(keptSize)),
            "foveated gaze get result wrote nothing for an unreadable parameter");

    Require(sceHmd2GazeGetResultForFoveatedRendering(reinterpret_cast<const Hmd2::GazeResultParameter*>(gazeParam.bytes),
                                                     reinterpret_cast<Hmd2::FoveatedRenderingResult*>(0x10)) == ParameterNull,
            "foveated gaze get result with an unreadable result");

    const Hmd2::GazeResultParameter mappedParam{sizeof(Hmd2::GazeResultParameter), 0x0e010000, {}};

    unsigned char gazeImage[0x38];
    std::memset(gazeImage, Sentinel, sizeof(gazeImage));
    std::memcpy(gazeImage, &gazeResultSize, sizeof(gazeResultSize));
    ReadOnlyPage unwritableGaze(gazeImage, sizeof(gazeImage));
    Require(sceHmd2GazeGetResult(&mappedParam, reinterpret_cast<Hmd2::GazeResult*>(unwritableGaze.As<unsigned char>())) == ParameterNull,
            "gaze get result with an unwritable result");
    keptSize = 0;
    std::memcpy(&keptSize, unwritableGaze.As<unsigned char>(), sizeof(keptSize));
    Require(keptSize == gazeResultSize && unwritableGaze.SentinelFrom(sizeof(keptSize), sizeof(gazeImage)),
            "gaze get result wrote nothing into an unwritable result");

    unsigned char foveatedImage[0x18];
    std::memset(foveatedImage, Sentinel, sizeof(foveatedImage));
    std::memcpy(foveatedImage, &foveatedResultSize, sizeof(foveatedResultSize));
    ReadOnlyPage unwritableFoveated(foveatedImage, sizeof(foveatedImage));
    Require(sceHmd2GazeGetResultForFoveatedRendering(&mappedParam, reinterpret_cast<Hmd2::FoveatedRenderingResult*>(unwritableFoveated.As<unsigned char>())) == ParameterNull,
            "foveated gaze get result with an unwritable result");
    keptSize = 0;
    std::memcpy(&keptSize, unwritableFoveated.As<unsigned char>(), sizeof(keptSize));
    Require(keptSize == foveatedResultSize && unwritableFoveated.SentinelFrom(sizeof(keptSize), sizeof(foveatedImage)),
            "foveated gaze get result wrote nothing into an unwritable result");
    return 0;
}
