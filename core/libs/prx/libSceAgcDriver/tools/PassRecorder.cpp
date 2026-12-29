#include "PassRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "SceShaders.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <future>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace AgcDriver {

namespace {

constexpr std::uint64_t PageBytes = GuestMemory::DigestPageBytes;
constexpr std::uint64_t PiecePages = 256;
constexpr std::uint64_t WordBytes = 4;
constexpr std::uint64_t CopyPassBytes = PageBytes;
constexpr std::chrono::milliseconds FailureInterval{100};

constexpr std::uint32_t TargetMask = 0x08e;
constexpr std::uint32_t DepthControl = 0x200;
constexpr std::uint32_t ShaderStages = 0x2d5;
constexpr std::array<std::uint32_t, 5> ColorRegisters{0x318, 0x31b, 0x31c, 0x31d, 0x325};
constexpr std::array<std::uint32_t, 4> ColorExtensions{0x390, 0x3a8, 0x3b0, 0x3b8};
constexpr std::array<std::uint32_t, 14> DepthRegisters{0x002, 0x005, 0x007, 0x010, 0x011, 0x012, 0x013, 0x014, 0x015, 0x01a, 0x01b, 0x01c, 0x01d, 0x01e};

void rethrow(const std::exception_ptr& failure) {
    if (failure) std::rethrow_exception(failure);
}

std::string hexadecimal(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::string digestText(std::span<const std::uint64_t> words) {
    const auto bytes = std::as_bytes(words);
    return hexadecimal(GuestMemory::PageDigest(bytes.data(), bytes.size()));
}

template <class Pairs>
std::string pairList(const Pairs& pairs) {
    std::string text = "[";
    for (const auto& [first, second] : pairs) text += (text.size() == 1 ? "[" : ",[") + std::to_string(first) + "," + std::to_string(second) + "]";
    return text + "]";
}

std::string wordList(std::span<const std::uint32_t> words) {
    std::string text = "[";
    for (const auto word : words) text += (text.size() == 1 ? "" : ",") + std::to_string(word);
    return text + "]";
}

std::uint32_t valueOf(const Registers& registers, std::uint32_t offset) {
    const auto found = registers.find(offset);
    return found == registers.end() ? 0u : found->second;
}

std::uint64_t programAddress(const Registers& shader, std::uint32_t low) {
    return (static_cast<std::uint64_t>(valueOf(shader, low)) << 8u) | (static_cast<std::uint64_t>(valueOf(shader, low + 1u) & 0xffu) << 40u);
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> boundTargets(const Registers& context) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> targets;
    const auto add = [&](std::uint32_t offset) {
        if (const auto found = context.find(offset); found != context.end()) targets.emplace_back(offset, found->second);
    };
    const auto mask = valueOf(context, TargetMask);
    for (std::uint32_t slot = 0; slot < 8; ++slot) {
        if (((mask >> (4u * slot)) & 0xfu) == 0) continue;
        for (const auto offset : ColorRegisters) add(offset + 0xfu * slot);
        for (const auto offset : ColorExtensions) add(offset + slot);
    }
    if ((valueOf(context, DepthControl) & 3u) != 0) {
        for (const auto offset : DepthRegisters) add(offset);
    }
    return targets;
}

bool waits(std::uint32_t header) {
    const auto opcode = (header >> 8u) & 0xffu;
    return header == RenderingWaitPacketHeader || opcode == 0x3c || opcode == 0x93 || opcode == 0x39;
}

bool storesClock(std::span<const std::uint32_t> packet) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if (opcode == 0x49) return (packet[2] >> 29u) >= 3u;
    return opcode == 0x40 && Pm4::CopyDataSource(packet) == Pm4::CopyDataGpuClockSource;
}

template <class Work>
void inParallel(std::size_t count, const Work& work) {
    const auto width = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), count);
    if (width <= 1) {
        for (std::size_t index = 0; index < count; ++index) work(index);
        return;
    }
    std::atomic<std::size_t> next{0};
    std::vector<std::future<void>> workers;
    for (std::size_t worker = 0; worker < width; ++worker) {
        workers.push_back(std::async(std::launch::async, [&] {
            for (auto index = next.fetch_add(1); index < count; index = next.fetch_add(1)) work(index);
        }));
    }
    for (auto& worker : workers) worker.get();
}

