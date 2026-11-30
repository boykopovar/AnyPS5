#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DCCMETADATA_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DCCMETADATA_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

struct Context;

// Delta color compression keeps one key byte per 256 bytes of a color surface. Surfaces are written
// uncompressed here, so the keys that matter are the fast-clear codes a title writes into the metadata
// (the surface then reads as a constant whatever its texels hold) and "uncompressed", which the driver
// stores after it writes a surface so later reads see the texels.
enum class DccKeys { Uncompressed, Clear0000, Clear0001, Clear1110, Clear1111, ClearRegister, ClearSingle, Mixed, Unreadable };

const char* DccKeysName(DccKeys keys);
std::size_t DccKeyBytes(std::uint64_t surfaceBytes);
std::size_t DccKeyCount(TextureTileMode tileMode, std::uint32_t elementBytes, std::uint32_t width, std::uint32_t height, std::uint64_t surfaceBytes);
std::size_t DccKeyCount(const GuestTextureResource& surface, std::uint64_t surfaceBytes);
// The full key range a scan of the surface's slices reads: the largest keyOffset + keyCount over
// DccSlices, at least guestBytes / 256. Every key-range check for the surface (collect, UnchangedSince,
// pending writers, uncompressed stores) uses this one extent, so a write to any slice's keys is seen.
std::size_t DccKeyExtent(const GuestTextureResource& resource, std::uint64_t guestBytes);
// The range a guest write to the surface's keys can cover: the guest's key bytes, packed back to
// back over the console extent for a multi-slice surface (an array or a mip chain). A
// single-slice surface's meta-block padding is not the guest's, so no guest write covers it and a
// pending-writer check must not wait for one.
std::size_t DccKeyWriteRange(const GuestTextureResource& resource, std::uint64_t guestBytes);
// One slice of the guest surface (one mip level of one array layer) and where it sits in the
// bytes, plus where its DCC keys sit in the metadata (keyOffset and keyCount in bytes, one key
// byte per 256 of surface: the console meta extent where the console rounds the keys, the slice's
// own bytes otherwise; tail levels of a mip chain share the chain's tail block).
struct DccSlice {
    std::uint64_t byteOffset = 0;
    std::uint64_t byteSize = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t keyOffset = 0;
    std::size_t keyCount = 0;
};
std::vector<DccSlice> DccSlices(const GuestTextureResource& resource);
std::size_t DccMipKeySlice(std::uint32_t width, std::uint32_t height, std::uint32_t elementBytes);
std::optional<std::size_t> DccMipKeyOffset(std::uint32_t width, std::uint32_t height, std::uint32_t elementBytes, std::uint32_t mipCount, std::uint32_t firstTailLevel, std::uint32_t level);

template<typename ReadFollowed, typename ReadNamed>
bool KeysServeSurface(std::uint64_t followedDcc, DccKeys uploaded, std::uint64_t uploadedMixed, DccKeys filled, std::uint64_t namedDcc, ReadFollowed&& readFollowed, ReadNamed&& readNamed) {
    if (namedDcc == 0 || namedDcc == followedDcc) return true;
    if (uploaded != DccKeys::Uncompressed || uploadedMixed != 0 || filled != DccKeys::Uncompressed) return false;
    if (followedDcc != 0) {
        const auto followed = readFollowed();
        if (followed.keys != DccKeys::Uncompressed || followed.mixedSignature != 0) return false;
    }
    const auto named = readNamed();
    return named.keys == DccKeys::Uncompressed && named.mixedSignature == 0;
}
// The keys covering a surface of `surfaceBytes`, when they all agree.
DccKeys ReadDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes);
bool IsDccClear(DccKeys keys);
std::optional<std::uint8_t> LandedUniformMetadataByte(std::uint64_t address, std::size_t bytes);
DccKeys CurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes);
DccKeys CurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount);
DccKeys LandedDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount);
std::optional<DccKeys> KnownPendingDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes);
std::optional<std::uint8_t> CurrentUniformMetadataByte(std::uint64_t address, std::size_t bytes);
// Stores "uncompressed" keys over the surface's metadata on the CPU (a guest memory write: it waits
// for recorded GPU work that writes the keys first).
void MarkDccUncompressed(std::uint64_t metaAddress, std::uint64_t surfaceBytes);
void MarkDccUncompressed(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount);
// The same after a write-back recorded under GuestMemory::GpuMutex: when the keys are in host-imported
// memory and a recorder is active, the store is a fill recorded into the open batch (ordered behind
// the title's key-writing kernels like the write-back itself, nothing waits on the CPU) and the range
// reads as uncompressed from ReadDccKeys while that batch is pending; otherwise the CPU store above.
// APS5_CPU_DCC_KEYS=1 always stores on the CPU.
void MarkDccUncompressed(const Context& context, std::uint64_t metaAddress, std::uint64_t surfaceBytes);
void MarkDccUncompressed(const Context& context, std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount);
// Fills `bytes` with the texel a 0000/0001/1110/1111 clear code stands for ("1" is 1.0 or the integer
// maximum; the alpha channel is the last one in memory when alphaOnMsb, else the first, and 3-channel
// formats have none). False when the format has no encoding here.
bool FillDccClear(VkFormat format, DccKeys keys, bool alphaOnMsb, std::span<std::byte> bytes);

// Where a color target's metadata puts alpha: the last channel in memory unless the component swap is
// reversed (single-channel formats: only with the alternate reversed swap).
bool DccAlphaOnMsb(VkFormat format, std::uint32_t componentSwap);

