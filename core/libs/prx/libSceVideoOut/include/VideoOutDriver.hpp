#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_VIDEOOUTDRIVER_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_VIDEOOUTDRIVER_HPP

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include <atomic>
#include <exception>
#include <future>
#include <memory>
#include <stdexcept>
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#ifndef __EMSCRIPTEN__
#include "prx/libSceVideoOut/include/DisplayWindow.hpp"
#include "prx/libSceVideoOut/include/HostDisplayMode.hpp"
#include "prx/libSceVideoOut/include/HostHdrProbe.hpp"
#endif
#include "prx/libSceVideoOut/include/PresentHold.hpp"
#include "prx/libSceVideoOut/include/BufferReuseTracker.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

#ifndef __EMSCRIPTEN__
#include "SDL.h"
#endif
#include "SceTypes.hpp"

static constexpr int VIDEO_OUT_ERROR_INVALID_VALUE = -2144796671;
static constexpr int VIDEO_OUT_ERROR_INVALID_PITCH = static_cast<int>(0x80290004u);
static constexpr int VIDEO_OUT_ERROR_INVALID_TILING_MODE = static_cast<int>(0x80290007u);
static constexpr int VIDEO_OUT_ERROR_INVALID_ASPECT_RATIO = static_cast<int>(0x80290008u);
static constexpr int VIDEO_OUT_ERROR_INVALID_ADDRESS = -2144796670;
static constexpr int VIDEO_OUT_ERROR_INVALID_HANDLE = -2144796661;
static constexpr int VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE = -2144796660;
static constexpr int VIDEO_OUT_ERROR_INVALID_INDEX = -2144796662;
static constexpr int VIDEO_OUT_ERROR_INVALID_OPTION = -2144796646;
static constexpr int VIDEO_OUT_ERROR_INVALID_CATEGORY = -2144796643;
static constexpr int VIDEO_OUT_ERROR_SLOT_OCCUPIED = -2144796656;
static constexpr int VIDEO_OUT_ERROR_RESOURCE_BUSY = -2144796663;
static constexpr int VIDEO_OUT_ERROR_FLIP_QUEUE_FULL = -2144796654;
static constexpr int VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE = -2144796650;
static constexpr int VIDEO_OUT_ERROR_UNAVAILABLE_OUTPUT_MODE = -2144796647;
static constexpr int VIDEO_OUT_ERROR_INVALID_EVENT = -2144796659;
static constexpr int VIDEO_OUT_ERROR_UNKNOWN_OUTPUT_MODE = -2144796642;
static constexpr int VIDEO_OUT_ERROR_NOT_MAIN_BUS = static_cast<int>(0x8029001bu);
static constexpr int VIDEO_OUT_ERROR_INVALID_FLIP_MODE = static_cast<int>(0x80290006u);
static constexpr int VIDEO_OUT_ERROR_UNSUPPORTED_OPERATION = static_cast<int>(0x8029001cu);

static constexpr int VIDEO_OUT_BUS_TYPE_MAIN = 0;
static constexpr int VIDEO_OUT_BUS_TYPE_OVERLAY = 1;
static constexpr int VIDEO_OUT_BUS_TYPE_SUB = 2;
static constexpr int VIDEO_OUT_BUS_TYPE_HMD2_MAIN = 0x20;

static constexpr uint32_t VIDEO_OUT_DEFAULT_WIDTH = 1920;
static constexpr uint32_t VIDEO_OUT_DEFAULT_HEIGHT = 1080;

static constexpr std::uint32_t VIDEO_OUT_OPEN_PARAM_FIRST_WORD = 16;
static constexpr std::int32_t VIDEO_OUT_SERVICE_THREAD_PRIORITY_HIGHEST = 256;
static constexpr std::int32_t VIDEO_OUT_SERVICE_THREAD_PRIORITY_LOWEST = 767;
static constexpr std::uint64_t VIDEO_OUT_SERVICE_THREAD_AFFINITY_ALL = 0x1FFF;

struct VideoOutOpenParam {
    std::uint32_t firstWord;
    std::uint32_t setPriority;
    std::int32_t priority;
    std::uint32_t setAffinity;
    std::uint64_t affinity;
};
static_assert(offsetof(VideoOutOpenParam, affinity) == 16);

static constexpr int VIDEO_OUT_BUFFER_NUM_MAX = 16;
static constexpr int VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX = 4;
static constexpr int VIDEO_OUT_NUM_MAX = 5;
static constexpr int VIDEO_OUT_HMD_HANDLE = 4;
static constexpr std::size_t VIDEO_OUT_FLIP_QUEUE_CAPACITY = 16;