MemoryRuns merged(MemoryRuns runs) {
    std::sort(runs.begin(), runs.end());
    MemoryRuns result;
    for (const auto& [begin, end] : runs) {
        if (begin >= end) continue;
        if (!result.empty() && begin <= result.back().second) result.back().second = std::max(result.back().second, end);
        else result.emplace_back(begin, end);
    }
    return result;
}

std::ofstream create(const std::filesystem::path& path, std::ios::openmode mode = std::ios::out) {
    std::ofstream file(path, mode | std::ios::trunc);
    if (!file.is_open()) throw std::runtime_error("pass record: cannot create " + path.string());
    return file;
}

void requireWritten(std::ofstream& file, const char* name) {
    file.flush();
    if (!file.good()) throw std::runtime_error(std::string("pass record: cannot write ") + name);
}

}

void PassRecorder::Step::Acquire() {
    std::unique_lock lock(mutex);
    const auto ticket = issued++;
    while (serving != ticket) {
        if (freed.wait_for(lock, FailureInterval) == std::cv_status::no_timeout) continue;
        lock.unlock();
        AgcDriverCheckFailure_nid_postfix();
        lock.lock();
    }
}

void PassRecorder::Step::Release() {
    {
        std::lock_guard lock(mutex);
        ++serving;
    }
    freed.notify_all();
}

std::uint64_t ContentHash(const std::byte* bytes, std::size_t size) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (std::size_t index = 0; index < size; ++index) {
        hash ^= std::to_integer<std::uint64_t>(bytes[index]);
        hash *= 0x100000001b3ull;
    }
    return hash;
}

PassRecorder::PassRecorder(const std::filesystem::path& directory, MemoryRuns captured) {
    std::size_t firstPage = 0;
    for (const auto& [first, last] : merged(std::move(captured))) {
        ranges.push_back({first, last, firstPage});
        firstPage += GuestMemory::DigestPages(first, static_cast<std::size_t>(last - first));
    }
    digests.resize(firstPage);
    std::filesystem::create_directories(directory);
    passes = create(directory / "passes.jsonl");
    pages = create(directory / "pages.bin", std::ios::out | std::ios::binary);
}

const PassRecorder::Range* PassRecorder::rangeOf(std::uint64_t address, std::uint64_t bytes) const {
    const auto next = std::upper_bound(ranges.begin(), ranges.end(), address, [](std::uint64_t value, const Range& range) { return value < range.begin; });
    if (next == ranges.begin()) return nullptr;
    const auto& range = *std::prev(next);
    return address < range.end && bytes <= range.end - address ? &range : nullptr;
}

std::pair<std::uint64_t, std::uint64_t> PassRecorder::pageSpan(const Range& range, std::uint64_t page) const {
    const auto first = (range.begin & ~(PageBytes - 1)) + page * PageBytes;
    return {std::max(first, range.begin), std::min(first + PageBytes, range.end)};
}

void PassRecorder::SendTo(PassStream stream) {
    outgoing.emplace(std::move(stream));
}

void PassRecorder::CompareWith(PassStream stream) {
    reference.emplace(std::move(stream));
}

std::byte* PassRecorder::shadowOf(std::uint64_t address, std::uint64_t bytes) {
    const auto* const range = rangeOf(address, bytes);
    if (range == nullptr) throw std::runtime_error("pass record: the reference names memory outside the capture");
    return shadow[static_cast<std::size_t>(range - ranges.data())].data() + static_cast<std::size_t>(address - range->begin);
}

std::uint64_t& PassRecorder::knownDigest(std::uint64_t address) {
    const auto* const range = rangeOf(address, 1);
    return digests[range->firstPage + static_cast<std::size_t>((address - (range->begin & ~(PageBytes - 1))) / PageBytes)];
}

std::pair<std::uint64_t, std::uint64_t> PassRecorder::pageAround(std::uint64_t address) const {
    const auto* const range = rangeOf(address, 1);
    const auto page = address & ~(PageBytes - 1);
    return {std::max(page, range->begin), std::min(page + PageBytes, range->end)};
}

