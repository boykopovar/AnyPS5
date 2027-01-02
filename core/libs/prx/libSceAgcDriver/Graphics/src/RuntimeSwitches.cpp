#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

constexpr std::size_t SwitchCount = static_cast<std::size_t>(RuntimeSwitch::Count);

constexpr std::array<const char*, SwitchCount> SwitchNames{
    "APS5_NO_BARRIER_BATCH",
    "APS5_NO_EPOCH_PROOFS",
    "APS5_NO_GUARD_SPANS",
    "APS5_ARM_RESIDENT",
    "APS5_NO_OWNED_DRAW_INPUTS",
    "APS5_NO_PASS_ATTACHMENT_MEMO",
    "APS5_NO_IMPORT_SEGMENT_MEMO",
    "APS5_PROVEN_OVERWRITE",
    "APS5_NO_SIZE_ONLY_SURFACE_BYTES",
    "APS5_NO_SPACE_REUSE_RECORDS",
    "APS5_PIPELINE_DISPATCH_MISSES",
    "APS5_NO_MEMO_PENDING_COLLECT",
    "APS5_NO_SHARED_COLLECT_WALKS",
    "APS5_NO_EXTENDED_FAST_PROOFS",
    "APS5_DRAW_TABLE_SNAPSHOT",
    "APS5_NO_ALIAS_VIEWS",
    "APS5_NO_TARGET_MEMO",
    "APS5_NO_TARGET_MEMO_OVERLAP_CACHE",
    "APS5_NO_OWNED_DRAW_SNAPSHOTS",
    "APS5_ARM_BLOCKS",
    "APS5_NO_STAGE_POOL_REUSE",
    "APS5_INDEX_IN_PLACE_BEHIND_WRITER",
    "APS5_WIDE_LIBRARY_KEYS",
    "APS5_NO_DISPATCH_RELOCATION",
    "APS5_NO_MOVED_RECIPES",
    "APS5_NO_FINISHER_PREPARE",
    "APS5_NO_FINISHER_BATCH_WAKE",
    "APS5_NO_WIDE_TABLE_COPY_HLE",
    "APS5_NO_SAMPLED_LOOKUP_MEMO",
    "APS5_NO_DCC_MIP_FAST_CLEAR",
    "APS5_NO_TABLE_ENTRY_MEMO",
    "APS5_NO_CAPTURE_KNOWN_LABELS",
    "APS5_PASS_STAGING",
    "APS5_NO_PENDING_WRITE_BLOCKS",
    "APS5_VERIFY_PENDING_WRITE_BLOCKS",
    "APS5_NO_SNAPSHOT_DIGEST",
    "APS5_ASYNC_SUBMIT",
    "APS5_NO_DIGEST_ALIAS_MEMO",
    "APS5_NO_RESIDENT_RANGES",
    "APS5_NO_HASHED_RECORD_INDICES",
    "APS5_WINDOW_SELECTS",
    "APS5_BINDLESS_KEEP_RECENT",
    "APS5_SPLIT_WAVE_GROUPS",
    "APS5_NO_SHADOW_OVERLAY_CACHE",
    "APS5_KEEP_INPUT_MIRRORS",
    "APS5_NO_HTILE_HIZ_AFTER_STATE",
    "APS5_NO_PARALLEL_TABLE_COMPARE",
    "APS5_NO_TABLE_COMPARE_SKIP",
    "APS5_NO_JOIN_RETIRES_DIRECT_IMPORTS",
    "APS5_NO_DEPTH_UNIT_READ",
    "APS5_NO_BINDLESS_DCC_KEEP",
    "APS5_NO_GPU_SINGLE_KEYS",
    "APS5_RESIDENT_STAGING",
    "APS5_READBACK_RINGS",
};

