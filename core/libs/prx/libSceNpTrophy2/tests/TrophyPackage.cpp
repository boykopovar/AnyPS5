#include "prx/libSceNpTrophy2/include/TitleTrophies.hpp"
#include "prx/libSceNpTrophy2/include/TrophyPackage.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include "prx/libSceSystemService/LanguageLocale.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Files = std::vector<std::pair<std::string, std::string>>;

constexpr std::int32_t InitialUser = 0x10000000;

void check(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template <typename TAction>
std::string failure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void putBigEndian(std::string& data, std::size_t offset, std::uint64_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) data[offset + i] = static_cast<char>((value >> (8 * (size - 1 - i))) & 0xFF);
}

std::string ucp(const Files& files) {
    const std::size_t toc = 0x40;
    std::size_t offset = toc + 0x20 + files.size() * 0x40;
    std::size_t size = offset;
    for (const auto& [name, contents] : files) size += contents.size();
    std::string data(size, '\0');
    putBigEndian(data, 0, 0xB228C60A, 4);
    putBigEndian(data, 4, 1, 4);
    putBigEndian(data, 8, size, 8);
    putBigEndian(data, 0x10, files.size(), 4);
    putBigEndian(data, 0x14, toc, 4);
    std::size_t entry = toc + 0x20;
    for (const auto& [name, contents] : files) {
        data.replace(entry, name.size(), name);
        putBigEndian(data, entry + 0x20, offset, 8);
        putBigEndian(data, entry + 0x28, contents.size(), 8);
        data.replace(offset, contents.size(), contents);
        offset += contents.size();
        entry += 0x40;
    }
    return data;
}

const char TropConf[] = R"({"defaultLanguage":"en-US","trophies":[
    {"id":"0","grade":"P","hidden":false},
    {"id":"1","grade":"G","platinumTrophyId":"0","unlockCondition":{"udsStatId":"10","comparator":"ge","targetValue":"10","progressive":false}},
    {"id":"2","grade":"S","platinumTrophyId":0,"unlockCondition":{"udsStatId":20,"comparator":"gt","targetValue":100}},
    {"id":3,"grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"30","comparator":"le","targetValue":"5"}},
    {"id":"4","grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"30","comparator":"lt","targetValue":"3"}},
    {"id":"5","grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"40","comparator":"ge","targetValue":"5","progressive":true}},
    {"id":"6","grade":"B","groupId":"1","hidden":true,"hasReward":true,"platinumTrophyId":"-1"},
    {"id":"7","grade":"B","groupId":"1","unlockCondition":{"udsStatId":"10","comparator":"eq","targetValue":"-1"}}
]})";

const char TropMetaEnglish[] = R"({"metadata":{"titleMetadata":{"name":"Synthetic Game"},
    "trophyMetadata":[{"id":"0","name":"All of them","detail":"Unlock every trophy"},{"id":"1","name":"Ten","detail":"Reach ten"},
                      {"id":"6","name":"Secret","detail":"A hidden one","reward":"A hat"},{"id":"99","name":"Not a trophy"}],
    "groupMetadata":[{"id":"1","name":"Expansion"},{"id":"9","name":"Unused"}]}})";

const char TropMetaFrench[] = R"({"metadata":{"titleMetadata":{"name":"Jeu synth\u00e9tique"},"trophyMetadata":[{"id":"1","name":"Dix"}]}})";

const char StatsDefinition[] = R"({"statDefinitionArray":[
    {"statId":10,"dataType":"uint64","aggregation":"latest","minValue":"0"},
    {"statId":20,"dataType":"uint64","aggregation":"latest"},
    {"statId":30,"dataType":"uint32","aggregation":"latest"},
    {"statId":"40","dataType":"uint32","aggregation":"latest","maxValue":"50"},
    {"statId":50,"dataType":"uint64","aggregation":"sum"},
    {"statId":60,"dataType":"int32","aggregation":"latest"},
    {"statId":70,"dataType":"uint32","aggregation":"latest","maxValue":"5000000000"},
    {"dataType":"uint32","aggregation":"latest"},
    {"statId":80,"dataType":"int32","aggregation":"max","minValue":"0","initialValue":"0"},
    {"statId":90,"dataType":"uint32","aggregation":"max","initialValue":"3"},
    {"statId":100,"dataType":"int32","aggregation":"max","initialValue":"-1"},
    {"statId":110,"dataType":"int32","aggregation":"latest","minValue":"-5"}
]})";

const char StatsExtraction[] = R"({"statsExtractionRuleArray":[
    {"condition":{"eventName":"COLLECT"},"action":{"input":"$.counter","output":{"statId":10}}},
    {"condition":{"eventName":"COLLECT"},"action":{"input":"$.total","output":{"statId":20}}},
    {"condition":{"eventName":"TIME"},"action":{"input":"$.seconds","output":{"statId":30}}},
    {"condition":{"eventName":"STEPS"},"action":{"input":"$.player.steps","output":{"statId":"40"}}},
    {"condition":{"eventName":"SUM"},"action":{"input":"$.counter","output":{"statId":50}}},
    {"condition":{"eventName":"FILTERED","property":{"path":"$.level"}},"action":{"input":"$.counter","output":{"statId":10}}},
    {"condition":{"eventName":"COUNT"},"action":{"output":{"statId":10}}},
    {"condition":{"eventName":"BRACKETS"},"action":{"input":"$['counter']","output":{"statId":10}}},
    {"bad":1},
    {"condition":{"eventName":"PROGRESS","property":{"path":"$._trophy_id","comparator":"==","value":"5"}},"action":{"input":"$._trophy_progress","output":{"statId":80}}},
    {"condition":{"eventName":"PROGRESS","property":{"path":"$._trophy_id","comparator":"==","value":6}},"action":{"input":"$._trophy_progress","output":{"statId":90}}},
    {"condition":{"eventName":"RANGED","property":{"path":"$._trophy_id","comparator":">=","value":"5"}},"action":{"input":"$._trophy_progress","output":{"statId":80}}},
    {"condition":{"eventName":"NAMED","property":{"path":"$.mode","comparator":"==","value":"delta"}},"action":{"input":"$._trophy_progress","output":{"statId":80}}},
    {"condition":{"eventName":"EXTRA","property":{"path":"$._trophy_id","comparator":"==","value":"5"},"other":1},"action":{"input":"$._trophy_progress","output":{"statId":80}}}
]})";

std::string trophyPackage() {
    return ucp({{"tropconf.json", TropConf}, {"tropmeta_en-US.json", TropMetaEnglish}, {"tropmeta_fr-FR.json", TropMetaFrench}, {"trop0001.png", "not an image"}});
}

std::string statPackage() {
    return ucp({{"stats_definition.json", StatsDefinition}, {"stats_extraction.json", StatsExtraction}});
}