void PassRecorder::keepShadow(const std::vector<MemoryRuns>& perRange) {
    if (shadow.empty()) return;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        for (const auto& [first, last] : perRange[index]) std::memcpy(shadow[index].data() + static_cast<std::size_t>(first - ranges[index].begin), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first)), static_cast<std::size_t>(last - first));
    }
}

MemoryRuns PassRecorder::pagesOf(const std::vector<PageChange>& changes, const MemoryRuns& runs) const {
    MemoryRuns pages;
    for (const auto& change : changes) pages.push_back(pageAround(change.address));
    for (const auto& [first, last] : runs) {
        if (rangeOf(first, last - first) == nullptr) continue;
        for (auto at = first; at < last; at = pages.back().second) pages.push_back(pageAround(at));
    }
    std::ranges::sort(pages);
    pages.erase(std::ranges::unique(pages).begin(), pages.end());
    return pages;
}

void PassRecorder::send(const std::string& pass, const MemoryRuns& pages) {
    StreamedPass changed;
    for (const auto& [first, last] : pages) {
        auto* const sent = shadowOf(first, last - first);
        const auto* const held = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(first));
        for (std::uint64_t at = 0; at < last - first; at += WordBytes) {
            const auto bytes = static_cast<std::size_t>(std::min(WordBytes, last - first - at));
            std::array<std::byte, WordBytes> word;
            std::memcpy(word.data(), held + at, bytes);
            if (std::memcmp(sent + at, word.data(), bytes) == 0) continue;
            std::memcpy(sent + at, word.data(), bytes);
            if (changed.runs.empty() || changed.runs.back().address + changed.runs.back().bytes != first + at) changed.runs.push_back({first + at, 0});
            changed.runs.back().bytes += bytes;
            changed.bytes.insert(changed.bytes.end(), word.begin(), word.begin() + static_cast<std::ptrdiff_t>(bytes));
        }
    }
    outgoing->Send(pass, changed);
}

std::string PassRecorder::compareWithReference(const std::string& pass, const std::vector<PageChange>& changes) {
    const auto received = reference->Take(pass);
    MemoryRuns runs;
    std::size_t taken = 0;
    for (const auto& run : received.runs) {
        std::memcpy(shadowOf(run.address, run.bytes), received.bytes.data() + taken, static_cast<std::size_t>(run.bytes));
        taken += static_cast<std::size_t>(run.bytes);
        runs.emplace_back(run.address, run.address + run.bytes);
    }
    const auto touched = pagesOf(changes, runs);
    std::vector<WordCloseness> results(touched.size());
    inParallel(touched.size(), [&](std::size_t index) {
        const auto [first, last] = touched[index];
        const auto bytes = static_cast<std::size_t>(last - first);
        const auto* const wanted = shadowOf(first, bytes);
        auto* const held = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(first));
        std::array<std::byte, PageBytes> expected;
        std::array<std::byte, PageBytes> found;
        std::memcpy(expected.data(), wanted, bytes);
        std::memcpy(found.data(), held, bytes);
        maskClocks(first, std::span(expected).first(bytes));
        maskClocks(first, std::span(found).first(bytes));
        results[index] = CompareWords(std::span(expected).first(bytes), std::span(found).first(bytes));
        if (std::memcmp(held, wanted, bytes) == 0) return;
        AgcDriverPrepareCommandWrite_nid_no_patch(first, bytes);
        std::memcpy(held, wanted, bytes);
        knownDigest(first) = digestOf(first, last);
    });
    WordCloseness total;
    std::map<std::string_view, std::uint64_t> formats;
    for (const auto& result : results) {
        total.same += result.same;
        total.rounding += result.rounding;
        total.minor += result.minor;
        total.major += result.major;
        total.higher += result.higher;
        if (result.Words() != result.same) ++formats[result.format];
    }
    ++totals.compared;
    if (total.minor + total.major != 0) ++totals.apart;
    const auto apart = total.rounding + total.minor + total.major;
    std::string text = ",\"compared\":{\"same\":" + std::to_string(total.same) + ",\"rounding\":" + std::to_string(total.rounding) + ",\"minor\":" + std::to_string(total.minor) + ",\"major\":" + std::to_string(total.major);
    if (apart != 0) {
        char higher[32];
        std::snprintf(higher, sizeof(higher), "%.6f", total.higher / static_cast<double>(apart));
        text += std::string(",\"higher\":") + higher + ",\"pages\":{";
        bool listed = false;
        for (const auto& [format, count] : formats) {
            text += std::string(listed ? "," : "") + "\"" + std::string(format) + "\":" + std::to_string(count);
            listed = true;
        }
        text += "}";
    }
    return text + "}";
}

