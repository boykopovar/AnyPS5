#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;

namespace {

constexpr std::size_t kFlagsOffset = 360;
constexpr std::size_t kFlagsSize = 37;
constexpr std::uint8_t kLastFlagsMask = 0x1f;

using FlagBytes = std::array<std::uint8_t, kFlagsSize>;
using Getter = bool (APS5_VABI*)(const Settings*);

constexpr Getter kGetters[] = {
    _ZNK7WebCore8Settings15isScriptEnabledEv,
    _ZNK7WebCore8Settings16areImagesEnabledEv,
    _ZNK7WebCore8Settings16showDebugBordersEv,
    _ZNK7WebCore8Settings18showRepaintCounterEv,
    _ZNK7WebCore8Settings18webSecurityEnabledEv,
    _ZNK7WebCore8Settings23needsSiteSpecificQuirksEv,
    _ZNK7WebCore8Settings23webRTCEncryptionEnabledEv,
    _ZNK7WebCore8Settings26authorAndUserStylesEnabledEv,
    _ZNK7WebCore8Settings28iceCandidateFilteringEnabledEv,
};

struct Word {
    std::size_t offset;
    std::uint64_t value;
};

struct Flag {
    std::size_t byte;
    std::uint8_t mask;
};

struct FlagName {
    std::string_view name;
    std::u16string_view key;
};

template <typename TValue>
struct PreferenceMember {
    std::u16string_view key;
    TValue value;
    TValue SettingsValues::* member;
};

#define FLAG_NAME(name, value, key) {#name, key},
constexpr FlagName kFlagNames[] = {NKWEBKIT_SETTINGS_FLAGS(FLAG_NAME)};
#undef FLAG_NAME

constexpr std::string_view kFirstFlagsOfLaterGroups[] = {"fullScreenEnabled", "genericCueAPIEnabled", "mediaPlayable"};

constexpr FlagName kFlagsWithAnotherKey[] = {
    {"linkPreconnectEnabled", u"LinkPreconnect"},
    {"loadsSiteIconsIgnoringImageLoadingSetting", u"LoadsSiteIconsIgnoringImageLoadingPreference"},
    {"scriptEnabled", u"JavaScriptEnabled"},
    {"scriptMarkupEnabled", u"JavaScriptMarkupEnabled"},
    {"showDebugBorders", u"CompositingBordersVisible"},
    {"showRepaintCounter", u"CompositingRepaintCountersVisible"},
    {"showTiledScrollingIndicator", u"TiledScrollingIndicatorVisible"},
    {"showsURLsInToolTips", u"ShowsURLsInToolTipsEnabled"},
};

constexpr PreferenceMember<double> kDoublePreferences[] = {
    {u"DefaultFixedFontSize", 21.5, &SettingsValues::defaultFixedFontSize},
    {u"DefaultFontSize", 20.5, &SettingsValues::defaultFontSize},
    {u"IncrementalRenderingSuppressionTimeout", 7.25, &SettingsValues::incrementalRenderingSuppressionTimeoutInSeconds},
    {u"LayoutViewportHeightExpansionFactor", 1.5, &SettingsValues::layoutViewportHeightExpansionFactor},
    {u"MaxParseDuration", 0.75, &SettingsValues::maxParseDuration},
    {u"MinimumFontSize", 6.5, &SettingsValues::minimumFontSize},
    {u"MinimumLogicalFontSize", 10.5, &SettingsValues::minimumLogicalFontSize},
    {u"PasswordEchoDuration", 3.5, &SettingsValues::passwordEchoDurationInSeconds},
    {u"SampledPageTopColorMaxDifference", 4.5, &SettingsValues::sampledPageTopColorMaxDifference},
    {u"SampledPageTopColorMinHeight", 5.5, &SettingsValues::sampledPageTopColorMinHeight},
};

constexpr PreferenceMember<std::uint32_t> kNumberPreferences[] = {
    {u"DeviceHeight", 480, &SettingsValues::deviceHeight},
    {u"DeviceWidth", 640, &SettingsValues::deviceWidth},
    {u"JavaScriptRuntimeFlags", 3, &SettingsValues::javaScriptRuntimeFlags},
    {u"LayoutFallbackWidth", 1024, &SettingsValues::layoutFallbackWidth},
    {u"VisibleDebugOverlayRegions", 5, &SettingsValues::visibleDebugOverlayRegions},
};

constexpr std::pair<std::u16string_view, WtfAbi::String SettingsValues::*> kTextPreferences[] = {
    {u"DefaultTextEncodingName", &SettingsValues::defaultTextEncodingName},
    {u"FTPDirectoryTemplatePath", &SettingsValues::ftpDirectoryTemplatePath},
};

constexpr Word kInitialWords[] = {
    {80, 0x409c200000000000},
    {88, 0x2},
    {96, 0x402a000000000000},
    {104, 0x4030000000000000},
    {136, 0x200},
    {168, 0x4014000000000000},
    {176, 0x3d400000000},
    {200, 0xbff0000000000000},
    {208, 0x20000e10000},
    {232, 0x10100},
    {256, 0x3ff0000000000000},
    {288, 0x1000000500000},
    {296, 0x4008000000000000},
    {352, 0x32},
};

constexpr FlagBytes kInitialFlags{
    0x0c, 0x20, 0x78, 0x19, 0xa4, 0x03, 0x08, 0x46, 0x18, 0x20, 0x61, 0x20,
    0x70, 0xa8, 0x10, 0x00, 0x20, 0x02, 0x11, 0x60, 0x00, 0xc2, 0x42, 0x29,
    0xa0, 0x40, 0x26, 0x20, 0xe0, 0x60, 0xd5, 0xa2, 0x20, 0x04, 0x3a, 0x86,
    0x10,
};

constexpr FlagBytes kPreferenceFlags{
    0x3d, 0x00, 0x10, 0xd9, 0xe4, 0x8b, 0xc8, 0x46, 0x18, 0x20, 0x61, 0x20,
    0xf0, 0xb8, 0x71, 0x00, 0xb0, 0x0a, 0x31, 0x79, 0x08, 0xc7, 0x52, 0x29,
    0xe8, 0x40, 0x26, 0x20, 0xe0, 0x60, 0xf5, 0xa2, 0x20, 0x07, 0x3b, 0xc6,
    0x10,
};

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "WebCoreSettings check failed at line %d\n", line);
    std::abort();
}