struct SwitchValues {
    std::array<std::atomic<bool>, SwitchCount> set{};
    std::array<std::atomic<bool>, SwitchCount> profile{};
    SwitchValues() {
        const std::array<bool, SwitchCount> environment{
            std::getenv("APS5_NO_BARRIER_BATCH") != nullptr,
            std::getenv("APS5_NO_EPOCH_PROOFS") != nullptr,
            std::getenv("APS5_NO_GUARD_SPANS") != nullptr,
            std::getenv("APS5_ARM_RESIDENT") != nullptr,
            std::getenv("APS5_NO_OWNED_DRAW_INPUTS") != nullptr,
            std::getenv("APS5_NO_PASS_ATTACHMENT_MEMO") != nullptr,
            std::getenv("APS5_NO_IMPORT_SEGMENT_MEMO") != nullptr,
            std::getenv("APS5_PROVEN_OVERWRITE") != nullptr,
            std::getenv("APS5_NO_SIZE_ONLY_SURFACE_BYTES") != nullptr,
            std::getenv("APS5_NO_SPACE_REUSE_RECORDS") != nullptr,
            std::getenv("APS5_PIPELINE_DISPATCH_MISSES") != nullptr,
            std::getenv("APS5_NO_MEMO_PENDING_COLLECT") != nullptr,
            std::getenv("APS5_NO_SHARED_COLLECT_WALKS") != nullptr,
            std::getenv("APS5_NO_EXTENDED_FAST_PROOFS") != nullptr,
            std::getenv("APS5_DRAW_TABLE_SNAPSHOT") != nullptr,
            std::getenv("APS5_NO_ALIAS_VIEWS") != nullptr,
            std::getenv("APS5_NO_TARGET_MEMO") != nullptr,
            std::getenv("APS5_NO_TARGET_MEMO_OVERLAP_CACHE") != nullptr,
            std::getenv("APS5_NO_OWNED_DRAW_SNAPSHOTS") != nullptr,
            std::getenv("APS5_ARM_BLOCKS") != nullptr,
            std::getenv("APS5_NO_STAGE_POOL_REUSE") != nullptr,
            std::getenv("APS5_INDEX_IN_PLACE_BEHIND_WRITER") != nullptr,
            std::getenv("APS5_WIDE_LIBRARY_KEYS") != nullptr,
            std::getenv("APS5_NO_DISPATCH_RELOCATION") != nullptr,
            std::getenv("APS5_NO_MOVED_RECIPES") != nullptr,
            std::getenv("APS5_NO_FINISHER_PREPARE") != nullptr,
            std::getenv("APS5_NO_FINISHER_BATCH_WAKE") != nullptr,
            std::getenv("APS5_NO_WIDE_TABLE_COPY_HLE") != nullptr,
            std::getenv("APS5_NO_SAMPLED_LOOKUP_MEMO") != nullptr,
            std::getenv("APS5_NO_DCC_MIP_FAST_CLEAR") != nullptr,
            std::getenv("APS5_NO_TABLE_ENTRY_MEMO") != nullptr,
            std::getenv("APS5_NO_CAPTURE_KNOWN_LABELS") != nullptr,
            std::getenv("APS5_PASS_STAGING") != nullptr,
            std::getenv("APS5_NO_PENDING_WRITE_BLOCKS") != nullptr,
            std::getenv("APS5_VERIFY_PENDING_WRITE_BLOCKS") != nullptr,
            std::getenv("APS5_NO_SNAPSHOT_DIGEST") != nullptr,
            std::getenv("APS5_ASYNC_SUBMIT") != nullptr,
            std::getenv("APS5_NO_DIGEST_ALIAS_MEMO") != nullptr,
            std::getenv("APS5_NO_RESIDENT_RANGES") != nullptr,
            std::getenv("APS5_NO_HASHED_RECORD_INDICES") != nullptr,
            std::getenv("APS5_WINDOW_SELECTS") != nullptr,
            std::getenv("APS5_BINDLESS_KEEP_RECENT") != nullptr,
            std::getenv("APS5_SPLIT_WAVE_GROUPS") != nullptr,
            std::getenv("APS5_NO_SHADOW_OVERLAY_CACHE") != nullptr,
            std::getenv("APS5_KEEP_INPUT_MIRRORS") != nullptr,
            std::getenv("APS5_NO_HTILE_HIZ_AFTER_STATE") != nullptr,
            std::getenv("APS5_NO_PARALLEL_TABLE_COMPARE") != nullptr,
            std::getenv("APS5_NO_TABLE_COMPARE_SKIP") != nullptr,
            std::getenv("APS5_NO_JOIN_RETIRES_DIRECT_IMPORTS") != nullptr,
            std::getenv("APS5_NO_DEPTH_UNIT_READ") != nullptr,
            std::getenv("APS5_NO_BINDLESS_DCC_KEEP") != nullptr,
            std::getenv("APS5_NO_GPU_SINGLE_KEYS") != nullptr,
#ifdef _WIN32
            std::getenv("APS5_RESIDENT_STAGING") != nullptr,
#else
            false,
#endif
#ifdef _WIN32
            std::getenv("APS5_READBACK_RINGS") != nullptr,
#else
            false,
#endif
        };
        for (std::size_t index = 0; index < SwitchCount; ++index) set[index].store(environment[index], std::memory_order_relaxed);
    }
};

