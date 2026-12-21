#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetLift.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetTwins.hpp"
#include "ShaderCacheDirectory.hpp"
#include "IntermediateRepresentation/IrMetadata/DescriptorBinding.hpp"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

namespace AgcDriver::DriverDetail {
namespace {

constexpr std::uint32_t SmemEncoding = 0x3du;
constexpr std::size_t LiftCapacity = 16u;

bool parseHex(std::string_view text, std::uint64_t& value) {
    if (text.empty() || text.size() > 16u) return false;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return error == std::errc{} && end == text.data() + text.size();
}

std::vector<std::string_view> fields(std::string_view line) {
    std::vector<std::string_view> result;
    std::size_t at = 0;
    while (at < line.size()) {
        const auto start = line.find_first_not_of(' ', at);
        if (start == std::string_view::npos) break;
        const auto end = std::min(line.find(' ', start), line.size());
        result.push_back(line.substr(start, end - start));
        at = end;
    }
    return result;
}

}

std::string FormatOffsetLiftRecord(const OffsetLiftRecord& record) {
    std::string text(OffsetLiftRecordHeader);
    text += '\n';
    for (const auto& [hash, programCounters] : record) {
        char word[24];
        std::snprintf(word, sizeof(word), "%016llx", static_cast<unsigned long long>(hash));
        text += word;
        for (const auto programCounter : programCounters) {
            std::snprintf(word, sizeof(word), " %x", programCounter);
            text += word;
        }
        text += '\n';
    }
    return text;
}

OffsetLiftRecord ParseOffsetLiftRecord(std::string_view text) {
    OffsetLiftRecord record;
    const auto firstEnd = text.find('\n');
    auto header = text.substr(0, firstEnd);
    if (!header.empty() && header.back() == '\r') header.remove_suffix(1);
    if (header != OffsetLiftRecordHeader || firstEnd == std::string_view::npos) return record;
    std::size_t at = firstEnd + 1u;
    while (at < text.size()) {
        const auto end = std::min(text.find('\n', at), text.size());
        auto line = text.substr(at, end - at);
        at = end + 1u;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto parts = fields(line);
        if (parts.size() < 2u || parts.size() > LiftCapacity + 1u) continue;
        std::uint64_t hash = 0;
        if (!parseHex(parts[0], hash)) continue;
        std::vector<std::uint32_t> programCounters;
        bool valid = true;
        for (std::size_t index = 1; index < parts.size() && valid; ++index) {
            std::uint64_t value = 0;
            valid = parseHex(parts[index], value) && value <= 0xffffffffu && value % 4u == 0u && (programCounters.empty() || value > programCounters.back());
            if (valid) programCounters.push_back(static_cast<std::uint32_t>(value));
        }
        if (valid) record[hash] = std::move(programCounters);
    }
    return record;
}

OffsetLiftRecord LoadOffsetLiftRecord(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::ostringstream text;
    text << file.rdbuf();
    return ParseOffsetLiftRecord(text.str());
}

bool IsLiftedOffsetFailure(const std::exception& failure) noexcept {
    return dynamic_cast<const ShaderRecompiler::LiftedOffsetError*>(&failure) != nullptr;
}

bool SaveOffsetLiftRecord(const std::filesystem::path& path, const OffsetLiftRecord& record) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) return false;
    const auto text = FormatOffsetLiftRecord(record);
    return ShaderRecompiler::WriteFileAtomically(absolute, std::as_bytes(std::span(text.data(), text.size())));
}

std::filesystem::path OffsetLiftRecordPath() {
    if (const char* path = std::getenv("APS5_LIFT_OFFSET_TWINS_RECORD"); path != nullptr && *path != '\0') return std::filesystem::path(path);
    const auto root = ShaderRecompiler::ShaderCacheDirectory();
    return root.empty() ? std::filesystem::path{} : root / "offset-lift-families.txt";
}

OffsetLiftRegistry::OffsetLiftRegistry(OffsetLiftRecord loaded) : record(std::move(loaded)) {}

