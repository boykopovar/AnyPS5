#include "prx/libSceNpTrophy2/include/TitleTrophies.hpp"
#include "prx/libSceNpTrophy2/include/NpTrophy2Constants.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace NpTrophy2 {

namespace {

bool tracing() {
    static const bool trace = std::getenv("APS5_TRACE_UDS") != nullptr;
    return trace;
}

std::string labelled(const char* format, std::uint32_t serviceLabel) {
    char path[64];
    std::snprintf(path, sizeof(path), format, static_cast<unsigned>(serviceLabel));
    return path;
}

std::optional<std::string> readTitleFile(const std::string& guestPath) {
    const auto path = ResolveArchivedPath_nid_no_patch(guestPath.c_str());
    const bool archived = AppArchiveOnly_nid_no_patch(path);
    AppArchiveNode node{};
    if (archived) {
        if (!AppArchiveLookup_nid_no_patch(path, &node) || node.Directory) throw std::runtime_error("cannot open " + guestPath + " in app0.zar");
    } else {
        std::error_code error;
        const bool exists = std::filesystem::exists(path, error);
        if (error) throw std::filesystem::filesystem_error("cannot check the file", path, error);
        if (!exists) return std::nullopt;
    }
    const auto size = archived ? node.Size : std::filesystem::file_size(path);
    if (size > MaxUcpSize) throw std::runtime_error("it has " + std::to_string(size) + " bytes, more than " + std::to_string(MaxUcpSize));
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (archived) {
        if (size && AppArchiveRead_nid_no_patch(node.Handle, 0, bytes.data(), size) != size)
            throw std::runtime_error("cannot read " + guestPath + " in app0.zar");
        return bytes;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) throw std::runtime_error("cannot read " + path.string());
    return bytes;
}

template <typename TParsed, typename TParse>
std::optional<TParsed> loadTitleFile(const std::string& guestPath, const char* without, TParse parse) {
    std::optional<std::string> bytes;
    try {
        bytes = readTitleFile(guestPath);
    } catch (const std::runtime_error& error) {
        WriteLogLine(stderr, "[trophy] %s is not used, so %s: %s\n", guestPath.c_str(), without, error.what());
        return std::nullopt;
    }
    if (!bytes) {
        if (tracing()) WriteLogLine(stderr, "[uds] %s does not exist, so %s\n", guestPath.c_str(), without);
        return std::nullopt;
    }
    try {
        return parse(*bytes);
    } catch (const std::runtime_error& error) {
        WriteLogLine(stderr, "[trophy] %s is malformed, so %s: %s\n", guestPath.c_str(), without, error.what());
        return std::nullopt;
    }
}

std::string counted(std::size_t count, const char* one, const char* many) {
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

bool firstProblem(const std::string& rule) {
    static std::mutex mutex;
    static std::set<std::string> reported;
    std::lock_guard lock(mutex);
    return reported.insert(rule).second;
}

}

std::string PackagePath(std::uint32_t serviceLabel) {
    return labelled("/app0/sce_sys/trophy2/trophy%02u.ucp", serviceLabel);
}

std::string StatRulesPath(std::uint32_t serviceLabel) {
    return labelled("/app0/sce_sys/uds/uds%02u.ucp", serviceLabel);
}

TitleTrophies LoadTitleTrophies(std::uint32_t serviceLabel, std::string_view language) {
    TitleTrophies title;
    const auto packagePath = PackagePath(serviceLabel);
    title.package = loadTitleFile<TrophyPackage>(packagePath, "trophy queries report placeholders and stats unlock no trophies",
                                                 [language](std::string_view bytes) { return ParseTrophyPackage(bytes, language); });
    if (title.package) {
        WriteLogLine(stderr, "[trophy] %s: %s, %s, texts in %s\n", packagePath.c_str(), counted(title.package->trophies.size(), "trophy", "trophies").c_str(),
                     counted(title.package->groups.size(), "group", "groups").c_str(), title.package->language.c_str());
        for (const auto& skipped : title.package->skipped) WriteLogLine(stderr, "[trophy] %s: %s\n", packagePath.c_str(), skipped.c_str());
    }
    const auto rulesPath = StatRulesPath(serviceLabel);
    title.rules = loadTitleFile<StatRules>(rulesPath, "posted events update no stats", [](std::string_view bytes) { return ParseStatRules(bytes); });
    if (title.rules) {
        std::size_t count = 0;
        for (const auto& [name, rules] : title.rules->events) count += rules.size();
        WriteLogLine(stderr, "[trophy] %s: %s, %s for %s\n", rulesPath.c_str(), counted(title.rules->stats.size(), "stat", "stats").c_str(), counted(count, "rule", "rules").c_str(),
                     counted(title.rules->events.size(), "event", "events").c_str());
        for (const auto& skipped : title.rules->skipped) WriteLogLine(stderr, "[trophy] %s: %s\n", rulesPath.c_str(), skipped.c_str());
    }
    return title;
}

const TitleTrophies& Title(std::uint32_t serviceLabel) {
    static std::mutex mutex;
    static std::map<std::uint32_t, std::unique_ptr<const TitleTrophies>> titles;
    std::lock_guard lock(mutex);
    auto& title = titles[serviceLabel];
    if (!title) title = std::make_unique<const TitleTrophies>(LoadTitleTrophies(serviceLabel, LanguageTag(SystemServiceConsoleLanguage("libSceNpTrophy2"))));
    return *title;
}

const TrophyPackage* Package(std::uint32_t serviceLabel) {
    const auto& title = Title(serviceLabel);
    return title.package ? &*title.package : nullptr;
}

void CopyText(char* destination, std::size_t size, std::string_view text) {
    if (size == 0) throw std::invalid_argument("text cannot be copied into an empty buffer");
    auto length = std::min(text.size(), size - 1);
    while (length > 0 && length < text.size() && (static_cast<unsigned char>(text[length]) & 0xC0u) == 0x80u) --length;
    std::memcpy(destination, text.data(), length);
    destination[length] = '\0';
}

int CopyIcon(int context, IconKind kind, std::int32_t id, void* buffer, std::size_t* size, const char* caller) {
    const auto owner = FindContext(context);
    const auto* package = owner ? Package(owner->serviceLabel) : nullptr;
    const std::string* icon = nullptr;
    if (package != nullptr) {
        const std::map<std::int32_t, std::string>* icons = nullptr;
        if (kind == IconKind::Game && package->gameIcon) icon = &*package->gameIcon;
        if (kind == IconKind::Group) icons = &package->groupIcons;
        if (kind == IconKind::Trophy) icons = &package->trophyIcons;
        if (kind == IconKind::Reward) icons = &package->rewardIcons;
        if (icons != nullptr) {
            if (const auto found = icons->find(id); found != icons->end()) icon = &found->second;
        }
    }
    const auto writeSize = [size, caller](std::size_t value) {
        if (!GuestCopyOut_nid_no_patch(size, &value, sizeof(value))) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    };
    if (icon == nullptr) {
        if (size != nullptr) writeSize(NP_TROPHY2_ICON_SIZE_NONE);
        return SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND;
    }
    if (size == nullptr) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    if (kind == IconKind::Trophy || kind == IconKind::Reward) {
        const auto trophy = package->trophies.find(id);
        if (trophy != package->trophies.end() && trophy->second.hidden && !UnlockedBy(owner->userId, owner->serviceLabel)(id)) {
            throw std::runtime_error(std::string(caller) + ": trophy " + std::to_string(id) + " is hidden and locked, and whether the console gives out its icon is not known");
        }
    }
    if (buffer == nullptr) {
        writeSize(icon->size());
        return SCE_NP_TROPHY2_OK;
    }
    std::size_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&capacity, size, sizeof(capacity))) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    if (capacity < icon->size()) {
        throw std::runtime_error(std::string(caller) + ": the buffer holds " + std::to_string(capacity) + " bytes and the icon " + std::to_string(icon->size()) + ", and the console's answer to that is not known");
    }
    if (!GuestCopyOut_nid_no_patch(buffer, icon->data(), icon->size())) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    writeSize(icon->size());
    return SCE_NP_TROPHY2_OK;
}

