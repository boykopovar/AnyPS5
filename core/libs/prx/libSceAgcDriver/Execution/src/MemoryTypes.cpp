#include "prx/libSceAgcDriver/Execution/include/MemoryTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>

namespace AgcDriver::MemoryTypes {

namespace {

constexpr std::uint64_t PageBytes = 4096;
constexpr std::uint64_t PagesPerBlock = 64;
constexpr std::uint64_t BlockBytes = PageBytes * PagesPerBlock;

struct BlockMasks {
    std::uint64_t cpu = 0;
    std::uint64_t gpu = 0;
    std::uint64_t cpuAfterGpu = 0;
    std::uint64_t unproven = 0;
};

struct Ledger {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, BlockMasks> blocks;
};

Ledger& Pages() {
    static auto* ledger = new Ledger;
    return *ledger;
}

std::atomic<bool> incomplete{false};

using Spans = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

Spans merged(Spans spans) {
    std::sort(spans.begin(), spans.end());
    Spans out;
    for (const auto& [begin, end] : spans) {
        if (!out.empty() && begin <= out.back().second) out.back().second = std::max(out.back().second, end);
        else out.emplace_back(begin, end);
    }
    return out;
}

std::uint64_t length(const Spans& spans) {
    std::uint64_t total = 0;
    for (const auto& [begin, end] : spans) total += end - begin;
    return total;
}

std::uint64_t overlap(const Spans& left, const Spans& right) {
    std::uint64_t total = 0;
    std::size_t a = 0;
    std::size_t b = 0;
    while (a < left.size() && b < right.size()) {
        const auto begin = std::max(left[a].first, right[b].first);
        const auto end = std::min(left[a].second, right[b].second);
        if (begin < end) total += end - begin;
        if (left[a].second < right[b].second) ++a;
        else ++b;
    }
    return total;
}

struct Run {
    std::uint64_t begin;
    std::uint64_t end;
    bool cpu;
    bool gpu;
    bool cpuAfterGpu;
    bool unproven;
};

std::vector<Run> snapshotRuns(bool& partial) {
    std::vector<std::pair<std::uint64_t, BlockMasks>> blocks;
    {
        auto& ledger = Pages();
        std::lock_guard lock(ledger.mutex);
        blocks.assign(ledger.blocks.begin(), ledger.blocks.end());
        partial = incomplete.load(std::memory_order_relaxed);
    }
    std::sort(blocks.begin(), blocks.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
    std::vector<Run> runs;
    for (const auto& [block, masks] : blocks) {
        for (std::uint64_t page = 0; page < PagesPerBlock; ++page) {
            const bool cpu = ((masks.cpu >> page) & 1u) != 0;
            const bool gpu = ((masks.gpu >> page) & 1u) != 0;
            const bool after = ((masks.cpuAfterGpu >> page) & 1u) != 0;
            const bool unproven = !cpu && ((masks.unproven >> page) & 1u) != 0;
            if (!cpu && !gpu && !unproven) continue;
            const auto begin = block * BlockBytes + page * PageBytes;
            if (!runs.empty() && runs.back().end == begin && runs.back().cpu == cpu && runs.back().gpu == gpu && runs.back().cpuAfterGpu == after && runs.back().unproven == unproven) runs.back().end = begin + PageBytes;
            else runs.push_back({begin, begin + PageBytes, cpu, gpu, after, unproven});
        }
    }
    return runs;
}

void noteHook(GuestMemory::WriterSource source, std::uint64_t address, std::size_t bytes) {
    Note(source, address, bytes);
}

double mib(std::uint64_t bytes) {
    return static_cast<double>(bytes) / 1048576.0;
}

double percent(std::uint64_t part, std::uint64_t whole) {
    return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
}

}

std::vector<TypedPiece> Of(std::uint64_t address, std::size_t bytes) {
    std::vector<TypedPiece> pieces;
    if (bytes == 0 || bytes > UINTPTR_MAX - address) return pieces;
    const auto limit = static_cast<std::uintptr_t>(address + bytes);
    auto cursor = static_cast<std::uintptr_t>(address);
    while (cursor < limit) {
        std::uintptr_t start = 0;
        std::uintptr_t end = 0;
        std::uint64_t offset = 0;
        int type = 0;
        if (!DirectMemoryTypeOf_nid_no_patch(cursor, limit, &start, &end, &offset, &type) || end <= cursor) break;
        const auto begin = std::max(cursor, start);
        const auto stop = std::min(limit, end);
        if (begin >= stop) break;
        pieces.push_back({begin, stop, offset + (begin - start), type});
        cursor = stop;
    }
    return pieces;
}

std::vector<std::pair<int, std::uint64_t>> AllocatedByType() {
    std::array<int, 64> types{};
    std::array<std::uint64_t, 64> bytes{};
    std::size_t count = 0;
    std::vector<std::pair<int, std::uint64_t>> totals;
    if (!DirectMemoryTypeTotals_nid_no_patch(types.data(), bytes.data(), types.size(), &count)) count = 0;
    for (std::size_t index = 0; index < std::min(count, types.size()); ++index) totals.emplace_back(types[index], bytes[index]);
    return totals;
}

void Note(GuestMemory::WriterSource source, std::uint64_t address, std::size_t bytes) noexcept try {
    if (bytes == 0 || bytes > UINT64_MAX - address) return;
    const auto first = address / PageBytes;
    const auto last = (address + bytes - 1) / PageBytes;
    auto& ledger = Pages();
    std::lock_guard lock(ledger.mutex);
    try {
        for (auto page = first; page <= last;) {
            const auto block = page / PagesPerBlock;
            const auto from = page % PagesPerBlock;
            const auto to = std::min<std::uint64_t>(PagesPerBlock - 1, from + (last - page));
            const auto span = to - from + 1;
            const auto mask = (span == PagesPerBlock ? ~std::uint64_t{0} : ((std::uint64_t{1} << span) - 1)) << from;
            auto& masks = ledger.blocks[block];
            if (source == GuestMemory::WriterSource::Cpu) {
                masks.cpu |= mask;
                masks.cpuAfterGpu |= mask & masks.gpu;
            } else if (source == GuestMemory::WriterSource::Gpu) {
                masks.gpu |= mask;
            } else {
                masks.unproven |= mask;
            }
            page += span;
        }
    } catch (const std::bad_alloc&) {
        incomplete.store(true, std::memory_order_relaxed);
    }
} catch (const std::bad_alloc&) {
    incomplete.store(true, std::memory_order_relaxed);
}

void Forget() {
    auto& ledger = Pages();
    std::lock_guard lock(ledger.mutex);
    ledger.blocks.clear();
    incomplete.store(false, std::memory_order_relaxed);
}

Summary Summarize(const Lookup& lookup, const Allocated& allocated) {
    std::map<int, std::array<Spans, 4>> physical;
    Summary summary;
    for (const auto& run : snapshotRuns(summary.incomplete)) {
        std::uint64_t typed = 0;
        for (const auto& piece : lookup(run.begin, static_cast<std::size_t>(run.end - run.begin))) {
            const auto bytes = piece.end - piece.begin;
            typed += bytes;
            auto& spans = physical[piece.type];
            if (run.cpu) spans[0].emplace_back(piece.physical, piece.physical + bytes);
            if (run.gpu) spans[1].emplace_back(piece.physical, piece.physical + bytes);
            if (run.cpuAfterGpu) spans[2].emplace_back(piece.physical, piece.physical + bytes);
            if (run.unproven) spans[3].emplace_back(piece.physical, piece.physical + bytes);
        }
        const auto outside = run.end - run.begin - std::min(typed, run.end - run.begin);
        if (run.cpu) summary.outsideCpu += outside;
        if (run.gpu) summary.outsideGpu += outside;
        if (run.unproven) summary.outsideUnproven += outside;
    }
    std::map<int, TypeTotal> totals;
    for (const auto& [type, bytes] : allocated()) {
        totals[type].type = type;
        totals[type].allocated = bytes;
    }
    for (auto& [type, spans] : physical) {
        const auto cpu = merged(std::move(spans[0]));
        const auto gpu = merged(std::move(spans[1]));
        auto& total = totals[type];
        total.type = type;
        total.cpu = length(cpu);
        total.gpu = length(gpu);
        total.both = overlap(cpu, gpu);
        total.cpuAfterGpu = length(merged(std::move(spans[2])));
        const auto unproven = merged(std::move(spans[3]));
        total.unproven = length(unproven) - overlap(unproven, cpu);
        auto written = cpu;
        written.insert(written.end(), unproven.begin(), unproven.end());
        total.gpuOnly = total.gpu - overlap(gpu, merged(std::move(written)));
    }
    for (const auto& [type, total] : totals) summary.types.push_back(total);
    return summary;
}

Summary Summarize() {
    return Summarize(&Of, &AllocatedByType);
}

std::string Format(const Summary& summary) {
    std::string text = "[memtype]";
    char part[384];
    const char* separator = " ";
    for (const auto& total : summary.types) {
        std::snprintf(part, sizeof(part), "%stype %d: allocated %.1f MiB, cpu wrote %.1f (%.1f %%), gpu wrote %.1f (%.1f %%), both %.1f (%.1f %%), cpu after gpu %.1f (%.1f %%), cpu unproven %.1f (%.1f %%), gpu only %.1f (%.1f %%)", separator, total.type, mib(total.allocated), mib(total.cpu), percent(total.cpu, total.allocated), mib(total.gpu), percent(total.gpu, total.allocated), mib(total.both), percent(total.both, total.allocated), mib(total.cpuAfterGpu), percent(total.cpuAfterGpu, total.allocated), mib(total.unproven), percent(total.unproven, total.allocated), mib(total.gpuOnly), percent(total.gpuOnly, total.allocated));
        text += part;
        separator = "; ";
    }
    std::snprintf(part, sizeof(part), "%soutside direct memory: cpu %.1f MiB, gpu %.1f MiB, cpu unproven %.1f MiB", separator, mib(summary.outsideCpu), mib(summary.outsideGpu), mib(summary.outsideUnproven));
    text += part;
    if (summary.incomplete) text += "; incomplete: out of memory while recording writes";
    return text;
}

bool Report(const Lookup& lookup, const Allocated& allocated) noexcept {
    try {
        return std::fprintf(stderr, "%s\n", Format(Summarize(lookup, allocated)).c_str()) >= 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[memtype] report skipped: %s\n", error.what());
        return false;
    }
}

bool Traced() {
    static const bool traced = std::getenv("APS5_TRACE_MEMTYPE") != nullptr;
    return traced;
}

void Install() {
#ifdef _WIN32
    if (Traced()) GuestMemory::SetWriterHook(&noteHook);
#endif
}

void ReportPeriodically() {
#ifdef _WIN32
    if (!Traced()) return;
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    static std::atomic<std::int64_t> lastReport{0};
    auto last = lastReport.load(std::memory_order_relaxed);
    if (last == 0) {
        lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed);
        return;
    }
    if (now - last < 10000 || !lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    Report(&Of, &AllocatedByType);
#endif
}

}