#define CHECK(value) Check((value), __LINE__)

template <typename TException, typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
        return false;
    } catch (const TException&) {
        return true;
    }
}

const std::uint8_t* BytesOf(const SettingsValues& values) {
    return reinterpret_cast<const std::uint8_t*>(&values);
}

FlagBytes FlagsOf(const SettingsValues& values) {
    FlagBytes flags;
    std::memcpy(flags.data(), BytesOf(values) + kFlagsOffset, flags.size());
    flags.back() &= kLastFlagsMask;
    return flags;
}

bool HoldsText(const WtfAbi::String& string, std::string_view text) {
    return string.impl && string.impl->length == text.size() && !std::memcmp(string.impl->data, text.data(), text.size());
}

template <typename TSetter>
Flag ChangedFlag(TSetter set) {
    const SettingsHandle settings = CreateSettings();
    const FlagBytes before = FlagsOf(settings->values);
    set(settings->values);
    const FlagBytes after = FlagsOf(settings->values);
    Flag changed{};
    for (std::size_t index = 0; index < kFlagsSize; ++index) {
        if (before[index] == after[index]) continue;
        CHECK(!changed.mask);
        changed = {kFlagsOffset + index, static_cast<std::uint8_t>(before[index] ^ after[index])};
    }
    return changed;
}

void CheckFlag(Flag flag, std::size_t byte, int bit) {
    CHECK(flag.byte == byte);
    CHECK(flag.mask == 1 << bit);
}

#define CHECK_FLAG(name, byte, bit) CheckFlag(ChangedFlag([](SettingsValues& values) { values.name = !values.name; }), byte, bit)

template <typename TMember>
void CheckMember(const TMember& member, const std::uint8_t* expected) {
    CHECK(!std::memcmp(&member, expected, sizeof(TMember)));
}

void CheckMember(const OptionalFlag& member, const std::uint8_t*) {
    CHECK(!member.hasValue);
}

void CheckMember(const WtfAbi::String&, const std::uint8_t*) {
}

void CheckInitialValues() {
    const SettingsHandle settings = CreateSettings();
    CHECK(settings->refCount == 1);
    CHECK(!settings->page);
    CHECK(settings->minimumDOMTimerInterval.m_value == 0.004);
    CHECK(!settings->mediaContentTypesRequiringHardwareSupport.size);

    const SettingsValues& values = settings->values;
    std::uint64_t words[kFlagsOffset / sizeof(std::uint64_t)]{};
    for (const Word& word : kInitialWords) words[word.offset / sizeof(std::uint64_t)] = word.value;
    const auto* expected = reinterpret_cast<const std::uint8_t*>(words);
#define CHECK_MEMBER(member, offset) CheckMember(values.member, expected + offset);
    NKWEBKIT_SETTINGS_VALUES_LAYOUT(CHECK_MEMBER)
#undef CHECK_MEMBER
    CHECK(!values.defaultTextEncodingName.impl);
    CHECK(!values.defaultVideoPosterURL.impl);
    CHECK(!values.localStorageDatabasePath.impl);
    CHECK(!values.mediaKeysStorageDirectory.impl);
    CHECK(HoldsText(values.ftpDirectoryTemplatePath, ""));
    CHECK(HoldsText(values.mediaTypeOverride, "screen"));
    CHECK(FlagsOf(values) == kInitialFlags);
}

