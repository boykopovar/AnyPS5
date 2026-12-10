#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libc/include/General.hpp"
#include <chrono>
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string_view>

namespace AgcDriver::DriverDetail {

namespace {

struct Watch {
    std::uint64_t value;
    std::size_t bytes;
    std::uint32_t queue;
    std::int64_t storedNs;
    std::uint64_t serial;
};

struct State {
    std::mutex mutex;
    std::map<std::uint64_t, Watch> watches;
    std::uint64_t dropped = 0;
    std::uint64_t nextWatch = 0;
    std::atomic<std::uint64_t> queued{0}, reached{0}, stored{0}, observed{0}, flips{0}, suppressed{0};
    std::mutex admission;
    std::int64_t second = 0;
    std::uint32_t inSecond = 0;
};

State& state() {
    static auto* value = new State;
    return *value;
}

bool admit() {
    auto& ledger = state();
    std::uint64_t suppressed = 0;
    {
        std::lock_guard lock(ledger.admission);
        const auto second = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (ledger.second != second) {
            ledger.second = second;
            ledger.inSecond = 0;
            suppressed = ledger.suppressed.exchange(0, std::memory_order_relaxed);
        }
        if (ledger.inSecond == LabelLedgerLinesPerSecond) {
            ledger.suppressed.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        ++ledger.inSecond;
    }
    if (suppressed != 0) std::fprintf(stderr, "[label-ledger v1] %llu lines not printed (over %u a second)\n", static_cast<unsigned long long>(suppressed), LabelLedgerLinesPerSecond);
    return true;
}

[[gnu::format(printf, 1, 2)]] void print(const char* format, ...) {
    if (!admit()) return;
    char text[400];
    va_list arguments;
    va_start(arguments, format);
    const int length = std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    if (length > 0) std::fprintf(stderr, "[label-ledger v1] %.1f %s\n", TraceMs(), text);
}

bool covers(std::uint64_t address, std::size_t bytes) {
    const auto range = LabelLedgerBounds();
    return range.has_value() && bytes != 0 && address <= range->high && address + bytes - 1 >= range->low;
}

std::uint64_t valueOf(std::span<const std::byte> bytes) {
    std::uint64_t value = 0;
    std::memcpy(&value, bytes.data(), std::min<std::size_t>(bytes.size(), sizeof(value)));
    return value;
}

std::string_view nameOf(std::uint32_t opcode) {
    const auto name = Pm4::KnownName((3u << 30u) | (opcode << 8u));
    return name.empty() ? std::string_view("packet") : name;
}

bool parseHex(std::string_view text, std::uint64_t& value) {
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text.remove_prefix(2);
    const auto [last, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return !text.empty() && error == std::errc{} && last == text.data() + text.size();
}

}

std::optional<LabelLedgerRange> ParseLabelLedgerRange(const char* text) {
    if (text == nullptr) return std::nullopt;
    const std::string_view whole(text);
    const auto dash = whole.find('-');
    LabelLedgerRange range{};
    require(dash != std::string_view::npos && parseHex(whole.substr(0, dash), range.low) && parseHex(whole.substr(dash + 1), range.high) && range.low <= range.high, "APS5_TRACE_LABEL_RANGE must be <low>-<high> in hex with low <= high");
    return range;
}

std::optional<LabelLedgerRange> LabelLedgerBounds() {
    static const auto range = ParseLabelLedgerRange(std::getenv("APS5_TRACE_LABEL_RANGE"));
    return range;
}

LabelLedgerTotals LabelLedgerCounts() {
    const auto& ledger = state();
    return {ledger.queued.load(), ledger.reached.load(), ledger.stored.load(), ledger.observed.load(), ledger.flips.load(), ledger.suppressed.load()};
}

std::vector<LabelLedgerHit> LedgerScan(std::span<const std::uint32_t> commands) {
    std::vector<LabelLedgerHit> hits;
    for (std::size_t cursor = 0; cursor < commands.size();) {
        const auto header = commands[cursor];
        if (Pm4::FillerPacket(header)) {
            ++cursor;
            continue;
        }
        const auto words = Pm4::PacketWords(header);
        if ((header >> 30u) != 3u || words == 0 || words > commands.size() - cursor) break;
        const auto opcode = (header >> 8u) & 0xffu;
        if (opcode == 0x49 || opcode == 0x37) {
            if (const auto label = Pm4::DecodeLabelWrite(commands.subspan(cursor, words)); label.has_value() && covers(label->address, label->Bytes().size())) hits.push_back({cursor, opcode, label->address, valueOf(label->Bytes())});
        }
        cursor += words;
    }
    return hits;
}

void LedgerQueued(std::uint32_t queue, std::uint64_t serial, std::span<const LabelLedgerHit> hits, std::span<const std::size_t> flips, bool tail) {
    auto& ledger = state();
    const char* kind = tail ? "REWIND tail" : "submission";
    for (const auto& hit : hits) {
        ledger.queued.fetch_add(1, std::memory_order_relaxed);
        const auto name = nameOf(hit.opcode);
        print("queued queue 0x%x serial %llu %s +0x%zx %.*s 0x%llx = 0x%llx", queue, static_cast<unsigned long long>(serial), kind, hit.offset, static_cast<int>(name.size()), name.data(), static_cast<unsigned long long>(hit.address), static_cast<unsigned long long>(hit.value));
    }
    for (const auto offset : flips) {
        ledger.flips.fetch_add(1, std::memory_order_relaxed);
        print("flip queued queue 0x%x serial %llu %s +0x%zx", queue, static_cast<unsigned long long>(serial), kind, offset);
    }
}

void LedgerReached(std::uint32_t queue, std::uint64_t serial, std::size_t offset, std::span<const std::uint32_t> packet) {
    if (packet.empty()) return;
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if (opcode != 0x49 && opcode != 0x37) return;
    const auto label = Pm4::DecodeLabelWrite(packet);
    if (!label.has_value() || !covers(label->address, label->Bytes().size())) return;
    state().reached.fetch_add(1, std::memory_order_relaxed);
    const auto name = nameOf(opcode);
    print("reached queue 0x%x serial %llu +0x%zx %.*s 0x%llx = 0x%llx", queue, static_cast<unsigned long long>(serial), offset, static_cast<int>(name.size()), name.data(), static_cast<unsigned long long>(label->address), static_cast<unsigned long long>(valueOf(label->Bytes())));
}

void LedgerStored(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes) {
    if (!covers(address, bytes.size())) return;
    auto& ledger = state();
    ledger.stored.fetch_add(1, std::memory_order_relaxed);
    const auto value = valueOf(bytes);
    print("stored queue 0x%x 0x%llx = 0x%llx (%zu bytes recorded or written)", queue, static_cast<unsigned long long>(address), static_cast<unsigned long long>(value), bytes.size());
    if (address % 4 != 0 || bytes.size() < 4) return;
    std::lock_guard lock(ledger.mutex);
    if (!ledger.watches.contains(address) && ledger.watches.size() >= LabelLedgerWatches) {
        const auto oldest = std::ranges::min_element(ledger.watches, {}, [](const auto& entry) { return entry.second.storedNs; });
        ledger.watches.erase(oldest);
        ++ledger.dropped;
    }
    ledger.watches[address] = {value, std::min<std::size_t>(bytes.size(), 8) & ~std::size_t{3}, queue, std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), ++ledger.nextWatch};
}

std::size_t PollLabelLedger() {
    auto& ledger = state();
    std::size_t observed = 0;
    std::uint64_t dropped = 0;
    std::vector<std::pair<std::uint64_t, Watch>> watches;
    std::vector<std::pair<std::uint64_t, Watch>> seen;
    {
        std::lock_guard lock(ledger.mutex);
        watches.assign(ledger.watches.begin(), ledger.watches.end());
    }
    for (const auto& [address, watch] : watches) {
        std::uint64_t value = 0;
        const bool accessible = GuestCopyInUnsynced_nid_no_patch(&value, reinterpret_cast<const void*>(address), watch.bytes);
        if (accessible && value != (watch.bytes == 8 ? watch.value : watch.value & 0xffffffffull)) continue;
        std::lock_guard lock(ledger.mutex);
        const auto current = ledger.watches.find(address);
        if (current == ledger.watches.end() || current->second.serial != watch.serial) continue;
        if (accessible) seen.emplace_back(address, watch);
        else ++ledger.dropped;
        ledger.watches.erase(current);
    }
    {
        std::lock_guard lock(ledger.mutex);
        dropped = std::exchange(ledger.dropped, 0);
    }
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    for (const auto& [address, watch] : seen) {
        ++observed;
        ledger.observed.fetch_add(1, std::memory_order_relaxed);
        print("observed queue 0x%x 0x%llx = 0x%llx in memory %.1f ms after the store", watch.queue, static_cast<unsigned long long>(address), static_cast<unsigned long long>(watch.value), static_cast<double>(now - watch.storedNs) / 1e6);
    }
    if (dropped != 0) print("%llu stores no longer watched (over %zu watched)", static_cast<unsigned long long>(dropped), LabelLedgerWatches);
    return observed;
}

void LedgerFlip(const char* format, ...) {
    state().flips.fetch_add(1, std::memory_order_relaxed);
    if (!admit()) return;
    char text[320];
    va_list arguments;
    va_start(arguments, format);
    const int length = std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    if (length > 0) std::fprintf(stderr, "[label-ledger v1] %.1f %s\n", TraceMs(), text);
}

}