static constexpr int VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED = 0;
static constexpr int VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_COMPRESSED = 1;
static constexpr int VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_HMD2 = 16;
static constexpr std::uint64_t VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE = 0;
static constexpr std::uint64_t VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY = 8;
static constexpr std::uint64_t VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_VR = 7;
static constexpr std::uint32_t VIDEO_OUT_DCC_CONTROL_BLOCK_LAYOUT = 0x10026c;

static constexpr int VIDEO_OUT_EVENT_FLIP = 0;
static constexpr int VIDEO_OUT_EVENT_VBLANK = 1;
static constexpr int VIDEO_OUT_EVENT_PRE_VBLANK_START = 2;
static constexpr int VIDEO_OUT_EVENT_SET_MODE = 8;
static constexpr int VIDEO_OUT_EVENT_DISPLAY_POSITION = 12;
static constexpr int VIDEO_OUT_EVENT_VRR_STATUS = 16;

static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_FLIP = 0x06;
static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_VBLANK = 0x07;
static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_SET_MODE = 0x51;
static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_VRR_STATUS = 0x53;
static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_DISPLAY_POSITION = 0x58;
static constexpr std::uint16_t VIDEO_OUT_KERNEL_EVENT_PRE_VBLANK_START = 0x59;

std::uintptr_t VideoOutEventIdent(int eventKind, int handle);

static constexpr int VIDEO_OUT_FLIP_MODE_VSYNC = 1;
static constexpr int VIDEO_OUT_FLIP_MODE_VSYNC_MULTI = 4;
static constexpr int VIDEO_OUT_FLIP_MODE_SLAVE = 8;
static constexpr int VIDEO_OUT_FLIP_MODE_MASTER = 9;

inline bool ValidVideoOutFlipMode(std::int64_t mode) {
    return (mode >= VIDEO_OUT_FLIP_MODE_VSYNC && mode <= 6) || mode == VIDEO_OUT_FLIP_MODE_SLAVE || mode == VIDEO_OUT_FLIP_MODE_MASTER;
}

static constexpr int VIDEO_OUT_BUFFER_INDEX_BLACK = -2;
static constexpr int VIDEO_OUT_BUFFER_INDEX_BLANK = -1;

static constexpr uint64_t VIDEO_OUT_OUTPUT_MODE_DEFAULT = 0x0000000000000001ULL;
static constexpr int VIDEO_OUT_HIGH_FRAME_RATE_DISPLAY_HZ = 119;
static constexpr uint64_t VIDEO_OUT_OUTPUT_MODE_119_88HZ = 0x000000000000000FULL;

static constexpr std::uint32_t VIDEO_OUT_DYNAMIC_RANGE_SDR = 1;
static constexpr std::uint32_t VIDEO_OUT_DYNAMIC_RANGE_HDR = 2;

static constexpr uint64_t VIDEO_OUT_REFRESH_RATE_59_94HZ = 3;
static constexpr uint64_t VIDEO_OUT_REFRESH_RATE_119_88HZ = 13;

// fw 13.60: class 1 at 720p/1080i/1080p, class 2 at 1440p/2160p/Automatic (4K TV); fullWidth/Height = TV panel.
static constexpr std::uint32_t VIDEO_OUT_RESOLUTION_1080P = 1;
static constexpr std::uint32_t VIDEO_OUT_RESOLUTION_2160P = 2;

struct VideoOutBuffer {
    int groupIndex = -1;
    uint64_t dataAddress = 0;
    uint64_t metadataAddress = 0;

    bool Occupied() const { return groupIndex >= 0; }
};

struct BufferAttributeGroup {
    VideoOutBufferAttribute2 attribute{};
    int category = VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED;
    bool occupied = false;
    bool ps4 = false;
    bool hmd2 = false;
    uint32_t ps4Pitch = 0;
};

AgcDriver::DisplayBuffer DescribeVideoOutBuffer(const VideoOutBuffer& buffer, const BufferAttributeGroup& group);

std::uint64_t VideoOutThreadToken();

struct EventRegistration {
    KernelEqueue eq = 0;
    uint64_t generation = 0;
};

struct VideoOutConfig {
    std::mutex mutex;
    std::condition_variable_any vblankCond;
    int handle = 0;

    std::vector<EventRegistration> flipEvents;
    std::vector<EventRegistration> vblankEvents;
    std::vector<EventRegistration> preVblankEvents;
    std::vector<EventRegistration> outputModeEvents;
    std::vector<EventRegistration> vrrStatusEvents;