void testContainer() {
    const auto data = ucp({{"a.json", "{}"}, {"b.bin", std::string("\0\1\2", 3)}, {"a.json", "second"}});
    const auto files = NpTrophy2::ReadUcp(data);
    check(files.size() == 2 && files.at("a.json") == "{}" && files.at("b.bin") == std::string_view("\0\1\2", 3), "the container files were not read, or a repeated name replaced the first");
    check(NpTrophy2::ReadUcp(ucp({})).empty(), "an empty container was not read");
    const std::string longName(0x20, 'n');
    const auto named = NpTrophy2::ReadUcp(ucp({{longName, "x"}}));
    check(named.size() == 1 && named.begin()->first == longName, "a name that fills its 32 bytes was not read whole");
    auto padded = data + "trailing";
    check(NpTrophy2::ReadUcp(padded).size() == 2, "bytes after the container size were not ignored");

    for (std::size_t length = 0; length < data.size(); ++length) {
        check(!failure([&] { NpTrophy2::ReadUcp(std::string_view(data).substr(0, length)); }).empty(), "a truncated container was read");
    }
    check(contains(failure([&] { NpTrophy2::ReadUcp(std::string_view(data).substr(0, 0x3F)); }), "fewer than the 64-byte header"), "a short header was not named");
    auto corrupt = data;
    corrupt[0] = 0;
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "magic is 0x28c60a"), "a wrong magic was not named");
    corrupt = data;
    putBigEndian(corrupt, 4, 2, 4);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "version is 2"), "a wrong version was not named");
    corrupt = data;
    putBigEndian(corrupt, 8, 0x3F, 8);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "its size 0x3f"), "a size inside the header was accepted");
    corrupt = data;
    putBigEndian(corrupt, 8, data.size() + 1, 8);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "is not from the header size"), "a size past the file was accepted");
    corrupt = data;
    putBigEndian(corrupt, 0x10, 4097, 4);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "more than 4096"), "too many files were accepted");
    corrupt = data;
    putBigEndian(corrupt, 0x10, 40, 4);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "table of 40 files"), "a table past the size was accepted");
    corrupt = data;
    putBigEndian(corrupt, 0x14, data.size() + 1, 4);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "ends past its size"), "a table offset past the size was accepted");
    corrupt = data;
    putBigEndian(corrupt, 0x60 + 0x20, data.size() + 1, 8);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "its file \"a.json\""), "a file offset past the size was accepted");
    corrupt = data;
    putBigEndian(corrupt, 0x60 + 0x28, ~std::uint64_t{0}, 8);
    check(contains(failure([&] { NpTrophy2::ReadUcp(corrupt); }), "ends past its size"), "a file length past the size was accepted");
}

void testJson() {
    const auto value = NpTrophy2::ParseJson("\xEF\xBB\xBF {\"a\": [1, -2.5e+3, \"x\\u00e9\\ud83d\\ude00\\n\", true, false, null, {}], \"a\": 7, \"b\": \"12\"} ");
    check(value.kind == NpTrophy2::Json::Kind::Object && value.members.size() == 3, "an object was not parsed");
    check(value.Find("a") != nullptr && value.Find("a")->text == "7", "a repeated key did not keep its last value");
    const auto& list = value.members[0].second.items;
    check(list.size() == 7 && list[0].text == "1" && list[1].text == "-2.5e+3" && list[2].text == "x\xC3\xA9\xF0\x9F\x98\x80\n", "array values or escapes were not parsed");
    check(list[3].IsTrue() && !list[4].IsTrue() && list[5].kind == NpTrophy2::Json::Kind::Null && list[6].kind == NpTrophy2::Json::Kind::Object, "literals were not parsed");
    check(value.Find("b")->Unsigned() == std::optional<std::uint64_t>(12) && list[0].Unsigned() == std::optional<std::uint64_t>(1), "numbers and numeric strings are not unsigned");
    check(!list[1].Unsigned() && !list[3].Unsigned() && !NpTrophy2::ParseJson("\"\"").Unsigned() && !NpTrophy2::ParseJson("\" 1\"").Unsigned(), "a value that is not an unsigned integer was read as one");
    check(NpTrophy2::ParseJson("18446744073709551615").Unsigned() == std::optional<std::uint64_t>(UINT64_MAX) && !NpTrophy2::ParseJson("18446744073709551616").Unsigned(), "the unsigned range is wrong");
    check(NpTrophy2::ParseJson("2147483647").Id() == std::optional<std::int32_t>(INT32_MAX) && !NpTrophy2::ParseJson("2147483648").Id() && !NpTrophy2::ParseJson("-1").Id(), "the id range is wrong");
    std::string deep(64, '[');
    deep += std::string(64, ']');
    check(NpTrophy2::ParseJson(deep).kind == NpTrophy2::Json::Kind::Array, "64 levels of nesting were refused");
    for (const char* text : {"", "{", "[1,]", "{\"a\":1,}", "{\"a\" 1}", "{a:1}", "01", "1.", "-", "1e", "+1", "\"\\x\"", "\"\\u12g4\"", "\"\\ud800\"", "\"\\udc00\"",
                             "\"\\ud800\\u0041\"", "\"a\nb\"", "\"open", "tru", "nul", "{} {}", "[1] x"}) {
        check(!failure([text] { NpTrophy2::ParseJson(text); }).empty(), "malformed JSON was parsed");
    }
    const auto deeper = "[" + deep + "]";
    check(contains(failure([&deeper] { NpTrophy2::ParseJson(deeper); }), "deeper than 64"), "deep nesting was not refused");
    std::string most = "[";
    for (std::size_t value = 2; value < 1048576; ++value) most += "0,";
    most += "0]";
    check(NpTrophy2::ParseJson(most).items.size() == 1048575, "a document of 1048576 values was refused");
    const auto more = "[0," + most.substr(1);
    check(contains(failure([&more] { NpTrophy2::ParseJson(more); }), "holds more than 1048576 values"), "a document of more than 1048576 values was parsed");
}

