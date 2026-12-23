#include "prx/libSceAgcDriver/Execution/include/Profiles.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    ++failures;
}

AgcDriver::HostGpuFacts SmallBarNvidia() {
    AgcDriver::HostGpuFacts gpu;
    gpu.name = "Test GPU";
    gpu.type = "discrete";
    gpu.driverName = "NVIDIA";
    gpu.vendorId = 0x10de;
    gpu.deviceId = 0x1e81;
    gpu.deviceLocalMiB = 8192;
    gpu.memory = AgcDriver::HostMemoryFacts{256, 4096, false, true};
    return gpu;
}

AgcDriver::ProfileCapabilities Capabilities() {
    return AgcDriver::DescribeProfileCapabilities(SmallBarNvidia(), "windows", 8, 32768);
}

AgcDriver::ProfileEnvironment NoEnvironment() {
    AgcDriver::ProfileEnvironment environment;
    environment.value = [](const std::string&) -> std::optional<std::string> { return std::nullopt; };
    return environment;
}

bool Throws(std::string_view text, const char* expected) {
    try {
        static_cast<void>(AgcDriver::ParseProfile(text, "bad.profile", false));
    } catch (const std::invalid_argument& error) {
        return std::string(error.what()).find(expected) != std::string::npos;
    }
    return false;
}

const AgcDriver::ResolvedSetting* Setting(const AgcDriver::ProfileResolution& resolution, const std::string& name) {
    for (const auto& item : resolution.settings)
        if (item.name == name) return &item;
    return nullptr;
}

const AgcDriver::ResolvedStrategy* Strategy(const AgcDriver::ProfileResolution& resolution, const std::string& group) {
    for (const auto& item : resolution.strategies)
        if (item.group == group) return &item;
    return nullptr;
}

void CapabilitiesAreDescribed() {
    const auto capabilities = Capabilities();
    Check(capabilities.at("gpu_vendor") == "nvidia" && capabilities.at("gpu_device_id") == "0x1e81" && capabilities.at("driver") == "nvidia", "the GPU identity was not described");
    Check(capabilities.at("rebar") == "no" && capabilities.at("host_visible_device_local_mib") == "256", "a 256 MiB BAR window was not described as no Resizable BAR");
    Check(capabilities.at("host_import") == "supported" && capabilities.at("placed_maps") == "unsupported", "the import and placed map support was not described");
    Check(capabilities.at("os") == "windows" && capabilities.at("cpu_threads") == "8", "the OS or CPU was not described");
    Check(capabilities.count("title") == 0, "the title was described as a capability");
    auto gpu = SmallBarNvidia();
    gpu.memory.hostVisibleDeviceLocalMiB = 8192;
    gpu.memory.hostImport = false;
    gpu.vendorId = 0x1002;
    const auto other = AgcDriver::DescribeProfileCapabilities(gpu, "linux", std::nullopt, std::nullopt);
    Check(other.at("rebar") == "yes" && other.at("host_import") == "unsupported" && other.at("gpu_vendor") == "amd", "a Resizable BAR AMD GPU without import was not described");
    Check(other.at("cpu_threads") == "unknown" && other.at("memory_mib") == "unknown", "absent facts were not described as unknown");
    std::set<std::string> keys;
    for (const auto& [key, value] : Capabilities()) keys.insert(key);
    Check(keys == std::set<std::string>(AgcDriver::ProfileCapabilityKeys().begin(), AgcDriver::ProfileCapabilityKeys().end()), "the described capabilities differ from the documented keys");
}

void ProfilesAreParsed() {
    const auto profile = AgcDriver::ParseProfile(
        "# small BAR\n"
        "[match]\n"
        "gpu_vendor = nvidia, amd\n"
        "cpu_threads >= 8\n"
        "rebar = no\r\n"
        "[strategies]\n"
        "draw_inputs = in_place\n"
        "[settings]\n"
        "APS5_PM4_RING = 32\n",
        "small-bar.profile", false);
    Check(profile.match.size() == 3 && profile.match[0].values == std::vector<std::string>{"nvidia", "amd"} && profile.match[1].op == ">=", "the match conditions were not parsed");
    Check(profile.strategies.size() == 1 && profile.strategies[0].second == "in_place", "the strategy choice was not parsed");
    Check(profile.settings.size() == 1 && profile.settings[0].first == "APS5_PM4_RING" && profile.settings[0].second == "32", "the setting was not parsed");
    Check(AgcDriver::LayerOf(profile) == AgcDriver::ProfileLayer::Hardware, "a hardware-only match is not the hardware layer");
    Check(AgcDriver::LayerOf(AgcDriver::ParseProfile("[settings]\nAPS5_PM4_RING = 1\n", "d.profile", false)) == AgcDriver::ProfileLayer::Defaults, "a profile without match is not the defaults layer");
    Check(AgcDriver::LayerOf(AgcDriver::ParseProfile("[match]\nos = windows\n[settings]\nAPS5_PM4_RING = 1\n", "u.profile", true)) == AgcDriver::ProfileLayer::User, "the user profile is not the user layer");
}