UnlockedQuery UnlockedBy(std::int32_t userId, std::uint32_t serviceLabel) {
    return [userId, serviceLabel](std::int32_t trophyId) { return TitleStore().UnlockTick(userId, serviceLabel, trophyId).has_value(); };
}

namespace {

bool Passes(const StatFilter& filter, const NpTrophy2EventProperty& property) {
    if (!filter.greaterThan) return property.value == filter.value;
    if (property.value) return *property.value > static_cast<std::uint64_t>(INT64_MAX) || static_cast<std::int64_t>(*property.value) > *filter.greaterThan;
    std::int64_t value = 0;
    const auto* end = property.text.data() + property.text.size();
    const auto [stop, error] = std::from_chars(property.text.data(), end, value);
    return error == std::errc{} && stop == end && value > *filter.greaterThan;
}

}

StatChanges ApplyStatRules(const StatRules& rules, const NpTrophy2Event& event, StatStore& stats, std::int32_t userId, std::uint32_t serviceLabel) {
    StatChanges changes;
    const auto matching = rules.events.find(event.name);
    if (matching == rules.events.end()) return changes;
    for (const auto& rule : matching->second) {
        if (rule.filter) {
            const auto filtered = std::find_if(event.properties.begin(), event.properties.end(), [&rule](const NpTrophy2EventProperty& candidate) { return candidate.path == rule.filter->path; });
            if (filtered == event.properties.end() || !Passes(*rule.filter, *filtered)) continue;
        }
        const auto& definition = rules.stats.at(rule.statId);
        const auto property = std::find_if(event.properties.begin(), event.properties.end(), [&rule](const NpTrophy2EventProperty& candidate) { return candidate.path == rule.input; });
        const auto where = event.name + " $." + rule.input + " for stat " + std::to_string(rule.statId);
        if (definition.enumScalar || definition.enumSet || definition.statusSet) {
            if (property == event.properties.end()) continue;
            const auto& scalarText = property->raw.empty() ? property->text : property->raw;
            const auto values = property->scalar ? std::vector<std::string>{scalarText} : property->items;
            if (values.empty() && (definition.enumScalar || definition.aggregation != StatAggregation::Latest)) continue;
            std::uint64_t mask = 0;
            std::uint64_t first = 0;
            bool firstSet = false;
            bool failed = false;
            for (const auto& value : values) {
                std::optional<std::uint64_t> id;
                const auto named = definition.enumValues->find(value);
                if (named != definition.enumValues->end()) id = named->second;
                else {
                    std::uint64_t number = 0;
                    const auto [stop, error] = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (error == std::errc{} && stop == value.data() + value.size()) id = number;
                }
                if (!id || *id >= 64) {
                    changes.problems.push_back({where, value + " is not an enum value of this statistic"});
                    failed = true;
                    break;
                }
                if (!firstSet) { first = *id; firstSet = true; }
                mask |= std::uint64_t{1} << *id;
            }
            if (failed) continue;
            if (definition.enumScalar) {
                stats.Set(userId, serviceLabel, rule.statId, first);
                changes.updates.push_back({rule.statId, first, rule.input});
                continue;
            }
            std::uint64_t next = mask;
            if (definition.aggregation == StatAggregation::Collection || definition.aggregation == StatAggregation::EachLatest) {
                next = stats.UpdateBits(userId, serviceLabel, rule.statId, definition.initial, mask, rule.convert == StatConvert::Reverse);
            } else {
                stats.Set(userId, serviceLabel, rule.statId, next);
            }
            changes.updates.push_back({rule.statId, next, rule.input});
            continue;
        }
        if (definition.aggregation == StatAggregation::Count && (rule.input.empty() || (property != event.properties.end() && property->scalar))) {
            const auto value = stats.Increment(userId, serviceLabel, rule.statId, definition.initial, definition.maximum);
            changes.updates.push_back({rule.statId, value, rule.input});
        } else if (property == event.properties.end()) {
            changes.problems.push_back({where, "the event has no such property"});
        } else if (definition.aggregation == StatAggregation::Count) {
            changes.problems.push_back({where, property->text + " is not a scalar property"});
        } else if (!property->value) {
            changes.problems.push_back({where, property->text + " is not an unsigned integer"});
        } else if (*property->value < definition.minimum || *property->value > definition.maximum) {
            changes.problems.push_back({where, property->text + " is not from " + std::to_string(definition.minimum) + " to " + std::to_string(definition.maximum)});
        } else if (definition.aggregation == StatAggregation::Max) {
            changes.updates.push_back({rule.statId, stats.Raise(userId, serviceLabel, rule.statId, std::max(*property->value, definition.initial)), rule.input});
        } else {
            stats.Set(userId, serviceLabel, rule.statId, *property->value);
            changes.updates.push_back({rule.statId, *property->value, rule.input});
        }
    }
    return changes;
}