void testPackage() {
    const auto package = NpTrophy2::ParseTrophyPackage(trophyPackage(), "en-US");
    check(package.language == "en-US" && package.title == "Synthetic Game" && package.trophies.size() == 8, "the package was not read");
    const auto& platinum = package.trophies.at(0);
    check(platinum.grade == NpTrophy2::GradePlatinum && platinum.name == "All of them" && platinum.detail == "Unlock every trophy" && !platinum.Condition(), "the platinum was not read");
    const auto& gold = package.trophies.at(1);
    check(gold.grade == NpTrophy2::GradeGold && gold.name == "Ten" && gold.platinumId == std::optional<std::int32_t>(0) && gold.groupId == NpTrophy2::BaseGroup, "trophy 1 was not read");
    const auto condition = gold.Condition();
    check(condition && condition->statId == 10 && condition->target == 10 && condition->comparator == NpTrophy2::Comparator::GreaterEqual && !gold.progressive, "trophy 1's condition was not read");
    check(package.trophies.at(2).grade == NpTrophy2::GradeSilver && package.trophies.at(3).grade == NpTrophy2::GradeBronze, "grades were not read");
    check(package.trophies.at(2).Condition()->comparator == NpTrophy2::Comparator::Greater && package.trophies.at(3).Condition()->comparator == NpTrophy2::Comparator::LessEqual &&
              package.trophies.at(4).Condition()->comparator == NpTrophy2::Comparator::Less,
          "comparators were not read");
    const auto& progressive = package.trophies.at(5);
    check(progressive.progressive && NpTrophy2::ProgressTarget(progressive) == std::optional<std::uint64_t>(5) && !NpTrophy2::ProgressTarget(gold), "the progressive target was not read");
    const auto& hidden = package.trophies.at(6);
    check(hidden.hidden && hidden.hasReward && hidden.groupId == 1 && hidden.name == "Secret" && hidden.reward == "A hat" && !hidden.platinumId, "trophy 6 was not read");
    check(!package.trophies.at(7).Condition() && package.trophies.at(7).name.empty(), "an unusable condition was kept");
    check(package.skipped.size() == 1 && contains(package.skipped[0], "trophy 7 never unlocks through stats") && contains(package.skipped[0], "\"-1\"") && contains(package.skipped[0], "\"eq\""),
          "the unusable condition was not reported");
    check(package.groups.size() == 2 && package.groups.at(NpTrophy2::BaseGroup) == "Synthetic Game" && package.groups.at(1) == "Expansion", "groups were not read");

    const auto french = NpTrophy2::ParseTrophyPackage(trophyPackage(), "fr-FR");
    check(french.language == "fr-FR" && french.title == "Jeu synth\xC3\xA9tique" && french.trophies.at(1).name == "Dix" && french.trophies.at(6).name.empty(), "the system language was not used");
    check(NpTrophy2::ParseTrophyPackage(trophyPackage(), "de-DE").language == "en-US", "English was not the fallback");
    std::string conf = TropConf;
    conf.replace(conf.find("en-US"), 5, "ja-JP");
    check(NpTrophy2::ParseTrophyPackage(ucp({{"tropconf.json", conf}, {"tropmeta_ja-JP.json", TropMetaEnglish}}), "de-DE").language == "ja-JP", "the default language was not the last fallback");
    const auto withoutTexts = ucp({{"tropconf.json", conf}});
    check(contains(failure([&withoutTexts] { NpTrophy2::ParseTrophyPackage(withoutTexts, "de-DE"); }), "no tropmeta_<language>.json for de-DE, en-US or its defaultLanguage \"ja-JP\""),
          "a package without texts was read");
    const auto missingTexts = [](const std::string& defaultLanguage, const char* language) {
        std::string text = TropConf;
        text.replace(text.find("en-US"), 5, defaultLanguage);
        const auto data = ucp({{"tropconf.json", text}});
        return failure([&data, language] { NpTrophy2::ParseTrophyPackage(data, language); });
    };
    check(missingTexts("en-US", "en-US") == "it has no tropmeta_<language>.json for en-US", "a missing text named en-US more than once");
    check(missingTexts("ja-JP", "en-US") == "it has no tropmeta_<language>.json for en-US or its defaultLanguage \"ja-JP\"", "a missing text in English named English twice");
    check(missingTexts("en-US", "de-DE") == "it has no tropmeta_<language>.json for de-DE or en-US", "a missing text with an English default named English twice");

    const auto broken = [](const std::string& replaced, const std::string& replacement) {
        std::string text = TropConf;
        text.replace(text.find(replaced), replaced.size(), replacement);
        const auto data = ucp({{"tropconf.json", text}, {"tropmeta_en-US.json", TropMetaEnglish}});
        return failure([&data] { NpTrophy2::ParseTrophyPackage(data, "en-US"); });
    };
    check(contains(broken(R"("grade":"G")", R"("grade":"X")"), "trophy 1 has no grade"), "a wrong grade was accepted");
    check(contains(broken(R"("grade":"G")", R"("grade":"GS")"), "trophy 1 has no grade"), "a two-letter grade was accepted");
    check(contains(broken(R"({"id":"4",)", R"({"id":"3",)"), "lists trophy 3 twice"), "a repeated trophy was accepted");
    check(contains(broken(R"({"id":"4",)", R"({"id":"-4",)"), "trophies[4] has no id"), "a negative id was accepted");
    check(contains(broken(R"("groupId":"1","hidden")", R"("groupId":"x","hidden")"), "trophy 6 has groupId \"x\""), "a wrong group was accepted");
    check(contains(broken(R"("udsStatId":"10")", R"("udsStatId":"-10")"), "udsStatId \"-10\""), "a negative stat id was accepted");
    check(contains(broken(R"("trophies":[)", R"("trophies":0,"other":[)"), "has no trophies array"), "trophies that are not an array were accepted");
    const auto withoutConf = ucp({{"tropmeta_en-US.json", TropMetaEnglish}});
    check(contains(failure([&withoutConf] { NpTrophy2::ParseTrophyPackage(withoutConf, "en-US"); }), "no tropconf.json"), "a package without tropconf.json was read");
    const auto brokenConf = ucp({{"tropconf.json", "{\"trophies\":["}, {"tropmeta_en-US.json", TropMetaEnglish}});
    check(contains(failure([&brokenConf] { NpTrophy2::ParseTrophyPackage(brokenConf, "en-US"); }), "tropconf.json is not JSON"), "a tropconf.json that is not JSON was read");
    const auto withoutTitle = ucp({{"tropconf.json", TropConf}, {"tropmeta_en-US.json", "{\"metadata\":{}}"}});
    check(contains(failure([&withoutTitle] { NpTrophy2::ParseTrophyPackage(withoutTitle, "en-US"); }), "has no titleMetadata"), "texts without a title were read");
    std::string groups = R"({"defaultLanguage":"en-US","trophies":[)";
    for (int id = 0; id <= 50; ++id) groups += (id == 0 ? "" : ",") + std::string(R"({"id":)") + std::to_string(id) + R"(,"grade":"B","groupId":)" + std::to_string(id) + "}";
    groups += "]}";
    const auto manyGroups = ucp({{"tropconf.json", groups}, {"tropmeta_en-US.json", TropMetaEnglish}});
    check(contains(failure([&manyGroups] { NpTrophy2::ParseTrophyPackage(manyGroups, "en-US"); }), "more than 50 groups"), "more than 50 groups were accepted");
    std::string padded = TropConf;
    std::string padding = "\"padding\":[";
    for (std::size_t value = 0; value < 1048576; ++value) padding += "0,";
    padded.insert(1, padding + "0],");
    const auto oversized = ucp({{"tropconf.json", padded}, {"tropmeta_en-US.json", TropMetaEnglish}});
    check(contains(failure([&oversized] { NpTrophy2::ParseTrophyPackage(oversized, "en-US"); }), "tropconf.json is not JSON: the document holds more than 1048576 values"),
          "a tropconf.json of more than 1048576 values was read");
    check(contains(failure([] { NpTrophy2::ParseTrophyPackage("not a package", "en-US"); }), "fewer than the 64-byte header"), "a package that is not a container was read");
    check(NpTrophy2::LanguageTag(1) == "en-US" && NpTrophy2::LanguageTag(0) == "ja-JP" && NpTrophy2::LanguageTag(2) == "fr-FR" && NpTrophy2::LanguageTag(29) == "id-ID", "language tags are wrong");
    for (int language = 0; language <= 30; ++language) {
        const auto match = SystemServiceLocale::MatchLocale(NpTrophy2::LanguageTag(language));
        check(match.recognised && match.id == language, "the trophy tag of a console language does not map back to it");
    }
    bool thrown = false;
    try {
        NpTrophy2::LanguageTag(31);
    } catch (const std::out_of_range&) {
        thrown = true;
    }
    check(thrown, "language 31 has a tag");
}

void testIcons() {
    using Icons = std::map<std::int32_t, std::string>;
    Files files{{"tropconf.json", TropConf}, {"tropmeta_en-US.json", TropMetaEnglish}, {"tropmeta_fr-FR.json", TropMetaFrench}};
    for (const auto& icon : Files{{"icon0_en-US.png", "game en"}, {"icon0_fr-FR.png", "game fr"}, {"gr0001_en-US.png", "group en"}, {"gr0009_en-US.png", "unused group"},
                                  {"trop0001.png", "trophy 1"}, {"trop0006.png", "trophy 6"}, {"reward0006.png", "reward 6"}, {"trop0042.png", "not a trophy"},
                                  {"icon0.png", "no language"}, {"trop1.png", "short name"}, {"TROP0002.PNG", "upper case"}}) {
        files.push_back(icon);
    }
    const auto data = ucp(files);
    const auto english = NpTrophy2::ParseTrophyPackage(data, "en-US");
    check(english.gameIcon == std::optional<std::string>("game en") && english.groupIcons == Icons{{1, "group en"}} && english.trophyIcons == Icons{{1, "trophy 1"}, {6, "trophy 6"}} &&
              english.rewardIcons == Icons{{6, "reward 6"}},
          "the icons were not read by their names, or a file that is not the icon of the game, a group in use or a trophy was kept");
    const auto french = NpTrophy2::ParseTrophyPackage(data, "fr-FR");
    check(french.gameIcon == std::optional<std::string>("game fr") && french.groupIcons == Icons{{1, "group en"}}, "the system language's icon was not preferred, or English was not the fallback");
    std::string conf = TropConf;
    conf.replace(conf.find("en-US"), 5, "ja-JP");
    const auto japanese = NpTrophy2::ParseTrophyPackage(ucp({{"tropconf.json", conf}, {"tropmeta_ja-JP.json", TropMetaEnglish}, {"icon0_ja-JP.png", "game ja"}}), "de-DE");
    check(japanese.gameIcon == std::optional<std::string>("game ja"), "the default language's icon was not the last fallback");
    const auto withoutIcons = NpTrophy2::ParseTrophyPackage(ucp({{"tropconf.json", TropConf}, {"tropmeta_en-US.json", TropMetaEnglish}}), "en-US");
    check(!withoutIcons.gameIcon && withoutIcons.groupIcons.empty() && withoutIcons.trophyIcons.empty() && withoutIcons.rewardIcons.empty(), "a package without icons reported one");
}