// The keys of a texture's DCC surface when they fast-clear it to a value encodable here, else
// Uncompressed (the texels are read as stored; other keys are reported once).
struct DccKeyState {
    DccKeys keys = DccKeys::Uncompressed;
    std::uint64_t mixedSignature = 0;
};
DccKeys TextureClearKeys(const GuestTextureResource& resource, std::uint64_t guestBytes);
DccKeyState TextureClearKeyState(const GuestTextureResource& resource, std::uint64_t guestBytes);
DccKeys ScannedDccKeys(std::uint64_t metaAddress, std::size_t keyCount);
// The last stable key scan of one surface's metadata (ProvedClearKeys): the keys read and the write
// generation the key range was collected at before the scan. Held by the image or texture of the
// surface, read and written under GuestMemory::GpuMutex only.
struct DccKeyProof {
    DccKeys keys = DccKeys::Uncompressed;
    std::uint64_t generation = 0;
    std::uint64_t pendingNote = 0;
    std::uint64_t pendingRecorder = 0;
    std::uint64_t mixedSignature = 0;
    // The slice layout the proof was scanned under (DccSlices derives the key ranges from these):
    // a proof is only reusable for a descriptor with the same layout, even over the same key bytes.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipCount = 0;
    std::uint32_t baseArray = 0;
    std::uint32_t depthOrLastArray = 0;
    std::uint32_t dimension = 0;
    std::uint32_t tileMode = 0;
    bool pipeAligned = false;
    static DccKeyProof Layout(const GuestTextureResource& resource) {
        DccKeyProof proof{};
        proof.width = resource.width;
        proof.height = resource.height;
        proof.mipCount = resource.mipCount;
        proof.baseArray = resource.baseArray;
        proof.depthOrLastArray = resource.depthOrLastArray;
        proof.dimension = static_cast<std::uint32_t>(resource.dimension);
        proof.tileMode = static_cast<std::uint32_t>(resource.tileMode);
        proof.pipeAligned = resource.dccPipeAligned;
        return proof;
    }
    bool MatchesLayout(const GuestTextureResource& resource) const {
        return width == resource.width && height == resource.height && mipCount == resource.mipCount && baseArray == resource.baseArray && depthOrLastArray == resource.depthOrLastArray && dimension == static_cast<std::uint32_t>(resource.dimension) && tileMode == static_cast<std::uint32_t>(resource.tileMode) && pipeAligned == resource.dccPipeAligned;
    }
};
// TextureClearKeys with the scan skipped while the key range is unchanged since `proof` was taken
// (CollectWrites over the keys, then UnchangedSince its generation), so a surface's keys are scanned
// once per change instead of on every use. A scan becomes the proof only when it read the bytes
// (not the pending-store memo) and no recorded work still writes them: a recorded key store stamps
// the range at its note, before it lands, so a proof taken meanwhile would outlive the change. Every
// other key writer stamps the range too (CPU writes through the page write watch, GPU writes at
// their record), which makes the proof exactly as sound as UnchangedSince over the texels.
// APS5_NO_KEY_FAST_PATH=1 scans on every call and stores nothing.
DccKeys ProvedClearKeys(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeyProof& proof);
DccKeyState ProvedClearKeyState(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeyProof& proof);
DccKeyProof PendingKeyProof(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeys keys);
bool PendingKeyProofHolds(const GuestTextureResource& resource, std::uint64_t guestBytes, const DccKeyProof& proof);
bool KeyFastPath();
bool SingleKeysReadable(const GuestTextureResource& resource);
bool ReadSingleElement(const GuestTextureResource& resource, std::span<std::byte> element);
struct DccSingleProof {
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::uint64_t generation = 0;
    std::uint32_t format = 0;
    bool uniform = false;
};
bool ProvedSingleUniform(const GuestTextureResource& resource, std::uint64_t guestBytes, std::uint64_t collected, DccSingleProof& proof);
// Cumulative outcomes of ProvedClearKeys: calls answered by a proof, scans made, and scans not kept.
struct DccKeyProofCounts {
    std::uint64_t proved;
    std::uint64_t scanned;
    std::uint64_t unstable;
    std::uint64_t rangeProved;
    std::uint64_t rangeScanned;
};
DccKeyProofCounts KeyProofCounts();
struct DccRangeProof {
    std::uint64_t address = 0;
    std::uint64_t count = 0;
    DccKeys keys = DccKeys::Uncompressed;
    std::uint64_t generation = 0;
};
DccKeys ProvedCurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, DccRangeProof& proof);
// A surface's texels as a read sees them: the guest bytes, or the clear value of fast-cleared keys.
void ReadTextureSurface(const GuestTextureResource& resource, DccKeys keys, std::span<std::byte> bytes);
struct MixedKeyClear {
    DccKeys keys = DccKeys::Uncompressed;
    std::uint32_t pattern = 0;
    std::uint64_t signature = 0;
    std::vector<std::pair<std::size_t, std::size_t>> runs;
};
bool MixedKeyClearEnabled();
std::optional<MixedKeyClear> MixedKeyClearRuns(const GuestTextureResource& resource, std::uint64_t guestBytes);
void ApplyMixedKeyClear(const MixedKeyClear& clear, std::span<std::byte> dst, std::uint64_t sliceByteOffset = 0);
void NoteKeysFillOnGpu(std::uint64_t begin, std::size_t count, DccKeys keys);
std::optional<DccKeys> WaitForKeyWriters(const GuestTextureResource& resource, std::uint64_t guestBytes);
bool DccKeyWritersPending(std::uint64_t metaAddress, std::size_t count);
bool DccKeyWriterNeedsSync(std::uint64_t metaAddress, std::size_t count);
struct DccKeyWaitCounts {
    std::uint64_t calls;
    std::uint64_t noPending;
    std::uint64_t known;
    std::uint64_t fillsUncompressed;
    std::uint64_t synced;
};
DccKeyWaitCounts KeyWaitCounts();

}

#endif