void PassRecorder::RegisterProgram(std::uint64_t header) {
    if (rangeOf(header, sizeof(Shader)) == nullptr) return;
    Shader fields{};
    std::memcpy(&fields, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(header)), sizeof(fields));
    const auto code = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(const_cast<const void*>(fields.code)));
    if (fields.shader_size == 0 || rangeOf(code, fields.shader_size) == nullptr) return;
    const auto hash = ContentHash(reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(code)), fields.shader_size);
    std::lock_guard lock(programsMutex);
    programs.insert_or_assign(code, Program{fields.shader_size, fields.type, hash});
}

void PassRecorder::Start() {
    flush();
    std::uint64_t bytes = 0;
    for (const auto& range : ranges) bytes += range.end - range.begin;
    static_cast<void>(scan(true));
    if (reference || outgoing) {
        for (const auto& range : ranges) {
            const auto* const data = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(range.begin));
            shadow.emplace_back(data, data + (range.end - range.begin));
        }
    }
    passes << "{\"kind\":\"start\",\"version\":1,\"page_bytes\":" << PageBytes << ",\"ranges\":" << ranges.size() << ",\"range_bytes\":" << bytes << ",\"range_pages\":" << digests.size() << ",\"digest\":\"" << digestText(digests) << "\"}\n";
    requireWritten(passes, "passes.jsonl");
    stopped.store(false, std::memory_order_release);
}

PassRecorder::Lane& PassRecorder::laneOf(std::uint32_t queue) {
    std::lock_guard lock(lanesMutex);
    return lanes[queue];
}

void PassRecorder::release(Lane& lane) {
    if (!std::exchange(lane.holds, false)) return;
    step.Release();
}

void PassRecorder::BeforePacket(const ObservedPacket& packet) {
    if (stopped.load(std::memory_order_acquire)) return;
    auto& lane = laneOf(packet.queue);
    const auto header = packet.words[0];
    const auto opcode = (header >> 8u) & 0xffu;
    if (!lane.holds) {
        if (!packet.flips && waits(header)) return;
        step.Acquire();
        lane.holds = true;
        if (stopped.load(std::memory_order_acquire)) return release(lane);
    }
    const auto stores = Pm4::DecodeStores(packet.words);
    if (packet.flips) {
        end(packet.queue, lane);
        begin(lane, packet, "flip");
    } else if (waits(header)) {
        end(packet.queue, lane);
        return release(lane);
    } else if (Pm4::DrawOpcode(opcode)) {
        auto targets = boundTargets(packet.state.context);
        if (!lane.open || lane.open->kind != "draw" || lane.open->targets != targets) {
            end(packet.queue, lane);
            begin(lane, packet, "draw");
            lane.open->targets = std::move(targets);
        }
        addWork(lane, graphicsPrograms(packet.state.shader, packet.state.context));
    } else if (opcode == 0x15 || opcode == 0x16) {
        end(packet.queue, lane);
        begin(lane, packet, "dispatch");
        lane.open->groups = dispatchGroups(packet);
        addWork(lane, {{"compute", programAddress(packet.state.shader, 0x20c)}});
    } else if (opcode == 0x50 && !stores.empty() && stores.front().bytes >= CopyPassBytes) {
        end(packet.queue, lane);
        begin(lane, packet, "copy");
    }
    addStores(lane, packet, stores);
    if (lane.open) lane.open->last = packet.offset;
}

void PassRecorder::AfterWork(std::uint32_t queue, WorkOutcome outcome) {
    if (stopped.load(std::memory_order_acquire)) return;
    auto& lane = laneOf(queue);
    if (!lane.open) return;
    lane.open->empty += outcome == WorkOutcome::Empty ? 1 : 0;
    lane.open->skipped += outcome == WorkOutcome::Skipped ? 1 : 0;
}

