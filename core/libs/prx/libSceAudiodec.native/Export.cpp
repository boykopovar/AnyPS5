#include "prx/libSceAudiodec.native/include/Api.hpp"
#include "prx/libSceAudiodec/include/Api.hpp"
#include "prx/libSceAudiodec/src/Codecs.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/Time/include/Time.hpp"

namespace {

constexpr int AudiodecErrorInvalidType = static_cast<int>(0x807F0001u);
constexpr int AudiodecErrorArgument = static_cast<int>(0x807F0002u);
constexpr int AudiodecErrorInvalidParamSize = static_cast<int>(0x807F0004u);
constexpr int AudiodecErrorInvalidBsiInfoSize = static_cast<int>(0x807F0005u);
constexpr int AudiodecErrorInvalidAuInfoSize = static_cast<int>(0x807F0006u);
constexpr int AudiodecErrorInvalidPcmItemSize = static_cast<int>(0x807F0007u);
constexpr int AudiodecErrorInvalidCtrlPointer = static_cast<int>(0x807F0008u);
constexpr int AudiodecErrorInvalidParamPointer = static_cast<int>(0x807F0009u);
constexpr int AudiodecErrorInvalidBsiInfoPointer = static_cast<int>(0x807F000Au);
constexpr int AudiodecErrorInvalidAuInfoPointer = static_cast<int>(0x807F000Bu);
constexpr int AudiodecErrorInvalidPcmItemPointer = static_cast<int>(0x807F000Cu);
constexpr int AudiodecErrorInvalidAuPointer = static_cast<int>(0x807F000Du);
constexpr int AudiodecErrorInvalidPcmPointer = static_cast<int>(0x807F000Eu);
constexpr int AudiodecErrorInvalidHandle = static_cast<int>(0x807F000Fu);
constexpr int AudiodecErrorInvalidAuSize = static_cast<int>(0x807F0011u);
constexpr int AudiodecErrorInvalidPcmSize = static_cast<int>(0x807F0012u);
constexpr int AudiodecErrorInvalidWordLength = static_cast<int>(0x807F0013u);
constexpr int AudiodecErrorApiFail = static_cast<int>(0x807F00FFu);
constexpr int AudiodecErrorAt9InvalidConfigData = static_cast<int>(0x807F2000u);
constexpr int AudiodecErrorM4aacInvalidConfigNumber = static_cast<int>(0x807F4000u);
constexpr int AudiodecErrorM4aacInvalidSamplingFreq = static_cast<int>(0x807F4001u);
constexpr int AudiodecErrorM4aacInvalidMaxChannels = static_cast<int>(0x807F4002u);
constexpr int AudiodecErrorM4aacInvalidEnableHeaac = static_cast<int>(0x807F4003u);
constexpr int AudiodecErrorM4aacInvalidEnableNondelayOutput = static_cast<int>(0x807F4004u);
constexpr int AudiodecErrorM4aacInvalidSurroundChannelInterleaveOrder = static_cast<int>(0x807F4005u);
constexpr int AudiodecErrorInvalidPriority = static_cast<int>(0x807FF000u);
constexpr int AudiodecErrorAlreadyRegistered = static_cast<int>(0x80930009u);
constexpr int AudiodecErrorNotRegistered = static_cast<int>(0x8093000Au);
constexpr int AjmRetry = static_cast<int>(0x80931007u);
constexpr int AjmInvalidParameter = static_cast<int>(0x80930008u);
constexpr int AjmInvalidContextPointer = static_cast<int>(0x80930005u);
constexpr int AjmInvalidContext = static_cast<int>(0x80930002u);
constexpr int AjmInvalidInstance = static_cast<int>(0x80930003u);
constexpr std::uint32_t TypeAt9 = 1;
constexpr std::uint32_t TypeMp3 = 2;
constexpr std::uint32_t TypeM4aac = 3;
constexpr std::uint32_t M4aacConfigAdts = 0;
constexpr std::uint32_t M4aacConfigRaw = 1;
constexpr std::int32_t M4aacResultDecodeError = static_cast<std::int32_t>(0x80000001u);
constexpr std::int32_t M4aacResultInsufficientData = static_cast<std::int32_t>(0x80000004u);
constexpr std::size_t MaxInputBytes = 1024 * 1024;
using ContextIds = std::array<std::uint32_t, 2>;

union ParamBuffer {
    AudiodecParamAt9 at9;
    AudiodecParamMp3 mp3;
    AudiodecParamM4aac m4aac;
    std::byte bytes[32];
};

union InfoBuffer {
    AudiodecAt9Info at9;
    AudiodecMp3Info mp3;
    AudiodecM4aacInfo m4aac;
};

struct NativeInstance {
    std::uint32_t ownerAjmContext = 0;
    std::uint32_t codecType = 0;
    std::uint32_t channels = 0;
    std::uint32_t sampleRate = 0;
    std::uint32_t surroundChannelInterleaveOrder = 0;
    Audiodec::At9Format at9{};
    std::unique_ptr<Audiodec::Decoder> decoder;
    std::vector<std::uint8_t> pendingAu;
    std::vector<std::uint8_t> pendingPcm;
    Audiodec::DecodeResult pendingResult{};
};

struct NativeContext {
    std::uint32_t ajmiId;
    PthreadRwlock* lock;
    bool terminating = false;
};

std::mutex g_contextsMutex;
std::unordered_map<std::uint32_t, NativeContext> g_contexts;
std::mutex g_instancesMutex;
std::unordered_map<std::uint32_t, std::shared_ptr<NativeInstance>> g_instances;

constexpr int MaxRetries = 1000;

template <typename Operation>
int RetryService(Operation operation) {
    int status = 0;
    for (int retry = 0; retry < MaxRetries; ++retry) {
        status = operation();
        if (status != AjmRetry) return status;
        sceKernelUsleep_nid_postfix(1000);
    }
    return status;
}

struct ModuleStorage {
    std::uint32_t prefix;
    ContextIds ids;
    std::uint32_t padding;
    PthreadRwlock lock;
    std::uint32_t flags[2];
    std::uint32_t tail;
};

static_assert(offsetof(ModuleStorage, ids) == 4);
static_assert(offsetof(ModuleStorage, lock) == 16);
static_assert(offsetof(ModuleStorage, tail) == 32);

struct ModuleContext {
    ModuleStorage storage{};
    int status;