std::vector<std::int32_t> ReachedTrophies(const TrophyPackage& package, const std::map<std::uint64_t, std::uint64_t>& stats, const UnlockedQuery& unlocked) {
    std::vector<std::int32_t> reached;
    for (const auto& [id, trophy] : package.trophies) {
        const auto condition = trophy.Condition();
        if (!condition) continue;
        const auto stat = stats.find(condition->statId);
        if (stat != stats.end() && condition->Reached(stat->second) && !unlocked(id)) reached.push_back(id);
    }
    return reached;
}

std::optional<std::int32_t> PlatinumToUnlock(const TrophyPackage& package, std::int32_t trophyId, const UnlockedQuery& unlocked) {
    const auto trophy = package.trophies.find(trophyId);
    if (trophy == package.trophies.end() || !trophy->second.platinumId) return std::nullopt;
    const auto platinumId = *trophy->second.platinumId;
    const auto platinum = package.trophies.find(platinumId);
    if (platinum == package.trophies.end() || platinum->second.grade != GradePlatinum || unlocked(platinumId)) return std::nullopt;
    for (const auto& [id, other] : package.trophies) {
        if (id != platinumId && other.platinumId == platinumId && !unlocked(id)) return std::nullopt;
    }
    return platinumId;
}

std::optional<std::string> PostedUnlockRefusal(const TrophyPackage& package, std::int32_t trophyId) {
    const auto trophy = package.trophies.find(trophyId);
    if (trophy == package.trophies.end()) return "the title's trophy data has no such trophy";
    if (trophy->second.grade == GradePlatinum) return "it is the platinum, which unlocks with the last trophy that names it";
    if (trophy->second.progressive) return "it is progressive and unlocks through its statistic";
    return std::nullopt;
}

