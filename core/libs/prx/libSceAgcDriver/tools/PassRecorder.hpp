#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSRECORDER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSRECORDER_HPP

#include "PassStream.hpp"
#include "WordCloseness.hpp"
#include "prx/libSceAgcDriver/Execution/include/PacketObserver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

using MemoryRuns = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

std::uint64_t ContentHash(const std::byte* bytes, std::size_t size);

struct PassRecorderTotals {
    std::uint64_t entries = 0;
    std::uint64_t changedPages = 0;
    std::uint64_t unattributedPages = 0;
    std::uint64_t skipped = 0;
    std::uint64_t compared = 0;
    std::uint64_t apart = 0;
    std::size_t frames = 0;
};

class PassRecorder final : public IPacketObserver {
public:
    PassRecorder(const std::filesystem::path& directory, MemoryRuns captured);
    PassRecorder(const PassRecorder&) = delete;
    PassRecorder& operator=(const PassRecorder&) = delete;

    void SendTo(PassStream stream);
    void CompareWith(PassStream stream);
    void RegisterProgram(std::uint64_t header);
    void Start();
    void BeforePacket(const ObservedPacket& packet) override;
    void AfterWork(std::uint32_t queue, WorkOutcome outcome) override;
    void EndSubmission(std::uint32_t queue, std::uint64_t serial) override;
    void Write(std::string_view cause, const MemoryRuns& written, const std::function<void()>& write);
    PassRecorderTotals Finish();

private:
    class Step {
    public:
        void Acquire();
        void Release();

    private:
        std::mutex mutex;
        std::condition_variable freed;
        std::uint64_t issued = 0;
        std::uint64_t serving = 0;
    };

    struct Turn {
        explicit Turn(Step& taken) : step(taken) { step.Acquire(); }
        ~Turn() { step.Release(); }
        Turn(const Turn&) = delete;
        Turn& operator=(const Turn&) = delete;

        Step& step;
    };

    struct Range {
        std::uint64_t begin;
        std::uint64_t end;
        std::size_t firstPage;
    };

    struct PageChange {
        std::uint64_t address;
        std::uint64_t before;
        std::uint64_t after;
    };

    struct Program {
        std::uint32_t bytes;
        std::uint32_t type;
        std::uint64_t hash;
    };

    using RegisterValues = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    using StagePrograms = std::vector<std::pair<std::string_view, std::uint64_t>>;

    struct Pass {
        std::string id;
        std::string_view kind;
        std::size_t last = 0;
        std::uint64_t work = 0;
        std::uint64_t empty = 0;
        std::uint64_t skipped = 0;
        std::map<std::pair<std::string_view, std::uint64_t>, std::uint64_t> programs;
        RegisterValues targets;
        MemoryRuns stores;
        std::string groups;
    };

    struct Lane {
        bool holds = false;
        std::uint64_t submissions = 0;
        std::optional<Pass> open;
    };

    Lane& laneOf(std::uint32_t queue);
    void begin(Lane& lane, const ObservedPacket& packet, std::string_view kind);
    void end(std::uint32_t queue, Lane& lane);
    void release(Lane& lane);
    void addWork(Lane& lane, const StagePrograms& stages);
    void addStores(Lane& lane, const ObservedPacket& packet, std::span<const Pm4::PacketStore> stores);
    void writeEntry(const std::string& entry, const std::vector<PageChange>& changes);
    void keepShadow(const std::vector<MemoryRuns>& perRange);
    MemoryRuns pagesOf(const std::vector<PageChange>& changes, const MemoryRuns& runs) const;
    void send(const std::string& pass, const MemoryRuns& pages);
    std::string compareWithReference(const std::string& pass, const std::vector<PageChange>& changes);
    std::byte* shadowOf(std::uint64_t address, std::uint64_t bytes);
    std::uint64_t& knownDigest(std::uint64_t address);
    std::pair<std::uint64_t, std::uint64_t> pageAround(std::uint64_t address) const;

    void flush() const;
    std::vector<PageChange> scan(bool whole);
    std::vector<PageChange> compare(const std::vector<MemoryRuns>& perRange);
    std::uint64_t digestOf(std::uint64_t begin, std::uint64_t end) const;
    void maskClocks(std::uint64_t begin, std::span<std::byte> bytes) const;
    std::pair<std::uint64_t, std::uint64_t> pageSpan(const Range& range, std::uint64_t page) const;
    const Range* rangeOf(std::uint64_t address, std::uint64_t bytes) const;
    void noteStore(std::uint64_t address, std::uint64_t bytes, bool clock);
    std::string gpuOnly();
    StagePrograms graphicsPrograms(const Registers& shader, const Registers& context);
    std::string programList(const Pass& pass);
    std::string dispatchGroups(const ObservedPacket& packet) const;

    std::vector<Range> ranges;
    std::vector<std::uint64_t> digests;
    std::uint64_t since = 0;
    std::map<std::uint64_t, std::uint64_t> clocks;
    MemoryRuns remasked;
    MemoryRuns ownedByGpu;
    Step step;
    std::atomic<bool> stopped{true};
    std::mutex lanesMutex;
    std::map<std::uint32_t, Lane> lanes;
    std::mutex programsMutex;
    std::map<std::uint64_t, Program> programs;
    std::optional<PassStream> outgoing;
    std::optional<PassStream> reference;
    std::vector<std::vector<std::byte>> shadow;
    std::ofstream passes;
    std::ofstream pages;
    std::uint64_t writes = 0;
    PassRecorderTotals totals;
};

}

#endif