void testProgressAndPlatinum() {
    const auto package = NpTrophy2::ParseTrophyPackage(trophyPackage(), "en-US");
    std::set<std::int32_t> unlocked;
    const NpTrophy2::UnlockedQuery isUnlocked = [&unlocked](std::int32_t id) { return unlocked.contains(id); };
    const auto& progressive = package.trophies.at(5);
    check(NpTrophy2::TrophyProgress(progressive, std::nullopt, false) == 0 && NpTrophy2::TrophyProgress(progressive, 3, false) == 3 && NpTrophy2::TrophyProgress(progressive, 9, false) == 5 &&
              NpTrophy2::TrophyProgress(progressive, 1, true) == 5,
          "progress is not the stat up to the target");
    bool thrown = false;
    try {
        NpTrophy2::TrophyProgress(package.trophies.at(1), 3, false);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "a trophy that is not progressive reported progress");

    unlocked = {1, 2, 3, 4};
    check(!NpTrophy2::PlatinumToUnlock(package, 4, isUnlocked), "the platinum unlocked before trophy 5");
    unlocked.insert(5);
    check(NpTrophy2::PlatinumToUnlock(package, 5, isUnlocked) == std::optional<std::int32_t>(0), "the platinum did not unlock after the last trophy that names it");
    check(!NpTrophy2::PlatinumToUnlock(package, 6, isUnlocked) && !NpTrophy2::PlatinumToUnlock(package, 0, isUnlocked) && !NpTrophy2::PlatinumToUnlock(package, 42, isUnlocked),
          "a trophy that names no platinum unlocked one");
    unlocked.insert(0);
    check(!NpTrophy2::PlatinumToUnlock(package, 5, isUnlocked), "an unlocked platinum was unlocked again");

    unlocked = {1, 6};
    const auto all = NpTrophy2::CountTrophies(package, std::nullopt, isUnlocked);
    check(all.trophies == 8 && all.unlocked == 2 && all.grades[NpTrophy2::GradePlatinum] == 1 && all.grades[NpTrophy2::GradeGold] == 1 && all.grades[NpTrophy2::GradeSilver] == 1 &&
              all.grades[NpTrophy2::GradeBronze] == 5 && all.unlockedGrades[NpTrophy2::GradeGold] == 1 && all.unlockedGrades[NpTrophy2::GradeBronze] == 1,
          "the game counts are wrong");
    check(all.Percentage() == (6 + 1) * 100 / (6 + 2 + 5), "the progress percentage does not weigh gold 6, silver 2 and bronze 1");
    const auto expansion = NpTrophy2::CountTrophies(package, 1, isUnlocked);
    check(expansion.trophies == 2 && expansion.unlocked == 1 && expansion.Percentage() == 50, "the group counts are wrong");
    check(NpTrophy2::CountTrophies(package, 5, isUnlocked).trophies == 0 && NpTrophy2::CountTrophies(package, 5, isUnlocked).Percentage() == 0, "an empty group has trophies");
}

NpTrophy2Event event(const char* name, std::vector<NpTrophy2EventProperty> properties);

void testEnumStats() {
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":10,"dataType":"enum","aggregation":"latest","enumDefinition":{"sourceId":"colors","enumId":1},"initialValue":"0"},
        {"statId":20,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"sourceId":"colors","enumId":1},"initialValueArray":[]},
        {"statId":30,"dataType":"enumStatusSet","aggregation":"eachLatest","enumDefinition":{"sourceId":"statuses","enumId":2},"initialValueArray":[]}]})";
    const char extraction[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"COLOR"},"action":{"input":"$.color","output":{"statId":10}}},
        {"condition":{"eventName":"COLLECT"},"action":{"input":"$.items","output":{"statId":20}}},
        {"condition":{"eventName":"COLLECT_REVERSE"},"action":{"input":"$.items","convert":"reverse","output":{"statId":20}}},
        {"condition":{"eventName":"STATUS"},"action":{"input":"$.available","convert":"default","output":{"statId":30}}},
        {"condition":{"eventName":"STATUS"},"action":{"input":"$.unavailable","convert":"reverse","output":{"statId":30}}}]})";
    const char enums[] = R"({"enumArray":[
        {"enumId":1,"enumValueArray":[{"id":1,"name":"red"},{"id":2,"name":"blue"}]},
        {"enumId":2,"enumValueArray":[{"id":1,"name":"on"},{"id":2,"name":"off"}]}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"enum_definition.json", enums}, {"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
    check(rules.skipped.empty() && rules.stats.at(10).enumScalar && rules.stats.at(20).enumSet && rules.stats.at(30).statusSet && rules.stats.at(20).enumValues->at("blue") == 2,
          "enum definitions or enum statistics were not read");
    NpTrophy2::StatStore stats("enum");
    const auto color = NpTrophy2::ApplyStatRules(rules, event("COLOR", {{"color", std::nullopt, "\"blue\"", true, {}, "blue"}}), stats, InitialUser, 0);
    check(color.problems.empty() && color.updates.size() == 1 && color.updates[0].value == 2, "an enum value was not stored");
    const auto collected = NpTrophy2::ApplyStatRules(rules, event("COLLECT", {{"items", std::nullopt, "[red,blue]", false, {"red", "blue"}}}), stats, InitialUser, 0);
    check(collected.problems.empty() && collected.updates.size() == 1 && collected.updates[0].value == 6 && stats.Value(InitialUser, 0, 20) == std::optional<std::uint64_t>(6), "a collection set was not stored");
    const auto added = NpTrophy2::ApplyStatRules(rules, event("STATUS", {{"available", std::nullopt, "[off]", false, {"off"}}}), stats, InitialUser, 0);
    check(added.problems.empty() && added.updates.size() == 1 && added.updates[0].value == 4, "a status set was not stored");
    const auto removed = NpTrophy2::ApplyStatRules(rules, event("STATUS", {{"unavailable", std::nullopt, "[off]", false, {"off"}}}), stats, InitialUser, 0);
    check(removed.problems.empty() && removed.updates.size() == 1 && removed.updates[0].value == 0 && stats.Value(InitialUser, 0, 30) == std::optional<std::uint64_t>(0), "a reverse status set was not cleared");
    const auto inverse = NpTrophy2::ApplyStatRules(rules, event("COLLECT_REVERSE", {{"items", std::nullopt, "[red,blue]", false, {"red", "blue"}}}), stats, InitialUser, 0);
    check(inverse.problems.empty() && inverse.updates.size() == 1 && inverse.updates[0].value == 0 && stats.Value(InitialUser, 0, 20) == std::optional<std::uint64_t>(0), "a reverse collection did not clear its ids");
    NpTrophy2::StatStore other("enum");
    check(other.Value(InitialUser, 0, 20) == 0, "the second writer did not load the empty collection");
    const auto apply = [&](NpTrophy2::StatStore& writer, const char* action, const char* property, const char* item, std::uint64_t expected) {
        const auto result = NpTrophy2::ApplyStatRules(rules, event(action, {{property, std::nullopt, std::string("[") + item + "]", false, {item}}}), writer, InitialUser, 0);
        check(result.updates.size() == 1 && result.updates.front().value == expected, "an enum update lost another writer's changes");
    };
    apply(stats, "COLLECT", "items", "red", 2);
    apply(other, "COLLECT", "items", "blue", 6);
    apply(stats, "COLLECT_REVERSE", "items", "red", 4);
    apply(other, "STATUS", "available", "on", 2);
    apply(stats, "STATUS", "available", "off", 6);
    apply(other, "STATUS", "unavailable", "on", 4);
    NpTrophy2::StatStore reloaded("enum");
    check(reloaded.Value(InitialUser, 0, 20) == 4 && reloaded.Value(InitialUser, 0, 30) == 4, "the merged enum values were not persisted");
    const char numericDefinitions[] = R"({"statDefinitionArray":[{"statId":40,"dataType":"uint64","aggregation":"collection"}]})";
    const char emptyRules[] = R"({"statsExtractionRuleArray":[]})";
    const auto numericRules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", numericDefinitions}, {"stats_extraction.json", emptyRules}}));
    bool numericRejected = false;
    for (const auto& message : numericRules.skipped) if (message.find("stat 40 has aggregation \"collection\" for a non-enum data type") != std::string::npos) numericRejected = true;
    check(numericRejected, "a numeric collection statistic was accepted");
    const char scalarMax[] = R"({"statDefinitionArray":[{"statId":50,"dataType":"enum","aggregation":"max","enumDefinition":{"sourceId":"colors","enumId":1}}]})";
    const auto scalarRules = NpTrophy2::ParseStatRules(ucp({{"enum_definition.json", enums}, {"stats_definition.json", scalarMax}, {"stats_extraction.json", emptyRules}}));
    bool scalarRejected = false;
    for (const auto& message : scalarRules.skipped) if (message.find("stat 50 has aggregation \"max\" for a scalar enum data type") != std::string::npos) scalarRejected = true;
    check(scalarRejected, "a scalar enum with the max aggregation was accepted");
    const char numericLatest[] = R"({"statDefinitionArray":[{"statId":40,"dataType":"uint64","aggregation":"latest"}]})";
    const char numericReverse[] = R"({"statsExtractionRuleArray":[{"condition":{"eventName":"MOVE"},"action":{"input":"$.points","convert":"reverse","output":{"statId":40}}}]})";
    const auto reverseRules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", numericLatest}, {"stats_extraction.json", numericReverse}}));
    bool reverseRejected = false;
    for (const auto& message : reverseRules.skipped) if (message.find("for MOVE has convert \"reverse\" for a stat that is not an enum set") != std::string::npos) reverseRejected = true;
    check(reverseRejected && reverseRules.events.empty(), "a reverse conversion on a numeric statistic was accepted");
}

