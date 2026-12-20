#include "prx/libSceAgcDriver/Execution/include/Profiles.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace AgcDriver {

namespace {

constexpr const char* Unknown = "unknown";

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

bool numeric(std::string_view text, std::uint64_t& value) {
    if (text.empty() || text.size() > 19 || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    value = 0;
    for (const char c : text) value = value * 10 + static_cast<std::uint64_t>(c - '0');
    return true;
}

bool identifier(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

std::string join(const std::vector<std::string>& values, const char* separator) {
    std::string result;
    for (const auto& value : values) result += (result.empty() ? "" : separator) + value;
    return result;
}

std::string vendorName(std::uint32_t vendor) {
    switch (vendor) {
        case 0x10de:
            return "nvidia";
        case 0x1002:
            return "amd";
        case 0x8086:
            return "intel";
        case 0x106b:
            return "apple";
        default:
            return "other";
    }
}

std::string hex16(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%04x", value);
    return text;
}

bool hardwareKey(const std::string& key) {
    return key != "title";
}

const StrategyGroup* findGroup(const std::string& name) {
    for (const auto& group : BuiltInStrategies())
        if (group.name == name) return &group;
    return nullptr;
}

const StrategyOption* findOption(const StrategyGroup& group, const std::string& name) {
    for (const auto& option : group.options)
        if (option.name == name) return &option;
    return nullptr;
}

std::string optionNames(const StrategyGroup& group) {
    std::vector<std::string> names{"default"};
    for (const auto& option : group.options) names.push_back(option.name);
    return join(names, ", ");
}

std::string groupNames() {
    std::vector<std::string> names;
    for (const auto& group : BuiltInStrategies()) names.push_back(group.name);
    return join(names, ", ");
}

ProfileCondition condition(std::string key, std::string op, std::vector<std::string> values) {
    return {std::move(key), std::move(op), std::move(values)};
}

[[noreturn]] void fail(const std::string& name, std::size_t line, const std::string& what) {
    throw std::invalid_argument("profile " + name + ":" + std::to_string(line) + ": " + what);
}

std::string origin(const Profile& profile, ProfileLayer layer) {
    return profile.name + " (" + LayerName(layer) + ")";
}

}

const std::vector<std::string>& ProfileCapabilityKeys() {
    static const std::vector<std::string> keys{
        "title", "os", "cpu_threads", "memory_mib", "gpu_vendor", "gpu_device_id", "gpu_type", "driver",
        "device_local_mib", "host_visible_device_local_mib", "rebar", "host_import", "placed_maps",
    };
    return keys;
}

ProfileCapabilities DescribeProfileCapabilities(const HostGpuFacts& gpu, const std::string& title, const std::string& os, std::optional<std::uint64_t> cpuThreads, std::optional<std::uint64_t> memoryMiB) {
    ProfileCapabilities capabilities;
    capabilities["title"] = title.empty() ? Unknown : title;
    capabilities["os"] = os.empty() ? Unknown : os;
    capabilities["cpu_threads"] = cpuThreads ? std::to_string(*cpuThreads) : Unknown;
    capabilities["memory_mib"] = memoryMiB ? std::to_string(*memoryMiB) : Unknown;
    capabilities["gpu_vendor"] = vendorName(gpu.vendorId);
    capabilities["gpu_device_id"] = hex16(gpu.deviceId);
    capabilities["gpu_type"] = gpu.type.empty() ? Unknown : gpu.type;
    capabilities["driver"] = gpu.driverName.empty() ? Unknown : lower(gpu.driverName);
    capabilities["device_local_mib"] = std::to_string(gpu.deviceLocalMiB);
    capabilities["host_visible_device_local_mib"] = std::to_string(gpu.memory.hostVisibleDeviceLocalMiB);
    capabilities["rebar"] = gpu.memory.hostVisibleDeviceLocalMiB > 256 ? "yes" : "no";
    capabilities["host_import"] = gpu.memory.hostImport ? "supported" : "unsupported";
    capabilities["placed_maps"] = gpu.memory.placedMaps ? "supported" : "unsupported";
    return capabilities;
}

const std::vector<StrategyGroup>& BuiltInStrategies() {
    static const std::vector<StrategyGroup> groups{
        {"address_staging", {
            {"in_place", {condition("host_import", "=", {"supported"})}, {{"APS5_NO_ATOMIC_STAGING", "1"}, {"APS5_NO_BDA_STAGING", "1"}}},
        }},
        {"draw_inputs", {
            {"copied", {}, {{"APS5_NO_DRAW_INPUTS_IN_PLACE", "1"}}},
            {"in_place", {condition("host_import", "=", {"supported"})}, {{"APS5_DRAW_INPUTS_IN_PLACE", "1"}}},
        }},
        {"handoff_spin", {
            {"off", {}, {{"APS5_HANDOFF_SPIN_US", "0"}}},
            {"on", {}, {{"APS5_HANDOFF_SPIN_US", "150"}}},
        }},
        {"image_slabs", {
            {"on", {condition("gpu_vendor", "!=", {"nvidia"})}, {{"APS5_IMAGE_SLABS", "1"}}},
        }},
        {"resident_ranges", {
            {"off", {}, {{"APS5_NO_RESIDENT_RANGES", "1"}}},
        }},
    };
    return groups;
}

Profile ParseProfile(std::string_view text, const std::string& name, bool user) {
    Profile profile;
    profile.name = name;
    profile.user = user;
    std::string section;
    std::vector<std::string> seen;
    std::size_t number = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++number;
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;
        if (line.front() == '[') {
            if (line.back() != ']') fail(name, number, "a section header must end with ]");
            section = std::string(trim(line.substr(1, line.size() - 2)));
            if (section != "match" && section != "strategies" && section != "settings") fail(name, number, "unknown section [" + section + "], expected [match], [strategies] or [settings]");
            if (std::find(seen.begin(), seen.end(), section) != seen.end()) fail(name, number, "section [" + section + "] appears twice");
            seen.push_back(section);
            continue;
        }
        if (section.empty()) fail(name, number, "a line comes before the first section");
        std::size_t keyEnd = 0;
        while (keyEnd < line.size() && identifier(line[keyEnd])) ++keyEnd;
        const std::string key(line.substr(0, keyEnd));
        auto rest = trim(line.substr(keyEnd));
        std::string op;
        for (const char* candidate : {">=", "<=", "!=", "=", ">", "<"}) {
            const std::string_view token(candidate);
            if (rest.substr(0, token.size()) == token) {
                op = candidate;
                break;
            }
        }
        if (key.empty() || op.empty()) fail(name, number, "expected <name> = <value>");
        const std::string value(trim(rest.substr(op.size())));
        if (value.empty()) fail(name, number, key + " has no value");
        if (section != "match" && op != "=") fail(name, number, "only = is allowed in [" + section + "]");
        if (section == "match") {
            const auto& keys = ProfileCapabilityKeys();
            if (std::find(keys.begin(), keys.end(), key) == keys.end()) fail(name, number, "unknown capability " + key + "; known: " + join(keys, ", "));
            std::vector<std::string> values;
            std::string_view list(value);
            for (;;) {
                const auto comma = list.find(',');
                const auto item = trim(list.substr(0, comma));
                if (item.empty()) fail(name, number, "an empty value in the list of " + key);
                values.emplace_back(item);
                if (comma == std::string_view::npos) break;
                list = list.substr(comma + 1);
            }
            if (op != "=" && op != "!=") {
                std::uint64_t parsed = 0;
                if (values.size() != 1 || !numeric(values.front(), parsed)) fail(name, number, key + " " + op + " needs one whole number");
            }
            profile.match.push_back({key, op, std::move(values)});
        } else if (section == "strategies") {
            const auto* group = findGroup(key);
            if (group == nullptr) fail(name, number, "unknown strategy group " + key + "; known: " + groupNames());
            if (value != "default" && findOption(*group, value) == nullptr) fail(name, number, "unknown option " + value + " for " + key + "; known: " + optionNames(*group));
            for (const auto& item : profile.strategies)
                if (item.first == key) fail(name, number, "strategy group " + key + " is chosen twice");
            profile.strategies.emplace_back(key, value);
        } else {
            if (key.rfind("APS5_", 0) != 0 || key.size() == 5 || !std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isupper(c) != 0 || std::isdigit(c) != 0 || c == '_'; }))
                fail(name, number, "a setting must be an APS5_ variable in capitals, got " + key);
            for (const auto& item : profile.settings)
                if (item.first == key) fail(name, number, key + " is set twice");
            profile.settings.emplace_back(key, value);
        }
    }
    if (profile.strategies.empty() && profile.settings.empty()) throw std::invalid_argument("profile " + name + ": it chooses no strategy and sets no variable");
    return profile;
}