SwitchValues& Values() {
    static SwitchValues values;
    return values;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) text.remove_suffix(1);
    return text;
}

double ParseSeconds(std::string_view text, const char* what) {
    const std::string copy(Trim(text));
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    if (copy.empty() || end != copy.c_str() + copy.size() || !std::isfinite(value) || value < 0) throw std::invalid_argument(std::string(what) + ": '" + copy + "' is not a number of seconds");
    return value;
}

std::uint64_t ParsePresents(std::string_view text, const char* what) {
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) throw std::invalid_argument(std::string(what) + ": '" + std::string(text) + "' is neither a number of presents nor <n>s");
    return value;
}

std::string FlippableList() {
    std::string list;
    for (const auto* name : SwitchNames) list += std::string(list.empty() ? "" : ", ") + name;
    return list;
}

std::vector<RuntimeSwitch> ParseSwitchList(std::string_view list, std::string_view ab) {
    std::vector<RuntimeSwitch> switches;
    for (;;) {
        const auto plus = list.find('+');
        const auto name = Trim(list.substr(0, plus));
        if (name.empty()) throw std::invalid_argument("APS5_AB: an empty switch name in '" + std::string(ab) + "'");
        const auto found = RuntimeSwitches::Find(name);
        if (!found.has_value()) throw std::invalid_argument("APS5_AB: " + std::string(name) + " cannot change while the title runs; switches the A/B can change: " + FlippableList());
#ifndef _WIN32
        if (*found == RuntimeSwitch::ResidentStaging || *found == RuntimeSwitch::ReadbackRings) throw std::invalid_argument("APS5_AB: " + std::string(name) + " is read on Windows only");
#endif
        if (std::find(switches.begin(), switches.end(), *found) != switches.end()) throw std::invalid_argument("APS5_AB: " + std::string(name) + " is listed twice");
        switches.push_back(*found);
        if (plus == std::string_view::npos) break;
        list = list.substr(plus + 1);
    }
    return switches;
}

AbSchedule::Arm ParseArm(std::string_view token, std::string_view ab, const std::vector<AbSchedule::Arm>& defined) {
    if (token.empty()) throw std::invalid_argument("APS5_AB: an empty arm in '" + std::string(ab) + "'");
    if (token == "A") return {"A", {}};
    const auto equal = token.find('=');
    if (equal != std::string_view::npos) {
        const auto name = Trim(token.substr(0, equal));
        if (name.empty() || name == "A") throw std::invalid_argument("APS5_AB: an arm defined with '=' needs a name other than A in '" + std::string(ab) + "'");
        if (std::any_of(name.begin(), name.end(), [](char c) { return !std::isalnum(static_cast<unsigned char>(c)) && c != '_'; })) throw std::invalid_argument("APS5_AB: the arm name '" + std::string(name) + "' may only contain letters, digits and _ in '" + std::string(ab) + "'");
        for (const auto& arm : defined) {
            if (arm.name == name) throw std::invalid_argument("APS5_AB: arm " + std::string(name) + " is defined twice");
        }
        return {std::string(name), ParseSwitchList(token.substr(equal + 1), ab)};
    }
    for (const auto& arm : defined) {
        if (arm.name == token) return arm;
    }
    auto switches = ParseSwitchList(token, ab);
    std::string name;
    for (const auto id : switches) name += (name.empty() ? "" : "+") + std::string(RuntimeSwitches::Name(id));
    return {std::move(name), std::move(switches)};
}

bool InArm(const AbSchedule::Arm& arm, RuntimeSwitch id) {
    return std::find(arm.switches.begin(), arm.switches.end(), id) != arm.switches.end();
}

}

namespace RuntimeSwitches {

const char* Name(RuntimeSwitch id) {
    return SwitchNames.at(static_cast<std::size_t>(id));
}

bool Set(RuntimeSwitch id) {
    return Values().set.at(static_cast<std::size_t>(id)).load(std::memory_order_relaxed);
}

void Assign(RuntimeSwitch id, bool set) {
    Values().set.at(static_cast<std::size_t>(id)).store(set, std::memory_order_relaxed);
}

void AssignFromProfile(RuntimeSwitch id) {
    Values().profile.at(static_cast<std::size_t>(id)).store(true, std::memory_order_relaxed);
    Assign(id, true);
}

bool SetByProfile(RuntimeSwitch id) {
    return Values().profile.at(static_cast<std::size_t>(id)).load(std::memory_order_relaxed);
}

std::optional<RuntimeSwitch> Find(std::string_view name) {
    for (std::size_t index = 0; index < SwitchCount; ++index) {
        if (name == SwitchNames[index]) return static_cast<RuntimeSwitch>(index);
    }
    return std::nullopt;
}

}