void PassRecorder::EndSubmission(std::uint32_t queue, std::uint64_t) {
    auto& lane = laneOf(queue);
    if (lane.holds) {
        end(queue, lane);
        release(lane);
    }
    ++lane.submissions;
}

void PassRecorder::begin(Lane& lane, const ObservedPacket& packet, std::string_view kind) {
    auto& pass = lane.open.emplace();
    pass.id = std::to_string(packet.queue) + "." + std::to_string(lane.submissions) + "." + std::to_string(packet.offset);
    pass.kind = kind;
    pass.last = packet.offset;
}

void PassRecorder::addWork(Lane& lane, const StagePrograms& stages) {
    auto& pass = *lane.open;
    ++pass.work;
    for (const auto& stage : stages) ++pass.programs[stage];
}

void PassRecorder::addStores(Lane& lane, const ObservedPacket& packet, std::span<const Pm4::PacketStore> stores) {
    const auto opcode = (packet.words[0] >> 8u) & 0xffu;
    if (stores.empty() && opcode != 0x47 && opcode != 0x48) return;
    if (!lane.open) begin(lane, packet, "stores");
    auto& listed = lane.open->stores;
    for (const auto& store : stores) {
        noteStore(store.address, store.bytes, storesClock(packet.words));
        if (!listed.empty() && listed.back().first + listed.back().second == store.address) listed.back().second += store.bytes;
        else listed.emplace_back(store.address, store.bytes);
    }
}

void PassRecorder::noteStore(std::uint64_t address, std::uint64_t bytes, bool clock) {
    const auto last = address + bytes;
    bool altered = clock;
    auto at = clocks.upper_bound(address);
    if (at != clocks.begin() && std::prev(at)->second > address) --at;
    while (at != clocks.end() && at->first < last) {
        const auto [maskBegin, maskEnd] = *at;
        at = clocks.erase(at);
        if (maskBegin < address) clocks.emplace(maskBegin, address);
        if (maskEnd > last) clocks.emplace(last, maskEnd);
        altered = true;
    }
    if (clock) clocks.insert_or_assign(address, last);
    if (altered) remasked.emplace_back(address, last);
}

std::string PassRecorder::dispatchGroups(const ObservedPacket& packet) const {
    if (((packet.words[0] >> 8u) & 0xffu) == 0x15) return ",\"groups\":" + wordList(packet.words.subspan(1, 3));
    const auto arguments = Pm4::DispatchArgumentAddress(packet.words, packet.state);
    std::array<std::uint32_t, 3> groups{};
    if (rangeOf(arguments, sizeof(groups)) == nullptr) return ",\"arguments\":" + std::to_string(arguments);
    std::memcpy(groups.data(), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(arguments)), sizeof(groups));
    return ",\"arguments\":" + std::to_string(arguments) + ",\"groups\":" + wordList(groups);
}

PassRecorder::StagePrograms PassRecorder::graphicsPrograms(const Registers& shader, const Registers& context) {
    const auto stages = valueOf(context, ShaderStages);
    const bool hull = (stages & 0x04u) != 0;
    const bool geometry = (stages & 0x20u) != 0;
    const bool primitives = (stages & 0x2000u) != 0;
    const auto typeAt = [&](std::uint64_t address) -> std::uint32_t {
        const auto found = programs.find(address);
        return found == programs.end() ? ~0u : found->second.type;
    };
    StagePrograms result;
    const auto add = [&](std::string_view stage, std::uint32_t low) {
        const auto address = programAddress(shader, low);
        if (address != 0) result.emplace_back(stage, address);
        return address;
    };
    std::lock_guard lock(programsMutex);
    if (hull && typeAt(add("local", 0x148)) != 3u) add("hull", 0x108);
    const auto front = add("vertex", hull || geometry || primitives ? 0x0c8u : 0x048u);
    if (geometry && typeAt(front) == 4u) add("geometry", 0x088);
    add("pixel", 0x008);
    return result;
}

std::string PassRecorder::programList(const Pass& pass) {
    std::string text = "[";
    std::lock_guard lock(programsMutex);
    for (const auto& [use, count] : pass.programs) {
        text += text.size() == 1 ? "{\"stage\":\"" : ",{\"stage\":\"";
        text += use.first;
        text += "\",\"address\":" + std::to_string(use.second) + ",\"uses\":" + std::to_string(count);
        if (const auto found = programs.find(use.second); found != programs.end()) text += ",\"hash\":\"" + hexadecimal(found->second.hash) + "\",\"bytes\":" + std::to_string(found->second.bytes);
        text += "}";
    }
    return text + "]";
}