void MistakesAreNamed() {
    Check(Throws("[match]\ngpu = nvidia\n[settings]\nAPS5_X = 1\n", "bad.profile:2: unknown capability gpu"), "an unknown capability was accepted");
    Check(Throws("[match]\ntitle = PPSA00001\n[settings]\nAPS5_X = 1\n", "bad.profile:2: unknown capability title"), "a title match was accepted");
    Check(Throws("[strategies]\nwrites = fast\n", "unknown strategy group writes"), "an unknown strategy group was accepted");
    Check(Throws("[strategies]\ndraw_inputs = fast\n", "unknown option fast for draw_inputs; known: default, copied, in_place"), "an unknown option was accepted or not listed");
    Check(Throws("[settings]\nANYPS5_GPU = 1\n", "a setting must be an APS5_ variable"), "a non-APS5 setting was accepted");
    Check(Throws("[settings]\nAPS5_X = 1\nAPS5_X = 2\n", "APS5_X is set twice"), "a duplicate setting was accepted");
    Check(Throws("[extra]\n", "unknown section [extra]"), "an unknown section was accepted");
    Check(Throws("APS5_X = 1\n", "before the first section"), "a line outside a section was accepted");
    Check(Throws("[match]\ncpu_threads >= many\n[settings]\nAPS5_X = 1\n", "needs one whole number"), "a non-numeric comparison was accepted");
    Check(Throws("[settings]\nAPS5_X >= 1\n", "only = is allowed"), "a comparison was accepted in settings");
    Check(Throws("[match]\nos = windows\n", "chooses no strategy and sets no variable"), "an empty profile was accepted");
    Check(Throws("[match]\nos = windows,\n[settings]\nAPS5_X = 1\n", "an empty value"), "an empty list value was accepted");
}

void ConditionsAreEvaluated() {
    const auto capabilities = Capabilities();
    Check(!AgcDriver::UnmetCondition({"gpu_vendor", "=", {"AMD", "NVIDIA"}}, capabilities), "a case-insensitive list match failed");
    Check(AgcDriver::UnmetCondition({"gpu_vendor", "!=", {"nvidia"}}, capabilities) == std::optional<std::string>("gpu_vendor is nvidia, needs != nvidia"), "an excluded vendor was not described");
    Check(!AgcDriver::UnmetCondition({"cpu_threads", ">=", {"8"}}, capabilities) && AgcDriver::UnmetCondition({"cpu_threads", ">", {"8"}}, capabilities), "a numeric comparison was wrong");
    Check(!AgcDriver::UnmetCondition({"memory_mib", "<", {"65536"}}, capabilities) && AgcDriver::UnmetCondition({"memory_mib", "<=", {"16384"}}, capabilities), "a numeric upper bound was wrong");
    auto unknown = capabilities;
    unknown["cpu_threads"] = "unknown";
    Check(AgcDriver::UnmetCondition({"cpu_threads", ">=", {"1"}}, unknown) == std::optional<std::string>("cpu_threads is unknown, needs >= 1"), "an unknown capability met a condition");
    Check(AgcDriver::UnmetCondition({"cpu_threads", "!=", {"4"}}, unknown).has_value(), "an unknown capability met an exclusion");
}