std::vector<std::uint32_t> OffsetLiftRegistry::Plan(std::uint64_t address, std::span<const std::uint32_t> code) {
    const auto masked = MaskImmediateOffsets(code);
    std::lock_guard lock(mutex);
    if (refused.contains(masked.hash)) return {};
    auto [found, inserted] = families.try_emplace(masked.hash);
    auto& family = found->second;
    if (inserted) {
        family.firstAddress = address;
        family.words = masked.words;
        for (const auto& offset : masked.offsets) {
            family.programCounters.push_back(offset.programCounter);
            family.values.push_back(offset.value);
            const auto index = offset.programCounter / sizeof(std::uint32_t);
            family.liftable.push_back(index < code.size() && (code[index] >> 26u) == SmemEncoding);
        }
        if (const auto known = record.find(masked.hash); known != record.end() && !known->second.empty() && known->second.size() <= LiftCapacity) {
            const bool fits = std::ranges::all_of(known->second, [&](std::uint32_t programCounter) {
                const auto site = std::ranges::lower_bound(family.programCounters, programCounter);
                return site != family.programCounters.end() && *site == programCounter && family.liftable[static_cast<std::size_t>(site - family.programCounters.begin())];
            });
            if (fits) {
                family.varying = known->second;
                ++counts.fromRecord;
            }
        }
        family.plans[address] = family.varying;
        if (!family.varying.empty()) ++counts.liftedPlans;
        return family.varying;
    }
    if (family.words != masked.words || family.programCounters.size() != masked.offsets.size()) return {};
    for (std::size_t index = 0; index < masked.offsets.size(); ++index) {
        if (family.programCounters[index] != masked.offsets[index].programCounter) return {};
    }
    if (const auto plan = family.plans.find(address); plan != family.plans.end()) return plan->second;
    std::vector<std::uint32_t> differing;
    for (std::size_t index = 0; index < masked.offsets.size(); ++index) {
        if (family.values[index] == masked.offsets[index].value) continue;
        if (!family.liftable[index]) family.literal = true;
        differing.push_back(family.programCounters[index]);
    }
    if (!differing.empty() && !family.literal) {
        std::vector<std::uint32_t> widened;
        std::ranges::set_union(family.varying, differing, std::back_inserter(widened));
        if (widened.size() > LiftCapacity) family.literal = true;
        else if (widened != family.varying) {
            if (!family.varying.empty()) ++counts.widenings;
            if (!family.differed) ++counts.families;
            family.differed = true;
            family.varying = std::move(widened);
            record[masked.hash] = family.varying;
            changed = true;
        }
    }
    auto plan = family.literal ? std::vector<std::uint32_t>{} : family.varying;
    if (!plan.empty()) ++counts.liftedPlans;
    family.plans[address] = plan;
    return plan;
}

void OffsetLiftRegistry::Refuse(std::span<const std::uint32_t> code, bool forget) {
    const auto masked = MaskImmediateOffsets(code);
    std::lock_guard lock(mutex);
    if (refused.insert(masked.hash).second) ++counts.refused;
    if (forget && record.erase(masked.hash) != 0u) changed = true;
}

OffsetLiftRecord OffsetLiftRegistry::Record() const {
    std::lock_guard lock(mutex);
    return record;
}

bool OffsetLiftRegistry::TakeChanged() {
    std::lock_guard lock(mutex);
    return std::exchange(changed, false);
}

OffsetLiftRegistry::Counts OffsetLiftRegistry::Totals() const {
    std::lock_guard lock(mutex);
    return counts;
}

OffsetLiftPlanner::OffsetLiftPlanner(OffsetLiftRecord record) : registry(std::move(record)) {}

OffsetLiftPlanner::Result OffsetLiftPlanner::Plan(std::uint64_t address, const std::shared_ptr<const void>& owner, std::size_t codeOffset, std::span<const std::uint32_t> code) {
    const auto refusals = registry.Totals().refused;
    {
        std::lock_guard lock(mutex);
        const auto found = known.find(address);
        if (found != known.end() && found->second.codeOffset == codeOffset && found->second.owner.lock() == owner && (found->second.plan.empty() || found->second.refusals == refusals)) return {found->second.plan};
    }
    Result result;
    try {
        result.plan = registry.Plan(address, code);
    } catch (const std::exception& error) {
        result.failure = error.what();
    }
    std::lock_guard lock(mutex);
    auto& entry = known[address];
    result.announce = !result.plan.empty() && entry.plan != result.plan;
    entry = {owner, codeOffset, refusals, result.plan};
    return result;
}

void OffsetLiftPlanner::Refuse(std::uint64_t address, std::span<const std::uint32_t> code, bool forget) {
    {
        std::lock_guard lock(mutex);
        known.erase(address);
    }
    registry.Refuse(code, forget);
}

}