    uint32_t width = VIDEO_OUT_DEFAULT_WIDTH;
    uint32_t height = VIDEO_OUT_DEFAULT_HEIGHT;
    uint64_t generation = 0;
    int busType = VIDEO_OUT_BUS_TYPE_MAIN;
    bool opened = false;
    bool closing = false;
    bool ps4 = false;
    std::bitset<VIDEO_OUT_BUFFER_NUM_MAX> buffersEverRegistered;
    bool shownBufferUnregistered = false;
    std::exception_ptr failure;
    std::stop_token shutdownToken = LibcShutdownToken_nid_postfix();
    int flipRate = 0;
    uint64_t lastFlipVblank = 0;
    std::uint64_t vblankClockNanos = 0;
    std::uint64_t flipClockNanos = 0;
    std::chrono::steady_clock::time_point lastTimingFlip{};
    uint64_t outputMode = VIDEO_OUT_OUTPUT_MODE_DEFAULT;
    float gamma = 1.0f;
    std::shared_ptr<VideoOutConfig> flipMaster;
    std::uint32_t flipSlaves = 0;

    VideoOutFlipStatus flipStatus{};
    VideoOutVblankStatus vblankStatus{};
    VideoOutVblankStatus preVblankStatus{};
    std::map<std::uint64_t, std::uint64_t> unreadLinearFlips;

    std::array<VideoOutBuffer, VIDEO_OUT_BUFFER_NUM_MAX> buffers{};
    alignas(std::atomic_ref<std::uint64_t>::required_alignment) std::array<std::uint64_t, VIDEO_OUT_BUFFER_NUM_MAX> bufferLabels{};
    std::array<uint32_t, VIDEO_OUT_BUFFER_NUM_MAX> bufferPending{};
    std::array<BufferReuseTracker, VIDEO_OUT_BUFFER_NUM_MAX> bufferReuse;
    std::array<BufferAttributeGroup, VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX> groups{};

    bool Closed() const { return !opened || closing; }

    bool OwnLinearFlipDue(std::uint64_t vblank) const {
        return std::ranges::any_of(unreadLinearFlips, [vblank](const auto& flip) { return flip.first <= vblank && flip.second == VideoOutThreadToken(); });
    }

    std::uint64_t OutputModeRefreshRate() const {
        return !Closed() && busType == VIDEO_OUT_BUS_TYPE_MAIN && outputMode == VIDEO_OUT_OUTPUT_MODE_119_88HZ
            ? VIDEO_OUT_REFRESH_RATE_119_88HZ
            : VIDEO_OUT_REFRESH_RATE_59_94HZ;
    }

    bool FlipModeMatchesLink(int mode) const {
        return (flipMaster != nullptr) == (mode == VIDEO_OUT_FLIP_MODE_SLAVE) && (flipSlaves != 0) == (mode == VIDEO_OUT_FLIP_MODE_MASTER);
    }

    void CheckShutdown() const {
        if (shutdownToken.stop_requested()) throw ProcessShutdown{};
    }

    void CheckAlive() const {
        if (failure) std::rethrow_exception(failure);
        CheckShutdown();
    }

    std::uint64_t QueryOutputModeRefreshRate() const {
        if (Closed()) CheckShutdown();
        else CheckAlive();
        return OutputModeRefreshRate();
    }

    void Check() const {
        CheckAlive();
        if (Closed()) throw std::runtime_error("VideoOut: port is closed");
    }
};

void CountVblank_nid_no_patch(VideoOutConfig& cfg, std::uint64_t dueNanos);
void StampFlip_nid_no_patch(VideoOutConfig& cfg, std::uint64_t readyNanos, std::uint64_t vblankNanos, std::uint64_t nowNanos);
void TakeVblankForFlip_nid_no_patch(VideoOutConfig& cfg, std::uint64_t readyNanos, std::uint64_t nowNanos);

struct FlipQueue;

struct FlipCapture {
    enum State : int { Pending, Shown, NotShown };
    std::atomic<int> state = Pending;
    std::uint64_t shownClockNanos = 0;
};

struct FlipRequest final : AgcDriver::IFlipRequest, std::enable_shared_from_this<FlipRequest> {
    std::uint64_t reuseTicket = 0;
    std::shared_ptr<VideoOutConfig> cfg;
    std::shared_ptr<FlipQueue> queue;
    uint64_t generation = 0;
    std::uint32_t outputHandle = 0;
    int index = 0;
    int flipMode = 0;
    int flipRate = 0;
    int64_t flipArg = 0;
    std::uint64_t vblank = 0;
    std::uint64_t submitter = 0;
    std::uint64_t submitTsc = 0;
    std::uint64_t readyClockNanos = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    VideoOutBuffer buffer;
    BufferAttributeGroup group;
    bool groupCaptured = false;
    std::uint64_t id = 0;
    std::shared_ptr<VideoOutConfig> master;
    std::shared_ptr<FlipCapture> captor;
    std::shared_ptr<FlipCapture> capture;
    bool captured = false;
    bool replaced = false;
    bool flipped = false;
    bool reserved = false;
    bool unregistered = false;
    bool ready = false;
    bool gpuComplete = false;
    bool terminal = false;