void LayersResolveInOrder() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[match]\ngpu_vendor = nvidia\n[strategies]\ndraw_inputs = copied\n[settings]\nAPS5_PM4_RING = 64\n", "nvidia.profile", false),
        AgcDriver::ParseProfile("[strategies]\ndraw_inputs = in_place\nhandoff_spin = on\n[settings]\nAPS5_PM4_RING = 16\nAPS5_STALL_WATCHDOG_SECS = 30\n", "defaults.profile", false),
        AgcDriver::ParseProfile("[match]\nrebar = no\ncpu_threads <= 8\n[strategies]\nhandoff_spin = off\n", "small.profile", false),
        AgcDriver::ParseProfile("[match]\ngpu_vendor = amd\n[settings]\nAPS5_PM4_RING = 8\n", "amd.profile", false),
        AgcDriver::ParseProfile("[settings]\nAPS5_HANDOFF_SPIN_US = 50\n", "mine.profile", true),
    };
    const auto resolution = AgcDriver::ResolveProfiles(Capabilities(), profiles, NoEnvironment());
    Check(Strategy(resolution, "draw_inputs")->option == "copied" && Strategy(resolution, "draw_inputs")->origin == "nvidia.profile (hardware)", "the hardware layer did not win over the defaults");
    Check(Strategy(resolution, "handoff_spin")->option == "off", "a second hardware profile did not win over the defaults");
    Check(Strategy(resolution, "image_slabs")->option == "default" && Strategy(resolution, "image_slabs")->origin == "built-in default", "an unchosen group is not the built-in default");
    const auto* ring = Setting(resolution, "APS5_PM4_RING");
    Check(ring != nullptr && ring->value == "64" && ring->origin == "nvidia.profile (hardware)", "the hardware setting did not win");
    const auto* spin = Setting(resolution, "APS5_HANDOFF_SPIN_US");
    Check(spin != nullptr && spin->value == "50" && spin->origin == "mine.profile (user)", "the user setting did not win over a lower strategy");
    const auto* copied = Setting(resolution, "APS5_NO_DRAW_INPUTS_IN_PLACE");
    Check(copied != nullptr && copied->origin == "strategy draw_inputs=copied from nvidia.profile (hardware)", "the chosen option's variable is missing or misattributed");
    Check(Setting(resolution, "APS5_DRAW_INPUTS_IN_PLACE") == nullptr, "a replaced option still set its variable");
    Check(Setting(resolution, "APS5_STALL_WATCHDOG_SECS") != nullptr, "a defaults setting nothing overrides was dropped");
    bool skipped = false;
    for (const auto& profile : resolution.profiles)
        if (profile.name == "amd.profile") skipped = !profile.applied && profile.reason == "gpu_vendor is nvidia, needs = amd";
    Check(skipped, "a profile for other hardware was not skipped with its reason");
    Check(resolution.profiles.front().name == "defaults.profile" && resolution.profiles.back().name == "mine.profile", "the profiles are not listed in layer order");
}

void RequirementsRejectOptions() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[strategies]\nimage_slabs = on\n", "defaults.profile", false),
        AgcDriver::ParseProfile("[match]\nos = windows\n[strategies]\naddress_staging = in_place\n", "windows.profile", false),
    };
    const auto resolution = AgcDriver::ResolveProfiles(Capabilities(), profiles, NoEnvironment());
    const auto* slabs = Strategy(resolution, "image_slabs");
    Check(slabs->option == "default" && slabs->rejected.size() == 1 && slabs->rejected[0] == "on from defaults.profile (defaults): gpu_vendor is nvidia, needs != nvidia", "an option whose requirement fails was not rejected with its reason");
    Check(Setting(resolution, "APS5_IMAGE_SLABS") == nullptr, "a rejected option set its variable");
    Check(Strategy(resolution, "address_staging")->option == "in_place" && Setting(resolution, "APS5_NO_BDA_STAGING") != nullptr && Setting(resolution, "APS5_NO_ATOMIC_STAGING") != nullptr, "an option whose requirement holds was not chosen");
    auto noImport = Capabilities();
    noImport["host_import"] = "unsupported";
    const auto fallback = AgcDriver::ResolveProfiles(noImport, profiles, NoEnvironment());
    Check(Strategy(fallback, "address_staging")->option == "default" && Setting(fallback, "APS5_NO_BDA_STAGING") == nullptr, "a GPU without host import kept the in-place option");
}