AbSchedule::Config AbSchedule::Parse(std::string_view ab, std::string_view start, std::string_view settle, bool rotate) {
    Config config;
    config.rotate = rotate;
    ab = Trim(ab);
    const auto colon = ab.find(':');
    if (colon == std::string_view::npos) throw std::invalid_argument("APS5_AB: expected <seconds>:<switch>[+<switch>...] or <seconds>:<arm>|<arm>[|...], got '" + std::string(ab) + "'");
    const auto length = Trim(ab.substr(0, colon));
    if (length.ends_with('p')) {
        config.phasePresents = ParsePresents(length.substr(0, length.size() - 1), "APS5_AB phase length");
        if (config.phasePresents < 2) throw std::invalid_argument("APS5_AB: a phase in presents must last at least 2 presents, since it settles at its second flip at the earliest");
    } else {
        config.phaseSeconds = ParseSeconds(length, "APS5_AB phase length");
        if (config.phaseSeconds < 1) throw std::invalid_argument("APS5_AB: a phase must last at least 1 s");
    }
    const auto list = Trim(ab.substr(colon + 1));
    if (list.empty()) throw std::invalid_argument("APS5_AB: no switch listed after the phase length");
    if (list.find('|') == std::string_view::npos && list.find('=') == std::string_view::npos) {
        config.arms = {{"A", {}}, {"B", ParseSwitchList(list, ab)}};
    } else {
        for (auto rest = list;;) {
            const auto bar = rest.find('|');
            config.arms.push_back(ParseArm(Trim(rest.substr(0, bar)), ab, config.arms));
            if (bar == std::string_view::npos) break;
            rest = rest.substr(bar + 1);
        }
        if (config.arms.size() < 2) throw std::invalid_argument("APS5_AB: at least two arms are needed, got '" + std::string(list) + "'");
    }
    for (const auto& arm : config.arms) {
        for (const auto id : arm.switches) {
            if (std::find(config.switches.begin(), config.switches.end(), id) == config.switches.end()) config.switches.push_back(id);
        }
    }
    start = Trim(start);
    if (!start.empty()) {
        if (start.back() == 's') {
            config.startSeconds = ParseSeconds(start.substr(0, start.size() - 1), "APS5_AB_START");
        } else {
            config.startPresent = ParsePresents(start, "APS5_AB_START");
        }
    }
    if (!Trim(settle).empty()) config.settleSeconds = ParseSeconds(settle, "APS5_AB_SETTLE");
    else if (config.phasePresents != 0) config.settleSeconds = 0;
    if (config.phasePresents == 0 && config.settleSeconds >= config.phaseSeconds) throw std::invalid_argument("APS5_AB_SETTLE must be shorter than the phase");
    return config;
}

AbSchedule::AbSchedule(Config config) : config(std::move(config)) {}

std::size_t AbSchedule::ArmOfPhase(std::uint64_t index) const {
    const auto count = static_cast<std::uint64_t>(config.arms.size());
    const auto cycle = config.rotate ? index / count : 0;
    return static_cast<std::size_t>((index + cycle) % count);
}

AbSchedule::Step AbSchedule::AtPresent(std::uint64_t present, double seconds) {
    if (!firstSeconds.has_value()) firstSeconds = seconds;
    if (!started) {
        const bool due = config.startSeconds.has_value() ? seconds - *firstSeconds >= *config.startSeconds : present >= config.startPresent;
        if (!due) return {};
        started = true;
        settled = false;
        phase = 0;
        phaseFirst = present;
        phaseStart = seconds;
        return {Event::Begin, 0, 0};
    }
    if (config.phasePresents != 0 ? present - phaseFirst >= config.phasePresents : seconds - phaseStart >= config.phaseSeconds) {
        ++phase;
        settled = false;
        phaseFirst = present;
        phaseStart = seconds;
        return {Event::Begin, phase, ArmOfPhase(phase)};
    }
    if (!settled && seconds - phaseStart >= config.settleSeconds) {
        settled = true;
        return {Event::Settled, phase, ArmOfPhase(phase)};
    }
    return {};
}