void CheckFlagPositions() {
    CHECK_FLAG(CSSOMViewScrollingAPIEnabled, 360, 0);
    CHECK_FLAG(aggressiveTileRetentionEnabled, 361, 1);
    CHECK_FLAG(allowSettingAnyXHRHeaderFromFileURLs, 362, 1);
    CHECK_FLAG(animatedImageDebugCanvasDrawingEnabled, 363, 1);
    CHECK_FLAG(authorAndUserStylesEnabled, 364, 2);
    CHECK_FLAG(broadcastChannelOriginPartitioningEnabled, 365, 1);
    CHECK_FLAG(contentDispositionAttachmentSandboxEnabled, 366, 1);
    CHECK_FLAG(cssCascadeLayersEnabled, 367, 1);
    CHECK_FLAG(cssCustomPropertiesAndValuesEnabled, 368, 1);
    CHECK_FLAG(cursorNavigationEnabled, 369, 0);
    CHECK_FLAG(displayListDrawingEnabled, 370, 1);
    CHECK_FLAG(eventHandlerDrivenSmoothKeyboardScrollingEnabled, 371, 1);
    CHECK_FLAG(forcePendingWebGLPolicy, 372, 1);
    CHECK_FLAG(iceCandidateFilteringEnabled, 373, 5);
    CHECK_FLAG(imagesEnabled, 373, 7);
    CHECK_FLAG(incompleteImageBorderEnabled, 374, 1);
    CHECK_FLAG(isFirstPartyWebsiteDataRemovalDisabled, 375, 1);
    CHECK_FLAG(isPostLoadMemoryUsageMeasurementEnabled, 376, 1);
    CHECK_FLAG(largeImageAsyncDecodingEnabled, 377, 1);
    CHECK_FLAG(loadsImagesAutomatically, 378, 5);
    CHECK_FLAG(logsPageMessagesToSystemConsoleEnabled, 379, 1);
    CHECK_FLAG(mediaUserGestureInheritsFromDocument, 380, 1);
    CHECK_FLAG(needsSiteSpecificQuirks, 381, 0);
    CHECK_FLAG(performanceNavigationTimingAPIEnabled, 382, 1);
    CHECK_FLAG(privateClickMeasurementFraudPreventionEnabled, 383, 1);
    CHECK_FLAG(scriptEnabled, 384, 6);
    CHECK_FLAG(scrollToTextFragmentEnabled, 385, 1);
    CHECK_FLAG(shouldAllowUserInstalledFonts, 386, 1);
    CHECK_FLAG(shouldIgnoreMetaViewport, 387, 1);
    CHECK_FLAG(showDebugBorders, 388, 0);
    CHECK_FLAG(showRepaintCounter, 388, 1);
    CHECK_FLAG(speechRecognitionEnabled, 389, 1);
    CHECK_FLAG(suppressesIncrementalRendering, 390, 1);
    CHECK_FLAG(transformStreamAPIEnabled, 391, 1);
    CHECK_FLAG(useImageDocumentForSubframePDF, 392, 1);
    CHECK_FLAG(visualViewportAPIEnabled, 393, 1);
    CHECK_FLAG(webRTCEncryptionEnabled, 394, 4);
    CHECK_FLAG(webSecurityEnabled, 394, 5);
    CHECK_FLAG(wheelEventGesturesBecomeNonBlocking, 395, 1);
    CHECK_FLAG(mediaPlayable, 396, 4);
}

bool IsKeyOf(const FlagName& flag) {
    if (const auto* other = std::ranges::find(kFlagsWithAnotherKey, flag.name, &FlagName::name); other != std::end(kFlagsWithAnotherKey)) return flag.key == other->key;
    return std::ranges::equal(flag.name, flag.key, [](char left, char16_t right) { return std::toupper(static_cast<unsigned char>(left)) == std::toupper(static_cast<int>(right)); });
}