void DrawInputsResolveAsOneGroup() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[match]\ngpu_vendor = nvidia\n[settings]\nAPS5_NO_DRAW_INPUTS_IN_PLACE = 1\n", "nvidia.profile", false),
        AgcDriver::ParseProfile("[strategies]\ndraw_inputs = in_place\n", "mine.profile", true),
    };
    const auto upper = AgcDriver::ResolveProfiles(Capabilities(), profiles, NoEnvironment());
    Check(Setting(upper, "APS5_NO_DRAW_INPUTS_IN_PLACE") == nullptr && Setting(upper, "APS5_DRAW_INPUTS_IN_PLACE") != nullptr, "a user in-place choice did not replace a hardware copied setting");
    Check(upper.dropped.size() == 1 && upper.dropped[0] == "APS5_NO_DRAW_INPUTS_IN_PLACE: dropped, 1 from nvidia.profile (hardware) conflicts in draw_inputs with APS5_DRAW_INPUTS_IN_PLACE from strategy draw_inputs=in_place from mine.profile (user)", "the replaced draw input setting was not reported");
    Check(AgcDriver::FormatProfileReport(upper).find("\nAPS5_NO_DRAW_INPUTS_IN_PLACE: dropped, ") != std::string::npos, "the report does not list the dropped setting");
    std::vector<AgcDriver::Profile> lower{
        AgcDriver::ParseProfile("[strategies]\ndraw_inputs = in_place\n", "defaults.profile", false),
        AgcDriver::ParseProfile("[match]\ngpu_vendor = nvidia\n[settings]\nAPS5_NO_DRAW_INPUTS_IN_PLACE = 1\n", "nvidia.profile", false),
    };
    const auto copied = AgcDriver::ResolveProfiles(Capabilities(), lower, NoEnvironment());
    Check(Setting(copied, "APS5_DRAW_INPUTS_IN_PLACE") == nullptr && Setting(copied, "APS5_NO_DRAW_INPUTS_IN_PLACE") != nullptr, "a hardware copied setting did not replace a defaults in-place choice");
    std::vector<AgcDriver::Profile> same{AgcDriver::ParseProfile("[strategies]\ndraw_inputs = in_place\n[settings]\nAPS5_NO_DRAW_INPUTS_IN_PLACE = 1\n", "defaults.profile", false)};
    const auto direct = AgcDriver::ResolveProfiles(Capabilities(), same, NoEnvironment());
    Check(Setting(direct, "APS5_DRAW_INPUTS_IN_PLACE") == nullptr && Setting(direct, "APS5_NO_DRAW_INPUTS_IN_PLACE") != nullptr, "a direct setting did not win over the strategy of the same file");
    AgcDriver::ProfileEnvironment copiedEnvironment;
    copiedEnvironment.value = [](const std::string& name) -> std::optional<std::string> {
        if (name == "APS5_NO_DRAW_INPUTS_IN_PLACE") return std::string("1");
        return std::nullopt;
    };
    const auto environment = AgcDriver::ResolveProfiles(Capabilities(), profiles, copiedEnvironment);
    const auto* kept = Setting(environment, "APS5_NO_DRAW_INPUTS_IN_PLACE");
    Check(kept != nullptr && kept->environment && kept->value == "1" && Setting(environment, "APS5_DRAW_INPUTS_IN_PLACE") == nullptr, "a profile choice replaced the environment's copied draw inputs in the report");
    Check(environment.dropped.size() == 1 && environment.dropped[0] == "APS5_DRAW_INPUTS_IN_PLACE: dropped, 1 from strategy draw_inputs=in_place from mine.profile (user) conflicts in draw_inputs with APS5_NO_DRAW_INPUTS_IN_PLACE from the environment", "the in-place choice the environment overrides was not reported as dropped");
    AgcDriver::ProfileEnvironment inPlaceEnvironment;
    inPlaceEnvironment.value = [](const std::string& name) -> std::optional<std::string> {
        if (name == "APS5_DRAW_INPUTS_IN_PLACE") return std::string("1");
        return std::nullopt;
    };
    const auto inPlace = AgcDriver::ResolveProfiles(Capabilities(), lower, inPlaceEnvironment);
    Check(Setting(inPlace, "APS5_NO_DRAW_INPUTS_IN_PLACE") == nullptr && Setting(inPlace, "APS5_DRAW_INPUTS_IN_PLACE")->environment, "a profile copied setting stayed over the environment's in-place choice");
    std::vector<AgcDriver::Profile> staging{AgcDriver::ParseProfile("[strategies]\naddress_staging = in_place\n", "defaults.profile", false)};
    const auto together = AgcDriver::ResolveProfiles(Capabilities(), staging, NoEnvironment());
    Check(Setting(together, "APS5_NO_BDA_STAGING") != nullptr && Setting(together, "APS5_NO_ATOMIC_STAGING") != nullptr && together.dropped.empty(), "variables of one option were dropped as conflicting");
}