ProfileLayer LayerOf(const Profile& profile) {
    if (profile.user) return ProfileLayer::User;
    bool title = false;
    bool hardware = false;
    for (const auto& item : profile.match) (hardwareKey(item.key) ? hardware : title) = true;
    if (title && hardware) return ProfileLayer::TitleHardware;
    if (title) return ProfileLayer::Title;
    if (hardware) return ProfileLayer::Hardware;
    return ProfileLayer::Defaults;
}

const char* LayerName(ProfileLayer layer) {
    switch (layer) {
        case ProfileLayer::Defaults:
            return "defaults";
        case ProfileLayer::Hardware:
            return "hardware";
        case ProfileLayer::Title:
            return "title";
        case ProfileLayer::TitleHardware:
            return "title and hardware";
        case ProfileLayer::User:
            return "user";
    }
    return "unknown";
}

std::optional<std::string> UnmetCondition(const ProfileCondition& condition, const ProfileCapabilities& capabilities) {
    const auto found = capabilities.find(condition.key);
    const std::string actual = found == capabilities.end() ? Unknown : found->second;
    const std::string wanted = condition.op + " " + join(condition.values, ",");
    if (actual == Unknown) return condition.key + " is unknown, needs " + wanted;
    bool met = false;
    if (condition.op == "=" || condition.op == "!=") {
        const auto value = lower(actual);
        const bool any = std::any_of(condition.values.begin(), condition.values.end(), [&](const std::string& item) { return lower(item) == value; });
        met = condition.op == "=" ? any : !any;
    } else {
        std::uint64_t have = 0;
        std::uint64_t limit = 0;
        if (!numeric(actual, have) || condition.values.size() != 1 || !numeric(condition.values.front(), limit)) return condition.key + " is " + actual + ", not a number for " + wanted;
        met = condition.op == ">=" ? have >= limit : condition.op == "<=" ? have <= limit : condition.op == ">" ? have > limit : have < limit;
    }
    if (met) return std::nullopt;
    return condition.key + " is " + actual + ", needs " + wanted;
}