    ModuleContext() : status(sceAudiodecInitialize(storage.ids.data())) {}

    ~ModuleContext() {
        if (status == 0) sceAudiodecTerminate(storage.ids.data());
    }

    const unsigned char* data() const {
        return reinterpret_cast<const unsigned char*>(&storage) + offsetof(ModuleStorage, ids);
    }
};

ModuleContext& Module() {
    const int savedErrno = errno;
    static ModuleContext module;
    errno = savedErrno;
    return module;
}

template <typename T>
bool ReadGuest(T& value, const T* source) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    return copied;
}

template <typename T>
bool WriteGuest(T* destination, const T& value) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
    errno = savedErrno;
    return copied;
}

bool WritableGuest(void* destination, std::size_t size) {
    if (destination == nullptr) return false;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, size);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, size);
    }
    errno = savedErrno;
    return writable;
}

bool CopyInBytes(void* dst, const void* src, std::size_t size) {
    if (!src) return false;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

bool CopyOutBytes(void* dst, const void* src, std::size_t size) {
    if (!dst) return false;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

bool ReadAjmContextId(const void* context, std::uint32_t& ajmContext) {
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    if (address > UINTPTR_MAX - 4u) return false;
    return ReadGuest(ajmContext, reinterpret_cast<const std::uint32_t*>(address + 4u));
}

int ValidateWordSize(std::int32_t wordSize, std::uint32_t codecType) {
    if (wordSize == Audiodec::WORD_SIZE_16BIT) return 0;
    if (wordSize == Audiodec::WORD_SIZE_FLOAT && codecType != TypeMp3) return 0;
    return AudiodecErrorInvalidWordLength;
}

void FillAt9Info(AudiodecAt9Info* info, const Audiodec::At9Format& format) {
    const std::uint32_t superframeSamples = format.frameSamples * format.framesInSuperframe;
    info->ui_channel = format.channels;
    info->ui_bitrate = static_cast<std::uint32_t>(static_cast<std::uint64_t>(format.superframeSize) * 8 * format.sampleRate / superframeSamples);
    info->ui_sampling_rate = format.sampleRate;
    info->ui_super_frame_size = format.superframeSize;
    info->ui_frames_in_super_frame = format.framesInSuperframe;
    info->ui_next_frame_size = format.superframeSize;
    info->ui_frame_samples = format.frameSamples;
    info->i_result = 0;
}

void FillMp3Info(AudiodecMp3Info* info, const Audiodec::Mp3Header& header) {
    info->ui_header = header.word;
    info->uc_crc = header.crc;
    info->uc_mode = header.mode;
    info->uc_mode_extension = header.modeExtension;
    info->uc_copyright = header.copyright;
    info->uc_original = header.original;
    info->uc_emphasis = header.emphasis;
    info->uc_reserved[0] = 0;
    info->uc_reserved[1] = 0;
    info->i_result = 0;
}

int CreateAacInstance(const AudiodecParamM4aac* param, AudiodecM4aacInfo* info, NativeInstance& instance) {
    std::uint32_t enableNondelayOutput = 0;
    std::uint32_t surroundChannelInterleaveOrder = 0;
    const auto* bytes = reinterpret_cast<const std::byte*>(param);
    if (param->ui_size >= 28) std::memcpy(&enableNondelayOutput, bytes + 24, sizeof(enableNondelayOutput));
    if (enableNondelayOutput > 1) return AudiodecErrorM4aacInvalidEnableNondelayOutput;
    if (param->ui_size == 32) std::memcpy(&surroundChannelInterleaveOrder, bytes + 28, sizeof(surroundChannelInterleaveOrder));
    if (surroundChannelInterleaveOrder > 2) return AudiodecErrorM4aacInvalidSurroundChannelInterleaveOrder;
    if (param->ui_config_number != M4aacConfigAdts && param->ui_config_number != M4aacConfigRaw) return AudiodecErrorM4aacInvalidConfigNumber;
    const std::uint32_t sampleRate = Audiodec::AacSampleRate(param->ui_sampling_freq_index);
    if (param->ui_config_number == M4aacConfigRaw && sampleRate == 0) return AudiodecErrorM4aacInvalidSamplingFreq;
    if (param->ui_max_channels != 1 && param->ui_max_channels != 2 && param->ui_max_channels != 6 && param->ui_max_channels != 8) return AudiodecErrorM4aacInvalidMaxChannels;
    if (param->ui_enable_heaac > 1 || (param->ui_enable_heaac == 1 && param->ui_max_channels > 2)) return AudiodecErrorM4aacInvalidEnableHeaac;
    const std::uint32_t channels = param->ui_max_channels;
    instance.decoder = Audiodec::CreateAac(param->i_bw_pcm, param->ui_config_number == M4aacConfigAdts, param->ui_sampling_freq_index, channels, param->ui_enable_heaac == 1);
    instance.channels = channels;
    instance.sampleRate = sampleRate;
    instance.surroundChannelInterleaveOrder = surroundChannelInterleaveOrder;
    info->ui_sampling_freq = sampleRate;
    info->ui_number_of_channels = channels;
    info->ui_heaac = 0;
    info->i_result = 0;
    return 0;
}

int LoadDecodeInfo(const AudiodecCtrl& localCtrl, std::uint32_t codecType, InfoBuffer& info) {
    std::uint32_t infoSize = 0;
    if (!CopyInBytes(&infoSize, localCtrl.pBsiInfo, sizeof(infoSize))) return AudiodecErrorInvalidBsiInfoPointer;
    if (codecType == TypeAt9) {
        std::uint32_t paramSize = 0;
        if (!CopyInBytes(&paramSize, localCtrl.pParam, sizeof(paramSize))) return AudiodecErrorInvalidParamPointer;
        if (paramSize != sizeof(AudiodecParamAt9)) return AudiodecErrorInvalidParamSize;
        if (infoSize != sizeof(AudiodecAt9Info)) return AudiodecErrorInvalidBsiInfoSize;
        return CopyInBytes(&info.at9, localCtrl.pBsiInfo, sizeof(info.at9)) ? 0 : AudiodecErrorInvalidBsiInfoPointer;
    }
    const std::size_t expected = codecType == TypeMp3 ? sizeof(AudiodecMp3Info) : sizeof(AudiodecM4aacInfo);
    if (infoSize != expected) return AudiodecErrorInvalidBsiInfoSize;
    return CopyInBytes(&info, localCtrl.pBsiInfo, expected) ? 0 : AudiodecErrorInvalidBsiInfoPointer;
}

Audiodec::DecodeResult DecodeChunk(NativeInstance& instance, const std::uint8_t* au, std::size_t auSize,
                                  std::vector<std::uint8_t>& pcm, std::size_t pcmSize) {
    using Audiodec::DecodeStatus;
    if (!instance.pendingAu.empty()) {
        if (auSize < instance.pendingAu.size()) return {DecodeStatus::PartialInput};
        if (!std::equal(instance.pendingAu.begin(), instance.pendingAu.end(), au)) return {DecodeStatus::InvalidData};
        if (instance.pendingPcm.size() > pcmSize) return {DecodeStatus::NotEnoughRoom};
        pcm = std::move(instance.pendingPcm);
        instance.pendingAu.clear();
        return instance.pendingResult;
    }
    if (instance.codecType == TypeAt9) return instance.decoder->Decode(au, auSize, pcm, pcmSize);

    auto result = instance.decoder->Decode(au, auSize, pcm, std::numeric_limits<std::size_t>::max());
    if (result.status != DecodeStatus::Ok || result.produced <= pcmSize) return result;

    instance.pendingAu.assign(au, au + result.consumed);
    instance.pendingPcm = std::move(pcm);
    instance.pendingResult = result;
    return {DecodeStatus::NotEnoughRoom};
}

int DecodeInternal(const void* context, std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority, std::uint32_t decode2) {
    if (context == nullptr) return AudiodecErrorArgument;
    if (ctrl == nullptr) return AudiodecErrorInvalidCtrlPointer;
    AudiodecCtrl localCtrl{};
    if (!ReadGuest(localCtrl, ctrl)) return AudiodecErrorInvalidCtrlPointer;
    if (localCtrl.pParam == nullptr) return AudiodecErrorInvalidParamPointer;
    if (localCtrl.pBsiInfo == nullptr) return AudiodecErrorInvalidBsiInfoPointer;
    if (localCtrl.pAuInfo == nullptr) return AudiodecErrorInvalidAuInfoPointer;
    AudiodecAuInfo auInfo{};
    if (!ReadGuest(auInfo, localCtrl.pAuInfo)) return AudiodecErrorInvalidAuInfoPointer;
    if (auInfo.p_au_addr == nullptr) return AudiodecErrorInvalidAuPointer;
    if (localCtrl.pPcmItem == nullptr) return AudiodecErrorInvalidPcmItemPointer;
    AudiodecPcmItem pcmItem{};
    if (!ReadGuest(pcmItem, localCtrl.pPcmItem)) return AudiodecErrorInvalidPcmItemPointer;
    if (pcmItem.p_pcm_addr == nullptr) return AudiodecErrorInvalidPcmPointer;
    if (auInfo.ui_au_size == 0 || auInfo.ui_au_size == 0xFFFFFFFFu) return AudiodecErrorInvalidAuSize;
    if (pcmItem.ui_pcm_size == 0 || pcmItem.ui_pcm_size == 0xFFFFFFFFu) return AudiodecErrorInvalidPcmSize;
    if (auInfo.ui_size != 0x18) return AudiodecErrorInvalidAuInfoSize;
    if (pcmItem.ui_size != 0x18) return AudiodecErrorInvalidPcmItemSize;
    if (priority < 20 || priority > 100) return AudiodecErrorInvalidPriority;

    std::uint32_t ajmContext = 0;
    if (!ReadAjmContextId(context, ajmContext)) return AudiodecErrorArgument;

    std::unique_lock lock(g_instancesMutex);
    const auto instIter = g_instances.find(handle);
    if (instIter == g_instances.end() || instIter->second->ownerAjmContext != ajmContext || !instIter->second->decoder) {
        return AudiodecErrorInvalidHandle;
    }
    const auto entry = instIter->second;
    NativeInstance& instance = *entry;
    if (decode2 != 0) lock.unlock();

    InfoBuffer info{};
    if (const int status = LoadDecodeInfo(localCtrl, instance.codecType, info); status != 0) return status;

    constexpr std::size_t MaxCopyStep = 64 * 1024;
    const auto* au = static_cast<const std::uint8_t*>(auInfo.p_au_addr);
    std::vector<std::uint8_t> auData;
    if (decode2 != 0) {
        if (auInfo.ui_au_size > MaxInputBytes) NotImplemented_nid_no_patch(__func__);
        const int savedErrno = errno;
        const bool readable = GuestReadable_nid_no_patch(au, auInfo.ui_au_size);
        errno = savedErrno;
        if (!readable) return AudiodecErrorInvalidAuPointer;
        auData.resize(auInfo.ui_au_size);
        if (!CopyInBytes(auData.data(), au, auData.size())) return AudiodecErrorInvalidAuPointer;
        lock.lock();
        const auto current = g_instances.find(handle);
        if (current == g_instances.end() || current->second != entry) return AudiodecErrorInvalidHandle;
    } else {
        for (std::size_t wanted; (wanted = instance.decoder->InputBytes(auData.data(), auData.size(), auInfo.ui_au_size)) > auData.size();) {
            if (wanted > MaxInputBytes) NotImplemented_nid_no_patch(__func__);
            const std::size_t old = auData.size();
            auData.resize(old + std::min(wanted - old, MaxCopyStep));
            if (!CopyInBytes(auData.data() + old, au + old, auData.size() - old)) return AudiodecErrorInvalidAuPointer;
        }
    }

    std::size_t totalConsumed = 0;
    std::vector<std::uint8_t> totalPcm;
    Audiodec::DecodeResult lastDecoded{};
    Audiodec::DecodeStatus stopStatus = Audiodec::DecodeStatus::Ok;
    bool producedAny = false;
    do {
        const std::size_t remainingIn = auData.size() - totalConsumed;
        const std::size_t remainingOut = pcmItem.ui_pcm_size - totalPcm.size();
        std::vector<std::uint8_t> chunkPcm;
        const Audiodec::DecodeResult decoded = DecodeChunk(instance, auData.data() + totalConsumed, remainingIn, chunkPcm, remainingOut);
        if (decoded.status == Audiodec::DecodeStatus::Ok) {
            lastDecoded = decoded;
            totalConsumed += decoded.consumed;
            if (decoded.produced > 0) {
                totalPcm.insert(totalPcm.end(), chunkPcm.begin(), chunkPcm.begin() + static_cast<std::ptrdiff_t>(decoded.produced));
            }
            producedAny = true;
            if (decode2 == 0 || decoded.consumed == 0 || totalConsumed >= auData.size() || totalPcm.size() >= pcmItem.ui_pcm_size) break;
        } else {
            stopStatus = decoded.status;
            if (!producedAny) lastDecoded = decoded;
            break;
        }
    } while (decode2 != 0);

    if (instance.codecType == TypeM4aac) {
        if (instance.surroundChannelInterleaveOrder != 0 && lastDecoded.channels > 2) {
            throw std::runtime_error("M4AAC surround channel interleave order " + std::to_string(instance.surroundChannelInterleaveOrder) + " is not implemented for " + std::to_string(lastDecoded.channels) + " decoded channels");
        }
        info.m4aac.i_result = producedAny ? 0
            : stopStatus == Audiodec::DecodeStatus::InvalidData ? M4aacResultDecodeError
            : stopStatus == Audiodec::DecodeStatus::PartialInput ? M4aacResultInsufficientData : 0;
        if (lastDecoded.channels != 0) {
            info.m4aac.ui_sampling_freq = lastDecoded.sampleRate;
            info.m4aac.ui_number_of_channels = lastDecoded.channels;
            info.m4aac.ui_heaac = lastDecoded.highEfficiency;
        }
        if (!CopyOutBytes(localCtrl.pBsiInfo, &info.m4aac, sizeof(info.m4aac))) return AudiodecErrorInvalidBsiInfoPointer;
    }

    if (!producedAny) {
        if (stopStatus == Audiodec::DecodeStatus::NotEnoughRoom) return AudiodecErrorInvalidPcmSize;
        auInfo.ui_au_size = 0;
        pcmItem.ui_pcm_size = 0;
        if (!CopyOutBytes(localCtrl.pAuInfo, &auInfo, sizeof(auInfo))) return AudiodecErrorInvalidAuInfoPointer;
        if (!CopyOutBytes(localCtrl.pPcmItem, &pcmItem, sizeof(pcmItem))) return AudiodecErrorInvalidPcmItemPointer;
        return AudiodecErrorApiFail;
    }

    if (!totalPcm.empty() && !CopyOutBytes(pcmItem.p_pcm_addr, totalPcm.data(), totalPcm.size())) return AudiodecErrorInvalidPcmPointer;
    if (instance.codecType == TypeMp3) {
        FillMp3Info(&info.mp3, lastDecoded.mp3);
        if (!CopyOutBytes(localCtrl.pBsiInfo, &info.mp3, sizeof(info.mp3))) return AudiodecErrorInvalidBsiInfoPointer;
    }
    if (instance.codecType == TypeAt9) {
        FillAt9Info(&info.at9, instance.at9);
        if (!CopyOutBytes(localCtrl.pBsiInfo, &info.at9, sizeof(info.at9))) return AudiodecErrorInvalidBsiInfoPointer;
    }
    auInfo.ui_au_size = static_cast<std::uint32_t>(totalConsumed);
    pcmItem.ui_pcm_size = static_cast<std::uint32_t>(totalPcm.size());
    if (!CopyOutBytes(localCtrl.pAuInfo, &auInfo, sizeof(auInfo))) return AudiodecErrorInvalidAuInfoPointer;
    if (!CopyOutBytes(localCtrl.pPcmItem, &pcmItem, sizeof(pcmItem))) return AudiodecErrorInvalidPcmItemPointer;
    return 0;
}

int DecodeOnModule(std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority, std::uint32_t decode2) {
    auto& module = Module();
    if (module.status < 0) return module.status;
    return DecodeInternal(module.data(), handle, ctrl, priority, decode2);
}

int UpdateSharedCodecRegistration(const void* context, std::uint32_t codecType, bool registering) {
    const std::lock_guard contextsLock(g_contextsMutex);
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    if (address > UINTPTR_MAX - 0x1Fu) return AudiodecErrorArgument;
    auto* const lock = reinterpret_cast<PthreadRwlock*>((address + 0xFu) & ~static_cast<std::uintptr_t>(7u));
    auto* const selfAddress = reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uintptr_t>(lock) + (codecType == 11 ? 8u : 0xCu));
    const auto* const otherAddress = reinterpret_cast<const std::uint32_t*>(reinterpret_cast<std::uintptr_t>(lock) + (codecType == 11 ? 0xCu : 8u));
    PthreadRwlock lockVal = nullptr;
    std::uint32_t selfFlag = 0;
    std::uint32_t otherFlag = 0;
    std::uint32_t ajmContext = 0;
    if (!ReadGuest(lockVal, lock) || !ReadGuest(selfFlag, selfAddress) || !ReadGuest(otherFlag, otherAddress) ||
        !ReadGuest(ajmContext, reinterpret_cast<const std::uint32_t*>(address + 4u))) {
        return AudiodecErrorArgument;
    }
    if (ajmContext != 0) {
        const auto tracked = g_contexts.find(ajmContext);
        if (tracked == g_contexts.end() || tracked->second.terminating) return AudiodecErrorArgument;
    }
    if (registering && selfFlag != 0) return AudiodecErrorAlreadyRegistered;
    if (!registering && selfFlag == 0) return AudiodecErrorNotRegistered;
    if (!WritableGuest(lock, sizeof(*lock)) || !WritableGuest(selfAddress, sizeof(*selfAddress))) {
        return AudiodecErrorArgument;
    }
    if (scePthreadRwlockWrlock(lock) != 0) return AudiodecErrorArgument;
    if (!ReadGuest(selfFlag, selfAddress) || !ReadGuest(otherFlag, otherAddress)) {
        scePthreadRwlockUnlock(lock);
        return AudiodecErrorArgument;
    }
    if (registering && selfFlag != 0) {
        scePthreadRwlockUnlock(lock);
        return AudiodecErrorAlreadyRegistered;
    }
    if (!registering && selfFlag == 0) {
        scePthreadRwlockUnlock(lock);
        return AudiodecErrorNotRegistered;
    }
    const std::uint32_t targetFlag = registering ? 1u : 0u;
    if (otherFlag != 0) {
        const bool written = WriteGuest(selfAddress, targetFlag);
        scePthreadRwlockUnlock(lock);
        return written ? 0 : AudiodecErrorArgument;
    }
    const int status = RetryService([&] {
        return registering ? sceAjmModuleRegister(ajmContext, 24, 0) : sceAjmModuleUnregister(ajmContext, 24);
    });
    const int result = status == AjmInvalidParameter ? AudiodecErrorInvalidType : status;
    if (result == 0) {
        const bool written = WriteGuest(selfAddress, targetFlag);
        scePthreadRwlockUnlock(lock);
        return written ? 0 : AudiodecErrorArgument;
    }
    scePthreadRwlockUnlock(lock);
    return result;
}

}