void UserLayerWinsAndEnvironmentWinsOverAll() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[match]\nos = windows\n[settings]\nAPS5_PM4_RING = 64\nAPS5_STALL_WATCHDOG_SECS = 5\n", "windows.profile", false),
        AgcDriver::ParseProfile("[settings]\nAPS5_PM4_RING = 4\n", "mine.profile", true),
    };
    AgcDriver::ProfileEnvironment environment;
    environment.value = [](const std::string& name) -> std::optional<std::string> {
        if (name == "APS5_STALL_WATCHDOG_SECS") return std::string("0");
        return std::nullopt;
    };
    const auto resolution = AgcDriver::ResolveProfiles(Capabilities(), profiles, environment);
    const auto* ring = Setting(resolution, "APS5_PM4_RING");
    Check(ring->value == "4" && ring->origin == "mine.profile (user)" && !ring->environment, "the user layer did not win");
    const auto* watchdog = Setting(resolution, "APS5_STALL_WATCHDOG_SECS");
    Check(watchdog->environment && watchdog->value == "0" && watchdog->asked == "5", "a variable set in the environment was overridden");
}

void StrategiesAreWellFormed() {
    std::set<std::string> variables;
    std::set<std::string> groups;
    for (const auto& group : AgcDriver::BuiltInStrategies()) {
        Check(groups.insert(group.name).second, "a strategy group is listed twice");
        std::set<std::string> own;
        for (const auto& option : group.options) {
            Check(option.name != "default" && !option.settings.empty(), "an option is named default or sets nothing");
            for (const auto& [name, value] : option.settings) {
                own.insert(name);
                Check(name.rfind("APS5_", 0) == 0 && !value.empty(), "an option sets a variable outside APS5_ or an empty value");
            }
            for (const auto& requirement : option.requirements) {
                const auto& keys = AgcDriver::ProfileCapabilityKeys();
                Check(std::find(keys.begin(), keys.end(), requirement.key) != keys.end(), "a requirement names an unknown capability");
            }
        }
        for (const auto& name : own) Check(variables.insert(name).second, "two strategy groups set the same variable");
    }
}

void ReportIsStable() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[strategies]\nimage_slabs = on\n[settings]\nAPS5_PM4_RING = 16\n", "defaults.profile", false),
        AgcDriver::ParseProfile("[match]\ngpu_vendor = amd\n[settings]\nAPS5_PM4_RING = 8\n", "amd.profile", false),
    };
    const auto text = AgcDriver::FormatProfileReport(AgcDriver::ResolveProfiles(Capabilities(), profiles, NoEnvironment()));
    const std::string golden =
        "AnyPS5 profile report (format 1)\n"
        "[capabilities]\n"
        "os: windows\n"
        "cpu_threads: 8\n"
        "memory_mib: 32768\n"
        "gpu_vendor: nvidia\n"
        "gpu_device_id: 0x1e81\n"
        "gpu_type: discrete\n"
        "driver: nvidia\n"
        "device_local_mib: 8192\n"
        "host_visible_device_local_mib: 256\n"
        "rebar: no\n"
        "host_import: supported\n"
        "placed_maps: unsupported\n"
        "[profiles]\n"
        "defaults.profile: defaults, applied\n"
        "amd.profile: hardware, skipped, gpu_vendor is nvidia, needs = amd\n"
        "[strategies]\n"
        "address_staging: default from built-in default\n"
        "draw_inputs: default from built-in default\n"
        "handoff_spin: default from built-in default\n"
        "image_slabs: default from built-in default\n"
        "image_slabs rejected: on from defaults.profile (defaults): gpu_vendor is nvidia, needs != nvidia\n"
        "resident_ranges: default from built-in default\n"
        "[settings]\n"
        "APS5_PM4_RING: 16 from defaults.profile (defaults)\n";
    Check(text == golden, "the profile report differs from the golden text");
    Check(AgcDriver::FormatProfileReport(AgcDriver::ResolveProfiles(Capabilities(), {}, NoEnvironment())).find("[profiles]\nnone\n") != std::string::npos, "an empty profile set is not reported as none");
}