void testSharedEnumValues() {
    constexpr std::size_t Names = 256;
    constexpr std::size_t Stats = 256;
    std::string enums = R"({"enumArray":[{"enumId":1,"enumValueArray":[)";
    for (std::size_t name = 0; name < Names; ++name) enums += (name == 0 ? "" : ",") + std::string(R"({"id":)") + std::to_string(name) + R"(,"name":"value)" + std::to_string(name) + "\"}";
    enums += R"(]},{"enumId":2,"enumValueArray":[{"id":1,"name":"value1"}]}]})";
    std::string definitions = R"({"statDefinitionArray":[)";
    for (std::size_t stat = 0; stat < Stats; ++stat)
        definitions += (stat == 0 ? "" : ",") + std::string(R"({"statId":)") + std::to_string(stat + 1) + R"(,"dataType":"enum","aggregation":"latest","enumDefinition":{"enumId":1}})";
    definitions += R"(,{"statId":1000,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":2}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"enum_definition.json", enums}, {"stats_definition.json", definitions}, {"stats_extraction.json", R"({"statsExtractionRuleArray":[]})"}}));
    check(rules.skipped.empty() && rules.stats.size() == Stats + 1, "the enum statistics were not read");
    const auto& first = rules.stats.at(1).enumValues;
    check(first != nullptr && first->size() == Names && first->at("value255") == 255, "the enum values of a statistic were not read");
    bool shared = true;
    for (std::size_t stat = 1; stat <= Stats; ++stat) shared = shared && rules.stats.at(stat).enumValues == first;
    check(shared && first.use_count() == static_cast<long>(Stats), "statistics that name one enum hold separate copies of its values");
    const auto& other = rules.stats.at(1000).enumValues;
    check(other != nullptr && other != first && other->size() == 1 && other->at("value1") == 1, "a statistic shares the values of an enum it does not name");
}

void testInitialEnumSets() {
    const char enums[] = R"({"enumArray":[{"enumId":1,"enumValueArray":[{"id":0,"name":"first"},{"id":1,"name":"next"},{"id":63,"name":"last"}]}]})";
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":1,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":["first","63",0]},
        {"statId":2,"dataType":"enumStatusSet","aggregation":"eachLatest","enumDefinition":{"enumId":1},"initialValueArray":[0,1]},
        {"statId":3,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":[0,64]},
        {"statId":4,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":["unknown"]},
        {"statId":5,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":[],"initialValue":2},
        {"statId":6,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":[0],"initialValue":2},
        {"statId":7,"dataType":"enumSet","aggregation":"collection","enumDefinition":{"enumId":1},"initialValueArray":[1],"maxValue":1}]})";
    const char extraction[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"ADD"},"action":{"input":"$.items","output":{"statId":1}}},
        {"condition":{"eventName":"REMOVE"},"action":{"input":"$.items","convert":"reverse","output":{"statId":2}}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"enum_definition.json", enums}, {"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
    const auto high = std::uint64_t{1} << 63;
    check(rules.stats.at(1).initial == (high | 1) && rules.stats.at(2).initial == 3, "initial enum members were dropped");
    check(rules.stats.size() == 3 && rules.stats.at(5).initial == 2 && rules.skipped.size() == 4, "invalid initial enum members were silently accepted");
    NpTrophy2::StatStore stats("initial-sets");
    const auto items = NpTrophy2EventProperty{"items", std::nullopt, "[next]", false, {"next"}};
    const auto added = NpTrophy2::ApplyStatRules(rules, event("ADD", {items}), stats, InitialUser, 0);
    check(added.updates.size() == 1 && added.updates.front().value == (high | 3), "the first addition replaced the initial collection");
    const auto removed = NpTrophy2::ApplyStatRules(rules, event("REMOVE", {items}), stats, InitialUser, 0);
    check(removed.updates.size() == 1 && removed.updates.front().value == 1, "the first removal ignored the initial status set");
}

