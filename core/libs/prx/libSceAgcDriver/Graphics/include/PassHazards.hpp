#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PASSHAZARDS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PASSHAZARDS_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

using GuestRangeList = std::span<const std::pair<std::uint64_t, std::uint64_t>>;

struct PassAttachment {
    VkImage image = VK_NULL_HANDLE;
    bool written = false;
    std::uint32_t mip = 0;
    std::uint32_t firstSlice = 0;
    std::uint32_t sliceCount = 0;
};

struct PassAccess {
    GuestRangeList reads;
    GuestRangeList writes;
    std::span<const std::pair<VkImage, bool>> images;
    std::span<const PassAttachment> attachments;
    bool anyReads = false;
    bool anyWrites = false;
    GuestRangeList writeOnly = {};
    GuestRangeList atomics = {};
};

enum class PassHazard : std::uint8_t { None, ReadAfterWrite, WriteAfterWrite, WriteAfterRead, Image, UnknownRead, UnknownWrite };

enum class PassBreak : std::uint8_t { Continued, NewBatch, Command, Dispatch, Copy, Fill, WriteBack, Upload, Metadata, Draw, Label, Samples, Forced, Segment, Key, ReadAfterWrite, WriteAfterWrite, WriteAfterRead, Image, UnknownRead, UnknownWrite, Count };
constexpr std::size_t PassBreakCount = static_cast<std::size_t>(PassBreak::Count);
constexpr std::array<const char*, PassBreakCount> PassBreakNames{"continued", "new batch", "command", "dispatch", "copy", "fill", "write-back", "upload", "metadata", "draw", "label", "samples", "forced", "segment", "key", "read after write", "write after write", "write after read", "image", "unknown read", "unknown write"};
constexpr std::array<const char*, PassBreakCount> PassBreakScopeNames{"Graphics.RenderPass.Close.continued", "Graphics.RenderPass.Close.new-batch", "Graphics.RenderPass.Close.command", "Graphics.RenderPass.Close.command-dispatch", "Graphics.RenderPass.Close.command-copy", "Graphics.RenderPass.Close.command-fill", "Graphics.RenderPass.Close.command-write-back", "Graphics.RenderPass.Close.command-upload", "Graphics.RenderPass.Close.command-metadata", "Graphics.RenderPass.Close.command-draw", "Graphics.RenderPass.Close.label", "Graphics.RenderPass.Close.samples", "Graphics.RenderPass.Close.forced", "Graphics.RenderPass.Close.segment", "Graphics.RenderPass.Close.key", "Graphics.RenderPass.Close.raw", "Graphics.RenderPass.Close.waw", "Graphics.RenderPass.Close.war", "Graphics.RenderPass.Close.image", "Graphics.RenderPass.Close.unknown-read", "Graphics.RenderPass.Close.unknown-write"};

constexpr PassBreak PassBreakFor(PassHazard hazard) {
    switch (hazard) {
    case PassHazard::ReadAfterWrite: return PassBreak::ReadAfterWrite;
    case PassHazard::WriteAfterWrite: return PassBreak::WriteAfterWrite;
    case PassHazard::WriteAfterRead: return PassBreak::WriteAfterRead;
    case PassHazard::Image: return PassBreak::Image;
    case PassHazard::UnknownRead: return PassBreak::UnknownRead;
    case PassHazard::UnknownWrite: return PassBreak::UnknownWrite;
    case PassHazard::None: break;
    }
    return PassBreak::Key;
}

class GuestRangeSet {
public:
    void Insert(std::uint64_t begin, std::uint64_t end);
    bool Overlaps(std::uint64_t begin, std::uint64_t end) const;
    bool Empty() const { return ranges.empty(); }
    std::size_t Size() const { return ranges.size(); }
    GuestRangeList Ranges() const { return ranges; }
    void Clear() { ranges.clear(); }

private:
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
};

class DispatchRunAccess {
public:
    using Access = std::array<std::uint64_t, 3>;
    static constexpr std::uint64_t Written = 1, Image = 2, Buffer = 4;

    void Add(std::span<const Access> accesses);
    bool Conflicts(std::span<const Access> accesses) const;
    void Clear();

private:
    struct Sets {
        GuestRangeSet reads;
        GuestRangeSet writes;
    };
    static std::size_t kindOf(const Access& access) { return static_cast<std::size_t>((access[2] & (Image | Buffer)) / Image); }
    std::array<Sets, 4> kinds;
};

class PassHazards {
public:
    PassHazard Check(const PassAccess& access, bool samePass) const;
    void Add(const PassAccess& access);
    void BeginPass() { ++pass; }
    void SealWriteOnly();
    bool HasWriteOnly() const { return !writeOnly.Empty() || !atomics.Empty(); }
    void Clear();
    bool Empty() const;

private:
    struct Attachment {
        VkImage image;
        bool written;
        std::uint64_t pass;
        std::uint32_t mip = 0;
        std::uint32_t firstSlice = 0;
        std::uint32_t sliceCount = 0;
    };
    bool overlapsAny(const GuestRangeSet& set, GuestRangeList ranges) const;
    GuestRangeSet reads;
    GuestRangeSet writes;
    GuestRangeSet writeOnly;
    GuestRangeSet atomics;
    std::unordered_map<VkImage, bool> images;
    std::unordered_map<VkImage, std::vector<Attachment>> attachments;
    std::uint64_t pass = 0;
    bool anyReads = false;
    bool anyWrites = false;
};

}

#endif