void SettingsAreChecked() {
    std::vector<AgcDriver::Profile> profiles{
        AgcDriver::ParseProfile("[strategies]\nimage_slabs = on\n[settings]\nAPS5_NO_TARGET_MEMO = 1\n", "defaults.profile", false),
        AgcDriver::ParseProfile("[match]\ngpu_vendor = amd\n[settings]\nAPS5_IMAGE_SLABS = 1\nAPS5_IMAGE_SLBAS = 1\n", "amd.profile", false),
    };
    const auto variables = AgcDriver::StrategyVariables();
    Check(std::is_sorted(variables.begin(), variables.end()) && std::find(variables.begin(), variables.end(), "APS5_IMAGE_SLABS") != variables.end(), "the strategy variables are not listed in order");
    bool accepted = true;
    try {
        AgcDriver::CheckProfileSettings({profiles[0]}, [&](const std::string& name) { return name == "APS5_NO_TARGET_MEMO" || std::find(variables.begin(), variables.end(), name) != variables.end(); });
    } catch (const std::invalid_argument&) {
        accepted = false;
    }
    Check(accepted, "a strategy variable or a settable switch was refused");
    bool refused = false;
    try {
        AgcDriver::CheckProfileSettings({profiles[0]}, [&](const std::string& name) { return std::find(variables.begin(), variables.end(), name) != variables.end(); });
    } catch (const std::invalid_argument& error) {
        refused = std::string(error.what()).find("profile defaults.profile:4: setting APS5_NO_TARGET_MEMO is not one a profile can set") != std::string::npos;
    }
    Check(refused, "a variable no reader takes from profiles was accepted");
    bool misspelled = false;
    try {
        AgcDriver::CheckProfileSettings(profiles, [&](const std::string& name) { return name == "APS5_NO_TARGET_MEMO" || std::find(variables.begin(), variables.end(), name) != variables.end(); });
    } catch (const std::invalid_argument& error) {
        misspelled = std::string(error.what()).find("profile amd.profile:5: setting APS5_IMAGE_SLBAS is not one a profile can set") != std::string::npos;
    }
    Check(misspelled, "a misspelled variable in a profile that does not apply on this machine was accepted");
}

void PublishedSettingsYieldToTheEnvironment() {
    Check(AgcDriver::ProfileOr("APS5_DRAW_INPUTS_IN_PLACE", nullptr) == nullptr, "a value was read before profiles were published");
    static const AgcDriver::ProfileSettingValues published{{"APS5_NO_DRAW_INPUTS_IN_PLACE", "1"}, {"APS5_HANDOFF_SPIN_US", "0"}};
    AgcDriver::PublishedProfileSettings().store(&published);
    Check(std::string(AgcDriver::ProfileOr("APS5_HANDOFF_SPIN_US", nullptr)) == "0", "a published value was not read");
    Check(std::string(AgcDriver::ProfileOr("APS5_HANDOFF_SPIN_US", "40")) == "40", "a published value won over the environment");
    Check(AgcDriver::ProfileOr("APS5_IMAGE_SLABS", nullptr) == nullptr, "an unpublished variable was read as set");
    const auto profiled = AgcDriver::ResolveDrawInputs(nullptr, nullptr);
    Check(profiled.copied && !profiled.inPlace, "the profile's draw input choice was not used");
    const auto environment = AgcDriver::ResolveDrawInputs(nullptr, "1");
    Check(!environment.copied && environment.inPlace, "the profile's copied choice overrode the environment's in-place choice");
    const auto both = AgcDriver::ResolveDrawInputs("1", "1");
    Check(both.copied && !both.inPlace, "the environment's copy no longer wins over its in-place choice");
    Check(std::string(AgcDriver::ProfiledVariable("APS5_NO_DRAW_INPUTS_IN_PLACE")) == "1" && AgcDriver::ProfiledVariable("APS5_DRAW_INPUTS_IN_PLACE") == nullptr, "the memory policy lookup did not see the profile's draw input choice");
    Check(std::string(AgcDriver::ProfiledVariable("APS5_HANDOFF_SPIN_US")) == "0", "the memory policy lookup did not read a published setting");
    AgcDriver::PublishedProfileSettings().store(nullptr);
}