void testStatRules() {
    const auto rules = NpTrophy2::ParseStatRules(statPackage());
    check(rules.stats.size() == 7 && rules.stats.at(10).type == NpTrophy2::StatType::UInt64 && rules.stats.at(30).type == NpTrophy2::StatType::UInt32 && rules.stats.at(30).maximum == UINT32_MAX &&
              rules.stats.at(40).maximum == 50 && rules.stats.at(10).minimum == 0 && rules.stats.at(10).aggregation == NpTrophy2::StatAggregation::Latest,
          "stat definitions were not read");
    check(rules.stats.at(60).type == NpTrophy2::StatType::Int32 && rules.stats.at(60).maximum == INT32_MAX && rules.stats.at(80).aggregation == NpTrophy2::StatAggregation::Max &&
              rules.stats.at(80).type == NpTrophy2::StatType::Int32 && rules.stats.at(80).initial == 0 && rules.stats.at(90).aggregation == NpTrophy2::StatAggregation::Max && rules.stats.at(90).initial == 3,
          "int32 and max stat definitions were not read");
    check(rules.events.size() == 4 && rules.events.at("COLLECT").size() == 2 && rules.events.at("COLLECT")[1].input == "total" && rules.events.at("COLLECT")[1].statId == 20 &&
              rules.events.at("STEPS")[0].input == "player.steps" && rules.events.at("TIME")[0].statId == 30,
          "extraction rules were not read");
    std::set<std::string> skipped(rules.skipped.begin(), rules.skipped.end());
    const auto reported = [&skipped](const char* part) {
        for (const auto& line : skipped) {
            if (contains(line, part)) return true;
        }
        return false;
    };
    check(rules.skipped.size() == 13, "unsupported definitions and rules were not all reported");
    check(reported("stat 50 has aggregation \"sum\"; only \"latest\", \"max\" and \"count\" are supported") && reported("stat 70 has maxValue \"5000000000\"") && reported("statDefinitionArray[7] has no unsigned statId") &&
              reported("stat 100 has initialValue \"-1\"") && reported("stat 110 has minValue \"-5\", which is not from 0 to its int32 limit"),
          "unsupported definitions were not reported");
    check(reported("for SUM writes stat 50") && reported("filters FILTERED") && reported("for COUNT reads no input") && reported("for BRACKETS reads \"$['counter']\"") && reported("[8] has no condition") &&
              reported("filters RANGED") && reported("filters NAMED") && reported("filters EXTRA"),
          "unsupported rules were not reported");
    const auto& progress = rules.events.at("PROGRESS");
    check(progress.size() == 2 && progress[0].filter && progress[0].filter->path == "_trophy_id" && progress[0].filter->value == 5 && progress[0].input == "_trophy_progress" && progress[0].statId == 80 &&
              progress[1].filter && progress[1].filter->value == 6 && progress[1].statId == 90 && !rules.events.at("COLLECT")[0].filter,
          "property filters were not read");
    for (const char* input : {"$", "$.", "$..a", "$.a.", "$.a-b", "counter", "$.a b"}) {
        const std::string extraction = std::string(R"({"statsExtractionRuleArray":[{"condition":{"eventName":"E"},"action":{"input":")") + input + R"(","output":{"statId":10}}}]})";
        check(NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", StatsDefinition}, {"stats_extraction.json", extraction}})).events.empty(), "an unsupported input path was accepted");
    }
    const auto withoutDefinitions = ucp({{"stats_extraction.json", StatsExtraction}});
    check(contains(failure([&withoutDefinitions] { NpTrophy2::ParseStatRules(withoutDefinitions); }), "no stats_definition.json"), "rules without definitions were read");
    const auto withoutRules = ucp({{"stats_definition.json", StatsDefinition}, {"stats_extraction.json", "{}"}});
    check(contains(failure([&withoutRules] { NpTrophy2::ParseStatRules(withoutRules); }), "has no statsExtractionRuleArray"), "rules without an extraction array were read");
}

void testConditions() {
    const auto package = NpTrophy2::ParseTrophyPackage(trophyPackage(), "en-US");
    std::set<std::int32_t> unlocked;
    const NpTrophy2::UnlockedQuery isUnlocked = [&unlocked](std::int32_t id) { return unlocked.contains(id); };
    const auto reached = [&](std::uint64_t stat, std::uint64_t value) { return NpTrophy2::ReachedTrophies(package, {{stat, value}}, isUnlocked); };
    check(reached(10, 9).empty() && reached(10, 10) == std::vector<std::int32_t>{1} && reached(10, 11) == std::vector<std::int32_t>{1}, "ge did not unlock at its target");
    check(reached(20, 100).empty() && reached(20, 101) == std::vector<std::int32_t>{2}, "gt did not unlock past its target");
    check(reached(30, 6).empty() && reached(30, 5) == std::vector<std::int32_t>{3} && reached(30, 3) == std::vector<std::int32_t>{3} && reached(30, 2) == (std::vector<std::int32_t>{3, 4}),
          "le and lt did not unlock at and below their targets");
    check(reached(40, 4).empty() && reached(40, 5) == std::vector<std::int32_t>{5}, "the progressive trophy did not unlock at its target");
    check(reached(99, 1000).empty() && NpTrophy2::ReachedTrophies(package, {}, isUnlocked).empty(), "a stat without a trophy, or no stat, unlocked a trophy");
    unlocked.insert(1);
    check(reached(10, 10).empty(), "an unlocked trophy was reached again");
    check(NpTrophy2::ReachedTrophies(package, {{10, 10}, {20, 101}, {30, 0}, {40, 9}}, isUnlocked) == (std::vector<std::int32_t>{2, 3, 4, 5}), "one set of stats did not reach every trophy");
}

void testStatStore() {
    const std::filesystem::path directory("stats");
    {
        NpTrophy2::StatStore stats(directory);
        check(!stats.Value(InitialUser, 0, 10) && stats.Values(InitialUser, 0).empty(), "a new store has stats");
        stats.Set(InitialUser, 0, 10, 7);
        stats.Set(InitialUser, 0, 18446744073709551615ull, 1);
        stats.Set(InitialUser, 0, 10, 9);
        stats.Set(InitialUser + 1, 0, 10, 3);
        stats.Set(InitialUser, 1, 10, 4);
        check(stats.RecordPath(InitialUser, 0) == directory / "268435456_0.stats.txt", "the stats are not stored next to the unlocks");
    }
    NpTrophy2::StatStore restarted(directory);
    check(restarted.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(9) && restarted.Value(InitialUser + 1, 0, 10) == std::optional<std::uint64_t>(3) &&
              restarted.Value(InitialUser, 1, 10) == std::optional<std::uint64_t>(4) && restarted.Values(InitialUser, 0).size() == 2,
          "stats did not survive a restart");
    for (const char* text : {"10\n", "10 x\n", "x 5\n", "-1 5\n", "10 5\n10 6\n", "10 5 7\n", "\n", "10 -5\n"}) {
        std::filesystem::remove_all("damaged");
        std::filesystem::create_directories("damaged");
        std::FILE* file = std::fopen("damaged/268435456_0.stats.txt", "wb");
        check(file != nullptr, "a damaged stat record was not created");
        std::fputs(text, file);
        std::fclose(file);
        NpTrophy2::StatStore damaged("damaged");
        check(contains(failure([&damaged] { damaged.Values(InitialUser, 0); }), "stat record"), "a damaged stat record was read");
    }
}

NpTrophy2Event event(const char* name, std::vector<NpTrophy2EventProperty> properties) {
    return {name, std::move(properties)};
}

void testUnsupportedStatActions() {
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":10,"dataType":"uint64","aggregation":"latest"},
        {"statId":40,"dataType":"uint32","aggregation":"max","initialValue":2,"maxValue":50}]})";
    const std::vector<std::pair<std::string, std::string>> unsupported{
        {R"({"input":"$.counter","output":{"statId":40},"conversion":null})", "conversion"},
        {R"({"conversion":{},"input":"$.counter","output":{"statId":40}})", "conversion"},
        {R"({"input":"$.counter","extension":[],"output":{"statId":40}})", "extension"},
        {R"({"input":"$.counter","output":{"statId":40,"conversion":{}}})", "conversion"},
        {R"({"input":"$.counter","output":{"extension":false,"statId":40}})", "extension"},
        {R"({"input":"$.counter","output":{"statId":40},"line\nbreak":null})", R"(line\u000abreak)"},
        {R"({"input":"$.counter","output":{"statId":40},"nul\u0000key":null})", R"(nul\u0000key)"},
        {R"({"input":"$.counter","output":{"statId":40,"quote\"\\name":null}})", R"(quote\"\\name)"},
        {R"({"input":"$.counter","output":{"statId":40,"del\u007fkey":null}})", R"(del\u007fkey)"}
    };
    const auto package = NpTrophy2::ParseTrophyPackage(trophyPackage(), "en-US");
    const NpTrophy2::UnlockedQuery locked = [](std::int32_t) { return false; };
    for (std::size_t index = 0; index < unsupported.size(); ++index) {
        const auto& [action, member] = unsupported[index];
        const auto rejected = std::string(R"({"condition":{"eventName":"GUARDED"},"action":)") + action + "}";
        const std::string supported = R"({"condition":{"eventName":"GUARDED"},"action":{"input":"$.safe","output":{"statId":10}}})";
        for (const bool supportedFirst : {false, true}) {
            const auto extraction = std::string(R"({"statsExtractionRuleArray":[)") +
                                    (supportedFirst ? supported + "," + rejected : rejected + "," + supported) + "]}";
            const auto rules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
            check(rules.skipped.size() == 1 && contains(rules.skipped[0], supportedFirst ? "statsExtractionRuleArray[1]" : "statsExtractionRuleArray[0]") &&
                      contains(rules.skipped[0], "GUARDED") && contains(rules.skipped[0], member.c_str()),
                  "an unsupported action member was not reported with its rule and event");
            check(rules.skipped[0].find_first_of(std::string("\0\n\r", 3)) == std::string::npos,
                  "an unsupported member inserted a control character into its diagnostic");
            check(rules.events.size() == 1 && rules.events.at("GUARDED").size() == 1 && rules.events.at("GUARDED")[0].statId == 10,
                  "an unsupported action was kept, or a supported action in the same package was dropped");
            const auto directory = "unsupported-action-" + std::to_string(index) + (supportedFirst ? "-before" : "-after");
            {
                NpTrophy2::StatStore stats(directory);
                stats.Set(InitialUser, 0, 40, 2);
                const auto changes = NpTrophy2::ApplyStatRules(rules, event("GUARDED", {{"counter", 9, "9"}, {"safe", 7, "7"}}), stats, InitialUser, 0);
                check(changes.problems.empty() && changes.updates.size() == 1 && changes.updates[0].statId == 10 && changes.updates[0].value == 7 &&
                          stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(7) && stats.Value(InitialUser, 0, 40) == std::optional<std::uint64_t>(2),
                      "an unsupported action copied its raw input into a statistic");
                check(NpTrophy2::ReachedTrophies(package, stats.Values(InitialUser, 0), locked).empty(), "an unsupported action reached a trophy");
            }
            NpTrophy2::StatStore restarted(directory);
            check(restarted.Value(InitialUser, 0, 40) == std::optional<std::uint64_t>(2) && restarted.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(7),
                  "an unsupported action changed persisted progress");
        }
    }

    const char repeated[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"REPEATED"},"action":{"input":"$.missing","input":"$.counter","output":{"statId":999},"output":{"statId":999,"statId":10}}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", definitions}, {"stats_extraction.json", repeated}}));
    check(rules.skipped.empty() && rules.events.at("REPEATED").size() == 1 && rules.events.at("REPEATED")[0].input == "counter" &&
              rules.events.at("REPEATED")[0].statId == 10,
          "duplicate supported action members did not keep their last value");
    NpTrophy2::StatStore stats("repeated-action");
    const auto changes = NpTrophy2::ApplyStatRules(rules, event("REPEATED", {{"counter", 8, "8"}}), stats, InitialUser, 0);
    check(changes.problems.empty() && changes.updates.size() == 1 && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(8),
          "a direct copy with repeated supported members stopped applying");
}