ProfileResolution ResolveProfiles(const ProfileCapabilities& capabilities, const std::vector<Profile>& profiles, const ProfileEnvironment& environment) {
    ProfileResolution resolution;
    resolution.capabilities = capabilities;
    struct Applied {
        const Profile* profile;
        ProfileLayer layer;
    };
    std::vector<Applied> applied;
    for (const auto& profile : profiles) {
        ResolvedProfile entry{profile.name, LayerOf(profile), true, {}};
        for (const auto& item : profile.match) {
            if (const auto unmet = UnmetCondition(item, capabilities)) {
                entry.applied = false;
                entry.reason = *unmet;
                break;
            }
        }
        if (entry.applied) applied.push_back({&profile, entry.layer});
        resolution.profiles.push_back(std::move(entry));
    }
    std::sort(resolution.profiles.begin(), resolution.profiles.end(), [](const auto& left, const auto& right) {
        return left.layer != right.layer ? left.layer < right.layer : left.name < right.name;
    });
    std::stable_sort(applied.begin(), applied.end(), [](const auto& left, const auto& right) {
        return left.layer != right.layer ? left.layer < right.layer : left.profile->name < right.profile->name;
    });
    struct Candidate {
        std::string value;
        std::string origin;
        int rank;
        bool direct;
    };
    std::map<std::string, Candidate> chosen;
    const auto offer = [&](const std::string& name, const std::string& value, const std::string& from, int rank, bool direct) {
        const auto found = chosen.find(name);
        if (found != chosen.end() && (found->second.rank > rank || (found->second.rank == rank && found->second.direct && !direct))) return;
        chosen[name] = {value, from, rank, direct};
    };
    for (const auto& group : BuiltInStrategies()) {
        ResolvedStrategy strategy{group.name, "default", "built-in default", {}};
        int rank = -1;
        for (std::size_t index = 0; index < applied.size(); ++index) {
            const auto& profile = *applied[index].profile;
            const auto pick = std::find_if(profile.strategies.begin(), profile.strategies.end(), [&](const auto& item) { return item.first == group.name; });
            if (pick == profile.strategies.end()) continue;
            const auto from = origin(profile, applied[index].layer);
            std::optional<std::string> unmet;
            if (const auto* option = findOption(group, pick->second)) {
                for (const auto& requirement : option->requirements) {
                    unmet = UnmetCondition(requirement, capabilities);
                    if (unmet) break;
                }
            } else if (pick->second != "default") {
                throw std::invalid_argument("profile " + profile.name + ": unknown option " + pick->second + " for " + group.name);
            }
            if (unmet) {
                strategy.rejected.push_back(pick->second + " from " + from + ": " + *unmet);
                continue;
            }
            strategy.option = pick->second;
            strategy.origin = from;
            rank = static_cast<int>(index);
        }
        if (const auto* option = findOption(group, strategy.option)) {
            for (const auto& [name, value] : option->settings) offer(name, value, "strategy " + group.name + "=" + strategy.option + " from " + strategy.origin, rank, false);
        }
        resolution.strategies.push_back(std::move(strategy));
    }
    for (std::size_t index = 0; index < applied.size(); ++index) {
        const auto& profile = *applied[index].profile;
        for (const auto& [name, value] : profile.settings) offer(name, value, origin(profile, applied[index].layer), static_cast<int>(index), true);
    }
    const auto outranks = [](const Candidate& left, const Candidate& right) {
        return left.rank > right.rank || (left.rank == right.rank && left.direct && !right.direct);
    };
    for (const auto& group : BuiltInStrategies()) {
        std::map<std::string, std::vector<std::string>> optionsOf;
        for (const auto& option : group.options)
            for (const auto& setting : option.settings) optionsOf[setting.first].push_back(option.name);
        std::string top;
        std::string winner;
        for (const auto& option : group.options) {
            for (const auto& setting : option.settings) {
                if (top.empty() && environment.value && environment.value(setting.first)) {
                    top = setting.first;
                    winner = "the environment";
                }
            }
        }
        if (top.empty()) {
            for (const auto& [name, options] : optionsOf) {
                const auto found = chosen.find(name);
                if (found != chosen.end() && (top.empty() || outranks(found->second, chosen.at(top)))) top = name;
            }
            if (top.empty()) continue;
            winner = chosen.at(top).origin;
        }
        const auto& kept = optionsOf.at(top);
        for (const auto& [name, options] : optionsOf) {
            const auto found = chosen.find(name);
            if (name == top || found == chosen.end()) continue;
            if (std::any_of(options.begin(), options.end(), [&](const auto& option) { return std::find(kept.begin(), kept.end(), option) != kept.end(); })) continue;
            resolution.dropped.push_back(name + ": dropped, " + found->second.value + " from " + found->second.origin + " conflicts in " + group.name + " with " + top + " from " + winner);
            chosen.erase(found);
        }
    }
    for (const auto& [name, candidate] : chosen) {
        ResolvedSetting setting{name, candidate.value, candidate.origin, false, {}};
        if (environment.value) {
            if (const auto existing = environment.value(name)) {
                setting.environment = true;
                setting.asked = candidate.value;
                setting.value = *existing;
            }
        }
        resolution.settings.push_back(std::move(setting));
    }
    return resolution;
}