void PassRecorder::flush() const {
    std::exception_ptr failure;
    for (const auto& range : ranges) {
        AgcDriverFlushGuestMemory_nid_no_patch(range.begin, static_cast<std::size_t>(range.end - range.begin), &failure);
        rethrow(failure);
    }
}

std::uint64_t PassRecorder::digestOf(std::uint64_t begin, std::uint64_t end) const {
    const auto* const data = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(begin));
    const auto bytes = static_cast<std::size_t>(end - begin);
    const auto next = clocks.lower_bound(end);
    if (next == clocks.begin() || std::prev(next)->second <= begin) return GuestMemory::PageDigest(data, bytes);
    std::array<std::byte, PageBytes> masked;
    std::memcpy(masked.data(), data, bytes);
    maskClocks(begin, std::span(masked).first(bytes));
    return GuestMemory::PageDigest(masked.data(), bytes);
}

void PassRecorder::maskClocks(std::uint64_t begin, std::span<std::byte> bytes) const {
    const auto end = begin + bytes.size();
    auto at = clocks.upper_bound(begin);
    if (at != clocks.begin() && std::prev(at)->second > begin) --at;
    for (; at != clocks.end() && at->first < end; ++at) {
        const auto first = std::max(at->first, begin);
        std::memset(bytes.data() + (first - begin), 0, static_cast<std::size_t>(std::min(at->second, end) - first));
    }
}

std::vector<PassRecorder::PageChange> PassRecorder::scan(bool whole) {
    std::vector<MemoryRuns> perRange(ranges.size());
    std::optional<std::uint64_t> baseline;
    std::exception_ptr failure;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto& range = ranges[index];
        std::uint64_t generation = 0;
        AgcDriverGuestMemoryChangedSince_nid_no_patch(range.begin, static_cast<std::size_t>(range.end - range.begin), since, perRange[index], &generation, &failure);
        rethrow(failure);
        if (!baseline) baseline = generation;
        if (whole) perRange[index] = {{range.begin, range.end}};
    }
    since = baseline.value_or(since);
    for (const auto& [first, last] : std::exchange(remasked, {})) {
        const auto* const range = rangeOf(first, last - first);
        if (range != nullptr) perRange[static_cast<std::size_t>(range - ranges.data())].emplace_back(first, last);
    }
    return compare(perRange);
}

std::vector<PassRecorder::PageChange> PassRecorder::compare(const std::vector<MemoryRuns>& perRange) {
    struct Piece {
        const Range* range;
        std::uint64_t first;
        std::uint64_t last;
    };
    std::vector<Piece> pieces;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto& range = ranges[index];
        const auto base = range.begin & ~(PageBytes - 1);
        MemoryRuns listed;
        for (const auto& [first, last] : perRange[index]) {
            if (first < last) listed.emplace_back((first - base) / PageBytes, (last - 1 - base) / PageBytes + 1);
        }
        for (const auto& [first, last] : merged(std::move(listed))) {
            for (auto page = first; page < last; page += PiecePages) pieces.push_back({&range, page, std::min(last, page + PiecePages)});
        }
    }
    std::vector<std::vector<PageChange>> found(pieces.size());
    inParallel(pieces.size(), [&](std::size_t index) {
        const auto& piece = pieces[index];
        for (auto page = piece.first; page < piece.last; ++page) {
            const auto [first, last] = pageSpan(*piece.range, page);
            const auto digest = digestOf(first, last);
            auto& known = digests[piece.range->firstPage + static_cast<std::size_t>(page)];
            if (known == digest) continue;
            found[index].push_back({first, known, digest});
            known = digest;
        }
    });
    std::vector<PageChange> changes;
    for (const auto& part : found) changes.insert(changes.end(), part.begin(), part.end());
    return changes;
}