void testStatLabels() {
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":10,"statName":"Counter","sourceId":"counter","dataType":"uint64","aggregation":"latest"},
        {"statId":40,"statName":"Other","dataType":"uint32","aggregation":"max"}]})";
    const char extraction[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"LABELLED"},"action":{"input":"$.counter","output":{"statId":10,"statName":"Counter","sourceId":"counter"}}},
        {"condition":{"eventName":"LABELLED"},"action":{"input":"$.other","output":{"statId":40,"statName":"Other"}}},
        {"condition":{"eventName":"WRONG"},"action":{"input":"$.counter","output":{"statId":10,"statName":"Other"}}},
        {"condition":{"eventName":"WRONG"},"action":{"input":"$.other","output":{"statId":40,"sourceId":"counter"}}},
        {"condition":{"eventName":"WRONG"},"action":{"input":"$.counter","output":{"statId":10,"sourceId":null}}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
    check(rules.events.size() == 1 && rules.events.at("LABELLED").size() == 2 && rules.events.at("LABELLED")[0].statId == 10 && rules.events.at("LABELLED")[1].statId == 40,
          "a rule labelled with its stat's statName and sourceId was not kept");
    check(rules.skipped.size() == 3 && contains(rules.skipped[0], "statsExtractionRuleArray[2]") && contains(rules.skipped[0], "statName") &&
              contains(rules.skipped[1], "statsExtractionRuleArray[3]") && contains(rules.skipped[1], "sourceId") && contains(rules.skipped[2], "statsExtractionRuleArray[4]"),
          "a rule labelled with another stat's name or source was not reported");
    NpTrophy2::StatStore stats("labelled-action");
    const auto changes = NpTrophy2::ApplyStatRules(rules, event("LABELLED", {{"counter", 9, "9"}, {"other", 3, "3"}}), stats, InitialUser, 0);
    check(changes.problems.empty() && changes.updates.size() == 2 && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(9) &&
              stats.Value(InitialUser, 0, 40) == std::optional<std::uint64_t>(3),
          "a labelled rule did not copy its input");
    const auto wrong = NpTrophy2::ApplyStatRules(rules, event("WRONG", {{"counter", 5, "5"}, {"other", 7, "7"}}), stats, InitialUser, 0);
    check(wrong.updates.empty() && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(9), "a mislabelled rule changed a statistic");
}

void testApplyStatRules() {
    const auto rules = NpTrophy2::ParseStatRules(statPackage());
    NpTrophy2::StatStore stats("applied");
    const auto none = NpTrophy2::ApplyStatRules(rules, event("UNKNOWN", {{"counter", 5, "5"}}), stats, InitialUser, 0);
    check(none.updates.empty() && none.problems.empty() && stats.Values(InitialUser, 0).empty(), "an unknown event changed a stat");
    const auto collect = NpTrophy2::ApplyStatRules(rules, event("COLLECT", {{"counter", 12, "12"}, {"total", 300, "300"}, {"other", 1, "1"}}), stats, InitialUser, 0);
    check(collect.problems.empty() && collect.updates.size() == 2 && collect.updates[0].statId == 10 && collect.updates[0].value == 12 && collect.updates[0].input == "counter" &&
              collect.updates[1].statId == 20 && collect.updates[1].value == 300,
          "an event did not update every stat it feeds");
    check(stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(12) && stats.Value(InitialUser, 0, 20) == std::optional<std::uint64_t>(300), "the updated stats were not stored");
    const auto missing = NpTrophy2::ApplyStatRules(rules, event("COLLECT", {{"counter", 13, "13"}}), stats, InitialUser, 0);
    check(missing.updates.size() == 1 && missing.problems.size() == 1 && missing.problems[0].rule == "COLLECT $.total for stat 20" && missing.problems[0].reason == "the event has no such property" &&
              stats.Value(InitialUser, 0, 20) == std::optional<std::uint64_t>(300),
          "a missing property changed its stat");
    const auto wrong = NpTrophy2::ApplyStatRules(rules, event("TIME", {{"seconds", std::nullopt, "-3"}}), stats, InitialUser, 0);
    check(wrong.updates.empty() && wrong.problems.size() == 1 && wrong.problems[0].reason == "-3 is not an unsigned integer" && !stats.Value(InitialUser, 0, 30), "a negative value changed a stat");
    const auto wide = NpTrophy2::ApplyStatRules(rules, event("TIME", {{"seconds", 4294967296ull, "4294967296"}}), stats, InitialUser, 0);
    check(wide.updates.empty() && wide.problems.size() == 1 && wide.problems[0].reason == "4294967296 is not from 0 to 4294967295", "a uint32 stat took a value it cannot hold");
    const auto bounded = NpTrophy2::ApplyStatRules(rules, event("STEPS", {{"player.steps", 51, "51"}}), stats, InitialUser, 0);
    check(bounded.updates.empty() && bounded.problems[0].reason == "51 is not from 0 to 50", "a value above maxValue changed a stat");
    const auto nested = NpTrophy2::ApplyStatRules(rules, event("STEPS", {{"steps", 2, "2"}, {"player.steps", 50, "50"}}), stats, InitialUser, 0);
    check(nested.updates.size() == 1 && nested.updates[0].statId == 40 && stats.Value(InitialUser, 0, 40) == std::optional<std::uint64_t>(50), "a nested property was not read");
    const auto latest = NpTrophy2::ApplyStatRules(rules, event("COLLECT", {{"counter", 2, "2"}, {"total", 1, "1"}}), stats, InitialUser, 0);
    check(latest.updates.size() == 2 && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(2), "a stat did not keep the latest value");
}