extern "C" {

int APS5_VABI sceAudiodecClearContextEx(void* context, std::uint32_t handle) {
    if (context == nullptr) return AudiodecErrorArgument;
    std::uint32_t ajmContext = 0;
    if (!ReadAjmContextId(context, ajmContext)) return AudiodecErrorArgument;
    std::lock_guard lock(g_instancesMutex);
    const auto found = g_instances.find(handle);
    if (found == g_instances.end() || found->second->ownerAjmContext != ajmContext || !found->second->decoder) {
        return AudiodecErrorInvalidHandle;
    }
    found->second->decoder->Reset();
    found->second->pendingAu.clear();
    found->second->pendingPcm.clear();
    return 0;
}

int APS5_VABI sceAudiodecCreateDecoderEx(void* context, AudiodecCtrl* ctrl, std::uint32_t codecType) {
    if (context == nullptr) return AudiodecErrorArgument;
    if (ctrl == nullptr) return AudiodecErrorInvalidCtrlPointer;
    AudiodecCtrl localCtrl{};
    if (!ReadGuest(localCtrl, ctrl)) return AudiodecErrorInvalidCtrlPointer;
    if (localCtrl.pParam == nullptr) return AudiodecErrorInvalidParamPointer;
    if (localCtrl.pBsiInfo == nullptr) return AudiodecErrorInvalidBsiInfoPointer;
    if (codecType == 0 || codecType == 5 || codecType == 7 || codecType == 8 || codecType == 9 || codecType > 12) {
        return AudiodecErrorInvalidType;
    }
    if (codecType != TypeAt9 && codecType != TypeMp3 && codecType != TypeM4aac) {
        NotImplemented_nid_no_patch(__func__);
    }
    std::uint32_t paramSize = 0;
    if (!ReadGuest(paramSize, static_cast<const std::uint32_t*>(localCtrl.pParam))) {
        return AudiodecErrorInvalidParamPointer;
    }
    if (codecType == TypeAt9) {
        if (paramSize != sizeof(AudiodecParamAt9)) return AudiodecErrorInvalidParamSize;
    } else if (codecType == TypeMp3) {
        if (paramSize != sizeof(AudiodecParamMp3)) return AudiodecErrorInvalidParamSize;
    } else {
        if (paramSize != sizeof(AudiodecParamM4aac) && paramSize != 28 && paramSize != 32) return AudiodecErrorInvalidParamSize;
    }
    std::uint32_t bsiInfoSize = 0;
    if (!ReadGuest(bsiInfoSize, static_cast<const std::uint32_t*>(localCtrl.pBsiInfo))) {
        return AudiodecErrorInvalidBsiInfoPointer;
    }
    if (codecType == TypeAt9) {
        if (bsiInfoSize != sizeof(AudiodecAt9Info)) return AudiodecErrorInvalidBsiInfoSize;
    } else if (codecType == TypeMp3) {
        if (bsiInfoSize != sizeof(AudiodecMp3Info)) return AudiodecErrorInvalidBsiInfoSize;
    } else {
        if (bsiInfoSize != sizeof(AudiodecM4aacInfo)) return AudiodecErrorInvalidBsiInfoSize;
    }

    ParamBuffer param{};
    InfoBuffer info{};
    if (!CopyInBytes(&param, localCtrl.pParam, paramSize)) return AudiodecErrorInvalidParamPointer;
    if (!CopyInBytes(&info, localCtrl.pBsiInfo, bsiInfoSize)) return AudiodecErrorInvalidBsiInfoPointer;
    if (const int wordStatus = ValidateWordSize(param.mp3.i_bw_pcm, codecType); wordStatus != 0) return wordStatus;

    const std::lock_guard contextsLock(g_contextsMutex);
    std::uint32_t ajmContext = 0;
    if (!ReadAjmContextId(context, ajmContext)) return AudiodecErrorArgument;
    const auto tracked = g_contexts.find(ajmContext);
    if (tracked == g_contexts.end() || tracked->second.terminating) return AjmInvalidContext;
    const std::uint32_t ajmCodec = codecType == TypeAt9 ? 1u : (codecType == TypeMp3 ? 0u : 2u);
    std::uint32_t handle = 0;
    const int createStatus = RetryService([&] {
        return sceAjmInstanceCreate(ajmContext, ajmCodec, 0, &handle);
    });
    if (createStatus < 0) return createStatus;

    struct AjmInstanceGuard {
        std::uint32_t contextId;
        std::uint32_t instanceHandle;
        bool armed = true;

        ~AjmInstanceGuard() noexcept {
            if (armed) {
                try {
                    RetryService([&] { return sceAjmInstanceDestroy(contextId, instanceHandle); });
                } catch (...) {
                }
            }
        }
    };
    AjmInstanceGuard guard{ajmContext, handle};

    auto entry = std::make_shared<NativeInstance>();
    NativeInstance& instance = *entry;
    instance.ownerAjmContext = ajmContext;
    instance.codecType = codecType;
    if (codecType == TypeAt9) {
        instance.decoder = Audiodec::CreateAt9(param.at9.i_bw_pcm, param.at9.ui_config_data, instance.at9);
        if (!instance.decoder) return AudiodecErrorAt9InvalidConfigData;
        FillAt9Info(&info.at9, instance.at9);
        if (!CopyOutBytes(localCtrl.pBsiInfo, &info.at9, bsiInfoSize)) return AudiodecErrorInvalidBsiInfoPointer;
    } else if (codecType == TypeMp3) {
        instance.decoder = Audiodec::CreateMp3(param.mp3.i_bw_pcm);
    } else {
        if (const int aacStatus = CreateAacInstance(&param.m4aac, &info.m4aac, instance); aacStatus != 0) return aacStatus;
        if (!CopyOutBytes(localCtrl.pBsiInfo, &info.m4aac, bsiInfoSize)) return AudiodecErrorInvalidBsiInfoPointer;
    }

    {
        std::lock_guard lock(g_instancesMutex);
        g_instances.insert_or_assign(handle, std::move(entry));
        guard.armed = false;
    }
    return static_cast<int>(handle);
}

int APS5_VABI sceAudiodecDecode2(std::uint32_t handle, AudiodecCtrl* ctrl) {
    return DecodeOnModule(handle, ctrl, 40, 1);
}

int APS5_VABI sceAudiodecDecode2Ex(void* context, std::uint32_t handle, AudiodecCtrl* ctrl) {
    return DecodeInternal(context, handle, ctrl, 40, 1);
}

int APS5_VABI sceAudiodecDecode2WithPriority(std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority) {
    return DecodeOnModule(handle, ctrl, priority, 1);
}

int APS5_VABI sceAudiodecDecode2WithPriorityEx(void* context, std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority) {
    return DecodeInternal(context, handle, ctrl, priority, 1);
}

int APS5_VABI sceAudiodecDecodeEx(void* context, std::uint32_t handle, AudiodecCtrl* ctrl) {
    return DecodeInternal(context, handle, ctrl, 40, 0);
}

int APS5_VABI sceAudiodecDecodeWithPriority(std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority) {
    return DecodeOnModule(handle, ctrl, priority, 0);
}

int APS5_VABI sceAudiodecDecodeWithPriorityEx(void* context, std::uint32_t handle, AudiodecCtrl* ctrl, std::int32_t priority) {
    return DecodeInternal(context, handle, ctrl, priority, 0);
}

int APS5_VABI sceAudiodecDeleteDecoderEx(void* context, std::uint32_t handle) {
    if (context == nullptr) return AudiodecErrorArgument;
    const std::lock_guard contextsLock(g_contextsMutex);
    const auto codec = sceAjmInstanceCodecType(handle);
    const bool native = codec == 0 || codec == 1 || codec == 2 || codec == 24;
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    const unsigned offset = native ? 4 : 0;
    if (address > UINTPTR_MAX - offset) return AudiodecErrorArgument;
    std::uint32_t owner = 0;
    if (!ReadGuest(owner, reinterpret_cast<const std::uint32_t*>(address + offset))) return AudiodecErrorArgument;
    const std::lock_guard instancesLock(g_instancesMutex);
    const int status = RetryService([&] {
        return native ? sceAjmInstanceDestroy(owner, handle) : sceAjmiInstanceDestroy(owner, handle);
    });
    if (native && (status == 0 || status == AjmInvalidInstance)) {
        const auto found = g_instances.find(handle);
        if (found != g_instances.end() && found->second->ownerAjmContext == owner) g_instances.erase(found);
    }
    return status == AjmInvalidInstance ? AudiodecErrorInvalidHandle : status;
}

int APS5_VABI sceAudiodecGetAjmContext(const void* context, std::uint32_t* ajmiContext, std::uint32_t* ajmContext) {
    if (context == nullptr) return AudiodecErrorArgument;
    std::uint32_t ids[2];
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(ids, context, sizeof(ids));
    errno = savedErrno;
    if (!copied) return AudiodecErrorArgument;
    if (ajmiContext != nullptr && !WriteGuest(ajmiContext, ids[0])) {
        return AudiodecErrorArgument;
    }
    if (ajmContext != nullptr && !WriteGuest(ajmContext, ids[1])) {
        return AudiodecErrorArgument;
    }
    return 0;
}

int APS5_VABI sceAudiodecGetContext(void* out) {
    if (!WritableGuest(out, 32)) return AudiodecErrorArgument;
    auto& module = Module();
    if (module.status < 0) return module.status;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(out, module.data(), 32);
    errno = savedErrno;
    return copied ? 0 : AudiodecErrorArgument;
}

int APS5_VABI sceAudiodecInitialize(void* context) {
    if (context == nullptr) return AudiodecErrorArgument;
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    if (address > UINTPTR_MAX - 0x1Fu) return AudiodecErrorArgument;
    const std::lock_guard contextsLock(g_contextsMutex);
    ContextIds ids{};
    const int status = [&] {
        if (const int result = RetryService([&] { return sceAjmiInitialize(0, &ids[0]); }); result != 0) return result;
        if (const int result = RetryService([&] { return sceAjmInitialize(0, &ids[1]); }); result != 0) return result;
        if (!WriteGuest(static_cast<ContextIds*>(context), ids)) return AjmInvalidContextPointer;
        const auto lockAddress = (address + 0xFu) & ~static_cast<std::uintptr_t>(7u);
        const std::array<std::uint32_t, 2> flags{};
        if (!WriteGuest(reinterpret_cast<std::array<std::uint32_t, 2>*>(lockAddress + 8u), flags)) return AudiodecErrorArgument;
        auto* const lock = reinterpret_cast<PthreadRwlock*>(lockAddress);
        const auto [entry, inserted] = g_contexts.try_emplace(ids[1], NativeContext{ids[0], lock});
        if (!inserted) return AjmInvalidContext;
        const int result = scePthreadRwlockInit(lock, nullptr, nullptr);
        if (result != 0) g_contexts.erase(entry);
        return result;
    }();
    if (status != 0) {
        if (ids[0] != 0) RetryService([&] { return sceAjmiFinalize(ids[0]); });
        if (ids[1] != 0) RetryService([&] { return sceAjmFinalize(ids[1]); });
    }
    return status;
}

int APS5_VABI sceAudiodecRegisterCodec(void* context, std::uint32_t codecType) {
    if (context == nullptr) return AudiodecErrorArgument;
    switch (codecType) {
    case 1: case 2: case 3: case 4: case 6: case 10: case 11: case 12: break;
    default: return AudiodecErrorInvalidType;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    if (codecType >= 11) {
        return UpdateSharedCodecRegistration(context, codecType, true);
    }
    if (codecType == 1 || codecType == 2 || codecType == 3) {
        if (address > UINTPTR_MAX - 4u) return AudiodecErrorArgument;
        std::uint32_t ajmContext = 0;
        if (!ReadGuest(ajmContext, reinterpret_cast<const std::uint32_t*>(address + 4u))) {
            return AudiodecErrorArgument;
        }
        const std::uint32_t ajmCodec = codecType == 1 ? 1u : (codecType == 2 ? 0u : 2u);
        const int status = RetryService([&] {
            return sceAjmModuleRegister(ajmContext, ajmCodec, 0);
        });
        return status == AjmInvalidParameter ? AudiodecErrorInvalidType : status;
    }
    if (codecType == 4 || codecType == 6 || codecType == 10) {
        std::uint32_t ajmiContext = 0;
        if (!ReadGuest(ajmiContext, reinterpret_cast<const std::uint32_t*>(address))) {
            return AudiodecErrorArgument;
        }
        const std::uint32_t ajmiCodec = codecType == 4 ? 6u : (codecType == 6 ? 9u : 20u);
        const int status = RetryService([&] {
            return sceAjmiModuleRegister(ajmiContext, ajmiCodec, 0);
        });
        return status == AjmInvalidParameter ? AudiodecErrorInvalidType : status;
    }
    return AudiodecErrorInvalidType;
}

int APS5_VABI sceAudiodecTerminate(void* context) {
    if (context == nullptr) return 0;
    const std::lock_guard contextsLock(g_contextsMutex);
    std::uint32_t ajmContext = 0;
    if (!ReadAjmContextId(context, ajmContext)) return AudiodecErrorArgument;
    const auto tracked = g_contexts.find(ajmContext);
    if (tracked == g_contexts.end()) return 0;
    auto& state = tracked->second;
    state.terminating = true;
    {
        const std::lock_guard instancesLock(g_instancesMutex);
        for (auto it = g_instances.begin(); it != g_instances.end();) {
            if (it->second->ownerAjmContext == ajmContext) {
                const int destroyStatus = RetryService([&] { return sceAjmInstanceDestroy(ajmContext, it->first); });
                if (destroyStatus < 0 && destroyStatus != AjmInvalidInstance) return destroyStatus;
                it = g_instances.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (state.lock != nullptr) {
        const int status = scePthreadRwlockDestroy(state.lock);
        if (status != 0) return status;
        state.lock = nullptr;
    }
    if (state.ajmiId != 0) {
        const int status = RetryService([&] { return sceAjmiFinalize(state.ajmiId); });
        if (status != 0) return status;
        state.ajmiId = 0;
    }
    const int status = RetryService([&] { return sceAjmFinalize(ajmContext); });
    if (status == 0) g_contexts.erase(tracked);
    return status;
}

int APS5_VABI sceAudiodecUnregisterCodec(const void* context, std::uint32_t codecType) {
    if (context == nullptr) return AudiodecErrorArgument;
    switch (codecType) {
    case 1: case 2: case 3: case 4: case 6: case 10: case 11: case 12: break;
    default: return AudiodecErrorInvalidType;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    if (codecType >= 11) {
        return UpdateSharedCodecRegistration(context, codecType, false);
    }
    if (codecType == 1 || codecType == 2 || codecType == 3) {
        if (address > UINTPTR_MAX - 4u) return AudiodecErrorArgument;
        std::uint32_t ajmContext = 0;
        if (!ReadGuest(ajmContext, reinterpret_cast<const std::uint32_t*>(address + 4u))) {
            return AudiodecErrorArgument;
        }
        const std::uint32_t ajmCodec = codecType == 1 ? 1u : (codecType == 2 ? 0u : 2u);
        const int status = RetryService([&] {
            return sceAjmModuleUnregister(ajmContext, ajmCodec);
        });
        return status == AjmInvalidParameter ? AudiodecErrorInvalidType : status;
    }
    if (codecType == 4 || codecType == 6 || codecType == 10) {
        std::uint32_t ajmiContext = 0;
        if (!ReadGuest(ajmiContext, reinterpret_cast<const std::uint32_t*>(address))) {
            return AudiodecErrorArgument;
        }
        const std::uint32_t ajmiCodec = codecType == 4 ? 6u : (codecType == 6 ? 9u : 20u);
        const int status = RetryService([&] {
            return sceAjmiModuleUnregister(ajmiContext, ajmiCodec);
        });
        return status == AjmInvalidParameter ? AudiodecErrorInvalidType : status;
    }
    return AudiodecErrorInvalidType;
}

}