namespace {

struct AbState {
    std::mutex mutex;
    std::optional<AbSchedule> schedule;
    std::array<bool, SwitchCount> environment{};
};

AbState& Ab() {
    static AbState* state = [] {
        auto* created = new AbState();
        const char* ab = std::getenv("APS5_AB");
        const char* start = std::getenv("APS5_AB_START");
        const char* settle = std::getenv("APS5_AB_SETTLE");
        const bool rotate = std::getenv("APS5_AB_ROTATE") != nullptr;
        if (ab != nullptr) {
            created->schedule.emplace(AbSchedule::Parse(ab, start != nullptr ? start : "", settle != nullptr ? settle : "", rotate));
            for (std::size_t index = 0; index < SwitchCount; ++index) created->environment[index] = std::getenv(SwitchNames[index]) != nullptr;
        }
        return created;
    }();
    return *state;
}

bool Baseline(const AbState& state, RuntimeSwitch id) {
    return state.environment[static_cast<std::size_t>(id)] || RuntimeSwitches::SetByProfile(id);
}

std::string ProfileBaseline(const AbState& state) {
    std::string text;
    for (const auto id : state.schedule->Settings().switches) {
        if (state.environment[static_cast<std::size_t>(id)] || !RuntimeSwitches::SetByProfile(id)) continue;
        text += std::string(text.empty() ? "" : ", ") + RuntimeSwitches::Name(id) + " set";
    }
    return text;
}

std::string SwitchSettings(const AbState& state, std::size_t arm) {
    const auto& config = state.schedule->Settings();
    std::string text;
    for (const auto id : config.switches) {
        const bool set = Baseline(state, id) != InArm(config.arms[arm], id);
        text += std::string(text.empty() ? "" : ", ") + RuntimeSwitches::Name(id) + (set ? " set" : " unset");
    }
    return text;
}

}

bool AbConfigured() {
    static const bool configured = std::getenv("APS5_AB") != nullptr;
    return configured;
}

std::vector<std::string> AbAtPresent(std::uint64_t present, double seconds) {
    if (!AbConfigured()) return {};
    auto& state = Ab();
    std::lock_guard lock(state.mutex);
    std::vector<std::string> lines;
    char text[4096];
    const auto& config = state.schedule->Settings();
    const auto step = state.schedule->AtPresent(present, seconds);
    if (step.event == AbSchedule::Event::None) return lines;
    if (step.event == AbSchedule::Event::Begin) {
        if (step.phase == 0) {
            char from[96];
            if (config.startSeconds.has_value()) std::snprintf(from, sizeof(from), "%.1f s after the first present", *config.startSeconds);
            else std::snprintf(from, sizeof(from), "present %llu", static_cast<unsigned long long>(config.startPresent));
            char length[48];
            if (config.phasePresents != 0) std::snprintf(length, sizeof(length), "%llu presents", static_cast<unsigned long long>(config.phasePresents));
            else std::snprintf(length, sizeof(length), "%.1f s", config.phaseSeconds);
            std::snprintf(text, sizeof(text), "[ab] in-run A/B: phases of %s from %s, settle %.1f s", length, from, config.settleSeconds);
            std::string header = text;
            if (config.rotate) header += ", the arm order rotates by one at every cycle of " + std::to_string(config.arms.size()) + " phases";
            for (std::size_t index = 0; index < config.arms.size(); ++index) header += "; " + config.arms[index].name + ": " + SwitchSettings(state, index);
            if (const auto profiled = ProfileBaseline(state); !profiled.empty()) header += "; set by a profile in arm A: " + profiled;
            lines.emplace_back(header + "\n");
        }
        for (const auto id : config.switches) RuntimeSwitches::Assign(id, Baseline(state, id) != InArm(config.arms[step.arm], id));
        std::snprintf(text, sizeof(text), "[ab] phase %s %llu begins at present %llu (t %.3f s): %s\n", config.arms[step.arm].name.c_str(), static_cast<unsigned long long>(step.phase), static_cast<unsigned long long>(present), seconds, SwitchSettings(state, step.arm).c_str());
    } else {
        std::snprintf(text, sizeof(text), "[ab] phase %s %llu settled at present %llu (t %.3f s)\n", config.arms[step.arm].name.c_str(), static_cast<unsigned long long>(step.phase), static_cast<unsigned long long>(present), seconds);
    }
    lines.emplace_back(text);
    return lines;
}

}