void testProgressRules() {
    const auto rules = NpTrophy2::ParseStatRules(statPackage());
    NpTrophy2::StatStore stats("progress");
    const auto posted = [&](std::vector<NpTrophy2EventProperty> properties) { return NpTrophy2::ApplyStatRules(rules, event("PROGRESS", std::move(properties)), stats, InitialUser, 0); };
    const auto progress = [&](std::uint64_t trophy, std::uint64_t value) { return posted({{"_trophy_id", trophy, std::to_string(trophy)}, {"_trophy_progress", value, std::to_string(value)}}); };
    const auto first = progress(5, 4);
    check(first.problems.empty() && first.updates.size() == 1 && first.updates[0].statId == 80 && first.updates[0].value == 4 && stats.Value(InitialUser, 0, 80) == std::optional<std::uint64_t>(4) &&
              !stats.Value(InitialUser, 0, 90),
          "a filtered rule did not take its trophy's progress, or another trophy's rule did");
    const auto lower = progress(5, 2);
    check(lower.updates.size() == 1 && lower.updates[0].value == 4 && stats.Value(InitialUser, 0, 80) == std::optional<std::uint64_t>(4), "a max stat went down");
    const auto higher = progress(5, 7);
    check(higher.updates.size() == 1 && higher.updates[0].value == 7 && stats.Value(InitialUser, 0, 80) == std::optional<std::uint64_t>(7), "a max stat did not rise");
    const auto floor = progress(6, 1);
    check(floor.updates.size() == 1 && floor.updates[0].statId == 90 && floor.updates[0].value == 3 && stats.Value(InitialUser, 0, 90) == std::optional<std::uint64_t>(3), "a max stat started below its initialValue");
    const auto signedMax = progress(5, 2147483648ull);
    check(signedMax.updates.empty() && signedMax.problems.size() == 1 && signedMax.problems[0].reason == "2147483648 is not from 0 to 2147483647", "an int32 stat took a value it cannot hold");
    const auto other = progress(7, 9);
    const auto unnamed = posted({{"_trophy_progress", 9, "9"}});
    const auto negative = posted({{"_trophy_id", std::nullopt, "-5"}, {"_trophy_progress", 9, "9"}});
    check(other.updates.empty() && other.problems.empty() && unnamed.updates.empty() && unnamed.problems.empty() && negative.updates.empty() && negative.problems.empty() &&
              stats.Value(InitialUser, 0, 80) == std::optional<std::uint64_t>(7) && stats.Value(InitialUser, 0, 90) == std::optional<std::uint64_t>(3),
          "a filtered rule took an event for another trophy, or without its trophy id");
    const auto missing = posted({{"_trophy_id", 5, "5"}});
    check(missing.updates.empty() && missing.problems.size() == 1 && missing.problems[0].rule == "PROGRESS $._trophy_progress for stat 80", "a matching event without its input was not reported");
    NpTrophy2::StatStore restarted("progress");
    check(restarted.Raise(InitialUser, 0, 80, 6) == 7 && restarted.Raise(InitialUser, 0, 80, 8) == 8 && restarted.Raise(InitialUser, 0, 120, 1) == 1, "a raise did not keep the larger value");
    NpTrophy2::StatStore reread("progress");
    check(reread.Value(InitialUser, 0, 80) == std::optional<std::uint64_t>(8) && reread.Value(InitialUser, 0, 120) == std::optional<std::uint64_t>(1), "a raised stat was not stored");
}

}

void testGreaterFilters() {
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":10,"dataType":"int32","aggregation":"max"},
        {"statId":20,"dataType":"uint32","aggregation":"latest"}]})";
    const char extraction[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"COLLECTED","property":{"path":"$.rings","comparator":">","value":"-1"}},"action":{"input":"$.rings","output":{"statId":10}}},
        {"condition":{"eventName":"CLIMBED","property":{"path":"$.climbs","comparator":">","value":0}},"action":{"input":"$.climbs","output":{"statId":20}}},
        {"condition":{"eventName":"CLIMBED","property":{"path":"$.climbs","comparator":">","value":"one"}},"action":{"input":"$.climbs","output":{"statId":20}}},
        {"condition":{"eventName":"CLIMBED","property":{"path":"$.climbs","comparator":">=","value":"0"}},"action":{"input":"$.climbs","output":{"statId":20}}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
    check(rules.events.size() == 2 && rules.events.at("COLLECTED").size() == 1 && rules.events.at("CLIMBED").size() == 1 && rules.skipped.size() == 2 &&
              contains(rules.skipped[0], "statsExtractionRuleArray[2]") && contains(rules.skipped[1], "statsExtractionRuleArray[3]"),
          "a filter greater than an integer was not kept, or another comparator or a bound that is not an integer was");
    NpTrophy2::StatStore stats("greater");
    const auto collected = [&](std::optional<std::uint64_t> value, const char* text) { return NpTrophy2::ApplyStatRules(rules, event("COLLECTED", {{"rings", value, text}}), stats, InitialUser, 0); };
    const auto unknown = collected(std::nullopt, "-1");
    check(unknown.updates.empty() && unknown.problems.empty() && !stats.Value(InitialUser, 0, 10), "a value equal to the bound passed a greater-than filter");
    const auto none = collected(0, "0");
    check(none.updates.size() == 1 && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(0), "a value above a negative bound did not pass");
    const auto some = collected(12, "12");
    check(some.updates.size() == 1 && stats.Value(InitialUser, 0, 10) == std::optional<std::uint64_t>(12), "a greater-than filter did not copy its input");
    const auto climbed = [&](std::uint64_t value) { return NpTrophy2::ApplyStatRules(rules, event("CLIMBED", {{"climbs", value, std::to_string(value)}}), stats, InitialUser, 0); };
    const auto first = climbed(3);
    const auto reset = climbed(0);
    check(first.updates.size() == 1 && reset.updates.empty() && reset.problems.empty() && stats.Value(InitialUser, 0, 20) == std::optional<std::uint64_t>(3),
          "a value not above the bound changed a latest statistic");
}

void testCountStatistics() {
    const char definitions[] = R"({"statDefinitionArray":[
        {"statId":10,"dataType":"uint32","aggregation":"count","initialValue":2,"maxValue":4},
        {"statId":20,"dataType":"uint64","aggregation":"count","initialValue":"18446744073709551614"}]})";
    const char extraction[] = R"({"statsExtractionRuleArray":[
        {"condition":{"eventName":"MATCH","property":{"path":"$.mode","comparator":"==","value":1}},"action":{"output":{"statId":10}}},
        {"condition":{"eventName":"ITEM"},"action":{"input":"$.category","output":{"statId":20}}}]})";
    const auto rules = NpTrophy2::ParseStatRules(ucp({{"stats_definition.json", definitions}, {"stats_extraction.json", extraction}}));
    check(rules.skipped.empty() && rules.stats.at(10).aggregation == NpTrophy2::StatAggregation::Count, "count definitions or rules were not read");

    NpTrophy2::StatStore stats("count");
    const auto apply = [&](const NpTrophy2Event& posted, std::uint32_t serviceLabel = 0) {
        return NpTrophy2::ApplyStatRules(rules, posted, stats, InitialUser, serviceLabel);
    };
    check(apply(event("MATCH", {{"mode", 2, "2"}})).updates.empty() && !stats.Value(InitialUser, 0, 10), "an excluded event counted");
    const auto match = event("MATCH", {{"mode", 1, "1"}});
    check(apply(match).updates.at(0).value == 3 && apply(match).updates.at(0).value == 4, "matching events did not increment the initial count");
    check(apply(match).updates.at(0).value == 4 && apply(match, 1).updates.at(0).value == 3, "a count exceeded its limit or crossed service labels");
    check(apply(event("ITEM", {})).problems.size() == 1 && !stats.Value(InitialUser, 0, 20), "a missing count input was counted");
    const auto arrayItem = apply(event("ITEM", {{"category", std::nullopt, "[1]", false}}));
    check(arrayItem.updates.empty() && arrayItem.problems.size() == 1 && arrayItem.problems.at(0).reason == "[1] is not a scalar property" && !stats.Value(InitialUser, 0, 20),
          "an array count input was counted");
    const auto item = event("ITEM", {{"category", std::nullopt, "collectible"}});
    check(apply(item).updates.at(0).value == UINT64_MAX && apply(item).updates.at(0).value == UINT64_MAX, "the count of a present input failed or wrapped");
    NpTrophy2::StatStore restarted("count");
    check(restarted.Value(InitialUser, 0, 10) == 4 && restarted.Value(InitialUser, 1, 10) == 3 && restarted.Value(InitialUser, 0, 20) == UINT64_MAX,
          "counts were not persisted");
}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-trophy-package-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    testContainer();
    testJson();
    testPackage();
    testIcons();
    testProgressAndPlatinum();
    testEnumStats();
    testSharedEnumValues();
    testInitialEnumSets();
    testStatRules();
    testConditions();
    testStatStore();
    testUnsupportedStatActions();
    testStatLabels();
    testApplyStatRules();
    testProgressRules();
    testGreaterFilters();
    testCountStatistics();
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("Trophy package tests passed");
    return 0;
}