void CheckFlagNames() {
    std::size_t group = 0;
    for (std::size_t index = 0; index < std::size(kFlagNames); ++index) {
        const FlagName& flag = kFlagNames[index];
        CHECK(flag.key.empty() || IsKeyOf(flag));
        if (!index || kFlagNames[index - 1].name < flag.name) continue;
        CHECK(group < std::size(kFirstFlagsOfLaterGroups) && flag.name == kFirstFlagsOfLaterGroups[group]);
        ++group;
    }
    CHECK(group == std::size(kFirstFlagsOfLaterGroups));
}

template <typename TMember>
void CheckGetter(Getter get, TMember setValue, OptionalFlag SettingsValues::* inspectorOverride) {
    const SettingsHandle settings = CreateSettings();
    for (const bool value : {false, true}) {
        setValue(settings->values, value);
        settings->values.*inspectorOverride = {static_cast<std::uint8_t>(!value), 0};
        CHECK(get(settings.get()) == value);
        for (const std::uint8_t isSet : {1, 2, 0x80}) {
            settings->values.*inspectorOverride = {static_cast<std::uint8_t>(value ? 0 : isSet), isSet};
            CHECK(get(settings.get()) == !value);
        }
    }
}

#define CHECK_GETTER(symbol, name) CheckGetter(symbol, [](SettingsValues& values, bool value) { values.name = value; }, &SettingsValues::name##InspectorOverride)

void CheckGetters() {
    CHECK_GETTER(_ZNK7WebCore8Settings15isScriptEnabledEv, scriptEnabled);
    CHECK_GETTER(_ZNK7WebCore8Settings16areImagesEnabledEv, imagesEnabled);
    CHECK_GETTER(_ZNK7WebCore8Settings16showDebugBordersEv, showDebugBorders);
    CHECK_GETTER(_ZNK7WebCore8Settings18showRepaintCounterEv, showRepaintCounter);
    CHECK_GETTER(_ZNK7WebCore8Settings18webSecurityEnabledEv, webSecurityEnabled);
    CHECK_GETTER(_ZNK7WebCore8Settings23needsSiteSpecificQuirksEv, needsSiteSpecificQuirks);
    CHECK_GETTER(_ZNK7WebCore8Settings23webRTCEncryptionEnabledEv, webRTCEncryptionEnabled);
    CHECK_GETTER(_ZNK7WebCore8Settings26authorAndUserStylesEnabledEv, authorAndUserStylesEnabled);
    CHECK_GETTER(_ZNK7WebCore8Settings28iceCandidateFilteringEnabledEv, iceCandidateFilteringEnabled);
}

void CheckVersionsAndPointers() {
    const SettingsHandle settings = CreateSettings();
    const Settings* const bad[] = {nullptr, reinterpret_cast<const Settings*>(8)};
    for (const auto& [sdkVersion, stops] : {std::pair{0x05ffffffU, true}, {0x06000000U, false}, {0x08ffffffU, false}, {0x09000000U, true}}) {
        ProgramSdkVersion::Set(sdkVersion);
        for (const auto getter : kGetters) {
            CHECK(Throws<std::runtime_error>([&] { getter(settings.get()); }) == stops);
            for (const auto* self : bad) {
                if (stops) CHECK(Throws<std::runtime_error>([&] { getter(self); }));
                else CHECK(Throws<std::invalid_argument>([&] { getter(self); }));
            }
        }
    }
    ProgramSdkVersion::Set(0);
}

void CheckDefaultPreferences() {
    const SettingsHandle settings = CreateSettings();
    ApplyPreferences(*settings, Preferences(), true);
    const SettingsValues& values = settings->values;
    CHECK(FlagsOf(values) == kPreferenceFlags);
    CHECK(HoldsText(values.defaultTextEncodingName, "ISO-8859-1"));
    CHECK(HoldsText(values.ftpDirectoryTemplatePath, ""));
    CHECK(values.defaultFontSize == 16);
    CHECK(values.defaultFixedFontSize == 13);
    CHECK(values.minimumFontSize == 0);
    CHECK(values.minimumLogicalFontSize == 9);
    CHECK(values.passwordEchoDurationInSeconds == 2);
    CHECK(values.incrementalRenderingSuppressionTimeoutInSeconds == 5);
    CHECK(values.layoutFallbackWidth == 980);
    CHECK(values.maxParseDuration == -1);
    CHECK(values.frameFlattening == FrameFlattening::Disabled);
    CHECK(values.editableLinkBehavior == EditableLinkBehavior::NeverLive);
    CHECK(values.storageBlockingPolicy == StorageBlockingPolicy::AllowAll);
    CHECK(!settings->mediaContentTypesRequiringHardwareSupport.size);
}