std::optional<std::uint64_t> ProgressTarget(const TrophyDefinition& trophy) {
    if (!trophy.progressive) return std::nullopt;
    return trophy.target;
}

std::uint64_t TrophyProgress(const TrophyDefinition& trophy, std::optional<std::uint64_t> stat, bool unlocked) {
    const auto target = ProgressTarget(trophy);
    if (!target) throw std::invalid_argument("trophy " + std::to_string(trophy.id) + " is not progressive or has no target");
    if (unlocked) return *target;
    return std::min(stat.value_or(0), *target);
}

TrophyCounts CountTrophies(const TrophyPackage& package, std::optional<std::int32_t> group, const UnlockedQuery& unlocked) {
    TrophyCounts counts;
    for (const auto& [id, trophy] : package.trophies) {
        if (group && trophy.groupId != *group) continue;
        ++counts.trophies;
        ++counts.grades[static_cast<std::size_t>(trophy.grade)];
        if (!unlocked(id)) continue;
        ++counts.unlocked;
        ++counts.unlockedGrades[static_cast<std::size_t>(trophy.grade)];
    }
    return counts;
}

std::uint32_t TrophyCounts::Percentage() const {
    const auto points = [](const std::array<std::uint32_t, GradeBronze + 1>& counts) { return counts[GradeGold] * 6u + counts[GradeSilver] * 2u + counts[GradeBronze]; };
    const auto total = points(grades);
    return total == 0 ? 0 : points(unlockedGrades) * 100u / total;
}

}

extern "C" void NpTrophy2ApplyEvent_nid_no_patch(std::int32_t userId, std::uint32_t serviceLabel, const NpTrophy2Event& event) {
    const auto& title = NpTrophy2::Title(serviceLabel);
    if (!title.rules) return;
    const auto changes = NpTrophy2::ApplyStatRules(*title.rules, event, NpTrophy2::TitleStats(), userId, serviceLabel);
    for (const auto& problem : changes.problems) {
        if (NpTrophy2::firstProblem(problem.rule)) WriteLogLine(stderr, "[trophy] ignored %s: %s\n", problem.rule.c_str(), problem.reason.c_str());
    }
    if (NpTrophy2::tracing()) {
        for (const auto& update : changes.updates) {
            WriteLogLine(stderr, "[uds] stat %llu of user %d is %llu (%s $.%s)\n", static_cast<unsigned long long>(update.statId), userId,
                         static_cast<unsigned long long>(update.value), event.name.c_str(), update.input.c_str());
        }
    }
    if (changes.updates.empty() || !title.package) return;
    auto stats = NpTrophy2::TitleStats().Values(userId, serviceLabel);
    for (const auto& update : changes.updates) stats[update.statId] = update.value;
    for (const auto trophyId : NpTrophy2::ReachedTrophies(*title.package, stats, NpTrophy2::UnlockedBy(userId, serviceLabel))) NpTrophy2::RecordUnlock(userId, serviceLabel, trophyId);
}