std::string PassRecorder::gpuOnly() {
    if (ranges.empty()) return {};
    MemoryRuns owned;
    std::exception_ptr failure;
    AgcDriverGpuOwnedRanges_nid_no_patch(ranges.front().begin, static_cast<std::size_t>(ranges.back().end - ranges.front().begin), owned, &failure);
    rethrow(failure);
    if (owned == ownedByGpu) return {};
    ownedByGpu = std::move(owned);
    return ",\"gpu_only\":" + pairList(ownedByGpu);
}

void PassRecorder::writeEntry(const std::string& entry, const std::vector<PageChange>& changes) {
    static_assert(sizeof(PageChange) == 24);
    std::vector<std::uint64_t> left;
    for (const auto& change : changes) left.insert(left.end(), {change.address, change.after});
    passes << entry << ",\"pages\":" << changes.size() << ",\"digest\":\"" << digestText(left) << "\"}\n";
    const auto bytes = std::as_bytes(std::span(changes));
    pages.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ++totals.entries;
    totals.changedPages += changes.size();
}

void PassRecorder::end(std::uint32_t queue, Lane& lane) {
    if (!lane.open) return;
    const auto pass = std::move(*lane.open);
    lane.open.reset();
    std::exception_ptr failure;
    AgcDriverFinishObservedWork_nid_no_patch(queue, &failure);
    rethrow(failure);
    flush();
    const auto masks = remasked;
    const auto changes = scan(false);
    std::string entry = "{\"pass\":\"" + pass.id + "\",\"kind\":\"";
    entry += pass.kind;
    entry += "\",\"frame\":" + std::to_string(totals.frames) + ",\"last\":" + std::to_string(pass.last);
    if (pass.work != 0) entry += ",\"work\":" + std::to_string(pass.work) + ",\"empty\":" + std::to_string(pass.empty) + ",\"skipped\":" + std::to_string(pass.skipped) + ",\"programs\":" + programList(pass);
    entry += pass.groups;
    if (pass.kind == "draw") entry += ",\"targets\":" + pairList(pass.targets);
    if (!pass.stores.empty()) entry += ",\"stores\":" + pairList(pass.stores);
    entry += gpuOnly();
    if (outgoing) send(pass.id, pagesOf(changes, masks));
    if (reference) entry += compareWithReference(pass.id, changes);
    writeEntry(entry, changes);
    totals.skipped += pass.skipped;
    if (pass.kind == "flip") ++totals.frames;
}

void PassRecorder::Write(std::string_view cause, const MemoryRuns& written, const std::function<void()>& write) {
    if (stopped.load(std::memory_order_acquire)) return write();
    const Turn turn{step};
    write();
    if (stopped.load(std::memory_order_acquire)) return;
    std::vector<MemoryRuns> perRange(ranges.size());
    for (const auto& run : written) {
        noteStore(run.first, run.second - run.first, false);
        for (auto range = std::partition_point(ranges.begin(), ranges.end(), [&](const Range& candidate) { return candidate.end <= run.first; }); range != ranges.end() && range->begin < run.second; ++range) {
            perRange[static_cast<std::size_t>(range - ranges.begin())].emplace_back(std::max(run.first, range->begin), std::min(run.second, range->end));
        }
    }
    const auto changes = compare(perRange);
    keepShadow(perRange);
    std::string entry = "{\"pass\":\"cpu." + std::to_string(writes++) + "\",\"kind\":\"cpu\",\"cause\":\"";
    entry += cause;
    writeEntry(entry + "\",\"frame\":" + std::to_string(totals.frames), changes);
}

PassRecorderTotals PassRecorder::Finish() {
    const Turn turn{step};
    if (reference) reference->End();
    flush();
    totals.unattributedPages = scan(true).size();
    MemoryRuns masks;
    for (const auto& [begin, last] : clocks) masks.emplace_back(begin, last - begin);
    passes << "{\"kind\":\"end\",\"frames\":" << totals.frames << ",\"entries\":" << totals.entries << ",\"changed_pages\":" << totals.changedPages << ",\"skipped\":" << totals.skipped << ",\"unattributed_pages\":" << totals.unattributedPages
           << ",\"clocks\":" << pairList(masks) << ",\"digest\":\"" << digestText(digests) << "\"}\n";
    requireWritten(passes, "passes.jsonl");
    requireWritten(pages, "pages.bin");
    if (outgoing) outgoing->Finish();
    stopped.store(true, std::memory_order_release);
    return totals;
}

}