template <typename TValue>
SettingsHandle SettingsFrom(std::u16string_view key, TValue value) {
    Preferences preferences;
    preferences.Set(key, value);
    SettingsHandle settings = CreateSettings();
    ApplyPreferences(*settings, preferences, true);
    return settings;
}

template <typename TValue>
void CheckPreferenceMembers(std::span<const PreferenceMember<TValue>> preferences) {
    for (const auto& changed : preferences) {
        const SettingsHandle settings = SettingsFrom(changed.key, changed.value);
        for (const auto& other : preferences) CHECK((settings->values.*other.member == other.value) == (&other == &changed));
    }
}

void CheckChangedPreferences() {
    CheckPreferenceMembers<double>(kDoublePreferences);
    CheckPreferenceMembers<std::uint32_t>(kNumberPreferences);
    for (const auto& [key, member] : kTextPreferences) CHECK(HoldsText(SettingsFrom(key, Preferences::StringValue(u"changed"))->values.*member, "changed"));
    CHECK(!SettingsFrom(u"JavaScriptEnabled", false)->values.scriptEnabled);
    CHECK(!SettingsFrom(u"LoadsImagesAutomatically", false)->values.loadsImagesAutomatically);
    CHECK(!SettingsFrom(u"WebSecurityEnabled", false)->values.webSecurityEnabled);
    CHECK(SettingsFrom(u"CompositingBordersVisible", true)->values.showDebugBorders);
    CHECK(SettingsFrom(u"CompositingRepaintCountersVisible", true)->values.showRepaintCounter);
    CHECK(SettingsFrom(u"FrameFlatteningEnabled", true)->values.frameFlattening == FrameFlattening::FullyEnabled);
    CHECK(SettingsFrom(u"EditableLinkBehavior", 2u)->values.editableLinkBehavior == EditableLinkBehavior::OnlyLiveWithShiftKey);
    CHECK(SettingsFrom(u"StorageBlockingPolicy", 2u)->values.storageBlockingPolicy == StorageBlockingPolicy::BlockAll);
    CHECK(SettingsFrom(u"EditableLinkBehavior", 258u)->values.editableLinkBehavior == EditableLinkBehavior::OnlyLiveWithShiftKey);
    for (const std::uint32_t value : {1u, 2u, 256u}) {
        CHECK(SettingsFrom(u"SystemLayoutDirection", value)->values.systemLayoutDirection == TextDirection::RTL);
        CHECK(SettingsFrom(u"UserInterfaceDirectionPolicy", value)->values.userInterfaceDirectionPolicy == UserInterfaceDirectionPolicy::System);
    }
    CHECK(SettingsFrom(u"PitchCorrectionAlgorithm", 2u)->values.pitchCorrectionAlgorithm == PitchCorrectionAlgorithm::BestForSpeech);
    CHECK(SettingsFrom(u"MediaContentTypesRequiringHardwareSupport", Preferences::StringValue(u"video/mp4:video/webm"))->mediaContentTypesRequiringHardwareSupport.size == 2);

    for (const auto key : {u"RequiresUserGestureForVideoPlayback", u"RequiresUserGestureForAudioPlayback", u"RequiresUserGestureForMediaPlayback"}) {
        const std::u16string_view name(key);
        const SettingsHandle settings = SettingsFrom(name, true);
        CHECK(settings->values.videoPlaybackRequiresUserGesture == (name != u"RequiresUserGestureForAudioPlayback"));
        CHECK(settings->values.audioPlaybackRequiresUserGesture == (name != u"RequiresUserGestureForVideoPlayback"));
    }
}

void CheckVirtualFunctions() {
    const SettingsHandle settings = CreateSettings();
    using FamiliesFunction = void* (APS5_VABI*)(const Settings*);
    const auto* functions = static_cast<const FamiliesFunction*>(settings->vtable);
    CHECK(functions[0](settings.get()) == &settings->values.fontGenericFamilies);
    CHECK(functions[1](settings.get()) == &settings->values.fontGenericFamilies);
    const SettingsHandle shared = ShareSettings(*settings);
    CHECK(shared.get() == settings.get());
    CHECK(settings->refCount == 2);
}

}

int main() {
    ProgramSdkVersion::Set(0);
    CheckInitialValues();
    CheckFlagNames();
    CheckFlagPositions();
    CheckGetters();
    CheckDefaultPreferences();
    CheckChangedPreferences();
    CheckVirtualFunctions();
    CheckVersionsAndPointers();
    return 0;
}