void GpuChangeKeepsOnlyMatchingSettings() {
    const AgcDriver::ProfileSettingValues slabs{{"APS5_IMAGE_SLABS", "1"}};
    Check(!AgcDriver::ProfileGpuChange("AMD GPU", slabs, "NVIDIA GPU", slabs), "a device change with the same settings was refused");
    const auto change = AgcDriver::ProfileGpuChange("AMD GPU", slabs, "NVIDIA GPU", {});
    Check(change && *change == "ANYPS5_PROFILES: the profiles were applied for the GPU AMD GPU, and the device now uses NVIDIA GPU, for which they choose other settings; set ANYPS5_GPU to keep one GPU", "a device change that the profiles resolve differently was accepted");
    std::vector<AgcDriver::Profile> profiles{AgcDriver::ParseProfile("[strategies]\nimage_slabs = on\n", "defaults.profile", false)};
    auto amd = SmallBarNvidia();
    amd.vendorId = 0x1002;
    const auto first = AgcDriver::ResolveProfiles(AgcDriver::DescribeProfileCapabilities(amd, "windows", 8, 32768), profiles, NoEnvironment());
    const auto second = AgcDriver::ResolveProfiles(Capabilities(), profiles, NoEnvironment());
    const auto effective = [](const AgcDriver::ProfileResolution& resolution) {
        AgcDriver::ProfileSettingValues values;
        for (const auto& setting : resolution.settings)
            if (!setting.environment) values.emplace(setting.name, setting.value);
        return values;
    };
    Check(AgcDriver::ProfileGpuChange("AMD GPU", effective(first), "NVIDIA GPU", effective(second)).has_value(), "image slabs chosen on an AMD GPU were kept for an NVIDIA GPU");
}

void SettingIsParsed() {
    Check(!AgcDriver::ParseProfilesSetting(nullptr) && !AgcDriver::ParseProfilesSetting("") && !AgcDriver::ParseProfilesSetting("0"), "an unset, empty or 0 setting turned profiles on");
    Check(AgcDriver::ParseProfilesSetting("profiles") == std::optional<std::filesystem::path>("profiles"), "a directory setting was not kept");
}

void ProfilesAreLoaded() {
    const auto directory = std::filesystem::temp_directory_path() / ("anyps5-profiles-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto write = [](const std::filesystem::path& path, const char* text) { std::ofstream(path, std::ios::binary) << text; };
    write(directory / "b.profile", "[settings]\nAPS5_PM4_RING = 2\n");
    write(directory / "a.profile", "[settings]\nAPS5_PM4_RING = 1\n");
    write(directory / "notes.txt", "not a profile");
    write(directory / "mine.ini", "[settings]\nAPS5_PM4_RING = 3\n");
    const auto profiles = AgcDriver::LoadProfiles(directory, directory / "mine.ini");
    Check(profiles.size() == 3 && profiles[0].name == "a.profile" && profiles[1].name == "b.profile" && profiles[2].name == "mine.ini" && profiles[2].user, "the profiles were not loaded in name order with the user file last");
    bool missing = false;
    try {
        static_cast<void>(AgcDriver::LoadProfiles(directory / "absent", std::nullopt));
    } catch (const std::runtime_error& error) {
        missing = std::string(error.what()).find("ANYPS5_PROFILES must name a directory") != std::string::npos;
    }
    Check(missing, "a missing directory was not reported");
    write(directory / "c.profile", "[settings]\nANYPS5_GPU = 1\n");
    bool invalid = false;
    try {
        static_cast<void>(AgcDriver::LoadProfiles(directory, std::nullopt));
    } catch (const std::invalid_argument& error) {
        invalid = std::string(error.what()).find("profile c.profile:2:") != std::string::npos;
    }
    Check(invalid, "an invalid profile file was not reported by name and line");
    std::error_code error;
    std::filesystem::remove_all(directory, error);
}

}

int main() {
    CapabilitiesAreDescribed();
    ProfilesAreParsed();
    MistakesAreNamed();
    ConditionsAreEvaluated();
    LayersResolveInOrder();
    RequirementsRejectOptions();
    DrawInputsResolveAsOneGroup();
    UserLayerWinsAndEnvironmentWinsOverAll();
    StrategiesAreWellFormed();
    ReportIsStable();
    SettingsAreChecked();
    PublishedSettingsYieldToTheEnvironment();
    GpuChangeKeepsOnlyMatchingSettings();
    SettingIsParsed();
    ProfilesAreLoaded();
    return failures == 0 ? 0 : 1;
}