    std::shared_ptr<AgcDriver::FrameTiming> timing;
    std::chrono::steady_clock::time_point queuedAt;

    ~FlipRequest() override;
    void GpuReached() override;
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>& frameTiming) override;
    void Fail(std::exception_ptr error) noexcept override;
    void Cancel() noexcept;
    bool ReleaseLocked() noexcept;
    void Submitted() override;
    void ReserveReuseLocked();
    void CompleteReuseLocked() noexcept;
};

struct FlipQueue {
    std::mutex mutex;
    TimedWait::Condition changed;
    std::list<std::shared_ptr<FlipRequest>> requests;
    std::atomic<std::size_t> reservations = 0;
    PresentHold hold;
    std::uint64_t nextFlipId = 0;
    std::list<std::weak_ptr<FlipRequest>> uncapturedSlaveFlips;
    std::list<std::shared_ptr<FlipRequest>> parkedSlaveFlips;
    std::exception_ptr failure;
    bool stopping = false;
};

std::shared_ptr<AgcDriver::IRenderingWait> ReachedFlipsWait_nid_no_patch(std::shared_ptr<VideoOutConfig> cfg, std::uint32_t index);
int CheckBufferSlots_nid_no_patch(const VideoOutConfig& cfg, int setIndex, int bufferIndexStart, int bufferNum);

class VideoOutDriver {
public:
    static VideoOutDriver& Get();

    VideoOutDriver();
    ~VideoOutDriver();
    void Shutdown();

    VideoOutDriver(const VideoOutDriver&) = delete;
    VideoOutDriver& operator=(const VideoOutDriver&) = delete;

    int Open(int busType);
    bool Close(int handle);
    std::shared_ptr<VideoOutConfig> GetConfig(int handle);
    std::shared_ptr<VideoOutConfig> FindConfig(int handle);
    bool IsOpen(int handle);
    bool HasConfig(int handle);
    int GetBusType(int handle);
    bool SupportsHighFrameRate();
    int GetDisplayRefreshRate();
    std::uint32_t GetDisplayResolution();

    // 0, or VIDEO_OUT_ERROR_FLIP_QUEUE_FULL when the title has VIDEO_OUT_FLIP_QUEUE_CAPACITY flips pending.
    int SubmitFlip(int handle, int index, int flipMode, int64_t flipArg);
    int SubmitEopFlip(int handle, int index, int flipMode, int64_t flipArg, std::uint32_t* token);
    int SetFlipMaster(int handle, int masterHandle);
    int ClearFlipMaster(int handle);

private:
    bool close(int handle);
    void presentLoop(std::stop_token token, std::promise<void>& started);
    void vblankLoop(std::stop_token token);
    void vblankEnd(std::uint64_t tick, std::chrono::steady_clock::time_point due);
    void updateDisplayRefreshRate();
    void processFlip(FlipRequest& req);
    void parkSlaveFlip(std::shared_ptr<FlipRequest> req);
    void settleCapturedFlips(FlipRequest& captor);
    void settleParkedFlips();
    void completeSlaveFlip(FlipRequest& req, bool shown);
    void finishFlipLocked(FlipRequest& req);
    std::optional<AgcDriver::DisplayBuffer> overlayPlane();
    void triggerEvents(VideoOutConfig& cfg, int eventKind, void* triggerData);
    void pollHostHdr();

    std::mutex mutex;
    std::mutex shutdownMutex;
    bool stopped = false;
    std::array<std::shared_ptr<VideoOutConfig>, VIDEO_OUT_NUM_MAX> contexts;
    std::array<std::shared_ptr<AgcDriver::IVideoOutput>, VIDEO_OUT_NUM_MAX> outputs;
    std::shared_ptr<FlipQueue> flipQueue = std::make_shared<FlipQueue>();

#ifndef __EMSCRIPTEN__
    DisplayWindow window;
    HostHdrProbe hdrProbe;
#endif
    std::uint64_t hdrGeneration = 0;
    std::atomic<int> displayRefreshRate{0};
    std::atomic<std::uint32_t> displayResolution{VIDEO_OUT_RESOLUTION_1080P};
    std::optional<HostDisplayMode> knownDisplayMode;

    std::jthread presentThread;
    std::jthread vblankThread;
};

#endif