std::string FormatProfileReport(const ProfileResolution& resolution) {
    std::string output = "AnyPS5 profile report (format 1)\n[capabilities]\n";
    for (const auto& key : ProfileCapabilityKeys()) {
        const auto found = resolution.capabilities.find(key);
        output += key + ": " + (found == resolution.capabilities.end() ? std::string(Unknown) : found->second) + "\n";
    }
    output += "[profiles]\n";
    if (resolution.profiles.empty()) output += "none\n";
    for (const auto& profile : resolution.profiles)
        output += profile.name + ": " + LayerName(profile.layer) + (profile.applied ? ", applied\n" : ", skipped, " + profile.reason + "\n");
    output += "[strategies]\n";
    for (const auto& strategy : resolution.strategies) {
        output += strategy.group + ": " + strategy.option + " from " + strategy.origin + "\n";
        for (const auto& rejected : strategy.rejected) output += strategy.group + " rejected: " + rejected + "\n";
    }
    output += "[settings]\n";
    if (resolution.settings.empty()) output += "none\n";
    for (const auto& setting : resolution.settings) {
        if (setting.environment)
            output += setting.name + ": " + setting.value + " from the environment, over " + setting.asked + " from " + setting.origin + "\n";
        else
            output += setting.name + ": " + setting.value + " from " + setting.origin + "\n";
    }
    for (const auto& line : resolution.dropped) output += line + "\n";
    return output;
}

std::vector<std::string> StrategyVariables() {
    std::vector<std::string> names;
    for (const auto& group : BuiltInStrategies()) {
        for (const auto& option : group.options) {
            for (const auto& setting : option.settings) names.push_back(setting.first);
        }
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

void CheckProfileSettings(const ProfileResolution& resolution, const std::function<bool(const std::string&)>& settable) {
    for (const auto& setting : resolution.settings) {
        if (!settable(setting.name)) throw std::invalid_argument("profile setting " + setting.name + " from " + setting.origin + " is not one a profile can set; a profile sets the variables of the strategy groups (" + join(StrategyVariables(), ", ") + ") and the runtime switches");
    }
}

std::optional<std::filesystem::path> ParseProfilesSetting(const char* value) {
    if (value == nullptr || value[0] == '\0' || std::string_view(value) == "0") return std::nullopt;
    return std::filesystem::path(value);
}

std::vector<Profile> LoadProfiles(const std::filesystem::path& directory, const std::optional<std::filesystem::path>& user) {
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream stream(path, std::ios::binary);
        if (!stream) throw std::runtime_error("profile " + path.filename().string() + ": cannot be read");
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    };
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error)) throw std::runtime_error("ANYPS5_PROFILES must name a directory of .profile files");
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file() && entry.path().extension() == ".profile") paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end(), [](const auto& left, const auto& right) { return left.filename() < right.filename(); });
    std::vector<Profile> profiles;
    for (const auto& path : paths) profiles.push_back(ParseProfile(read(path), path.filename().string(), false));
    if (user) profiles.push_back(ParseProfile(read(*user), user->filename().string(), true));
    return profiles;
}

}
