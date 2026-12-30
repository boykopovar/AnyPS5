// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/SettingsBase.h
/*
 * Copyright (C) 2003-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from the output of https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/Scripts/SettingsTemplates/Settings.h.erb
/*
 * Copyright (C) 2017-2020 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
#pragma once

#include "prx/libSceNKWebKit/src/ContentTypeAbi.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/SettingsBaseAbi.hpp"
#include "prx/libSceNKWebKit/src/SettingsFlags.hpp"
#include "prx/libSceNKWebKit/src/WebKitLayouts.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>

namespace NKWebKit {

class Preferences;

}

namespace NKWebKit::WebCoreAbi {

enum class ClipboardAccessPolicy : std::int32_t { Allow, Deny, RequiresUserGesture };
enum class EditableLinkBehavior : std::uint8_t { Default, AlwaysLive, OnlyLiveWithShiftKey, LiveWhenNotFocused, NeverLive };
enum class EditingBehaviorType : std::uint8_t { Mac, Windows, Unix, iOS };
enum class FontLoadTimingOverride : std::uint8_t { None, Block, Swap, Failure };
enum class FontRenderingMode : std::uint8_t { Normal, Alternate };
enum class ForcedAccessibilityValue : std::uint8_t { System, On, Off };
enum class FrameFlattening : std::uint8_t { Disabled, EnabledForNonFullScreenIFrames, FullyEnabled };
enum class HTMLParserScriptingFlagPolicy : std::uint8_t { OnlyIfScriptIsEnabled, Enabled };
enum class PDFImageCachingPolicy : std::uint8_t { Enabled, BelowMemoryLimit, Disabled, ClipBoundsOnly };
enum class PitchCorrectionAlgorithm : std::uint8_t { BestAllAround, BestForMusic, BestForSpeech };
enum class TextDirection : std::uint8_t { LTR, RTL };
enum class TextDirectionSubmenuInclusionBehavior : std::uint8_t { NeverIncluded, AutomaticallyIncluded, AlwaysIncluded };
enum class UserInterfaceDirectionPolicy : std::uint8_t { Content, System };

struct OptionalFlag {
    std::uint8_t value{};
    std::uint8_t hasValue{};

    bool ValueOr(bool fallback) const { return hasValue != 0 ? value != 0 : fallback; }
};

struct ScriptFontFamilyTraits {
    using Entry = SettingsBaseAbi::ScriptFontFamilyEntry;
    using Key = int;

    static unsigned Hash(int key);
    static int KeyOf(const Entry& entry) { return entry.key; }
    static bool Matches(const Entry& entry, int key) { return entry.key == key; }
    static bool IsEmpty(const Entry& entry) { return entry.key == SettingsBaseAbi::kEmptyKey; }
    static bool IsDeleted(const Entry& entry) { return entry.key == SettingsBaseAbi::kDeletedKey; }
    static void MarkDeleted(Entry& entry) { entry.key = SettingsBaseAbi::kDeletedKey; }
    static void Store(Entry& entry, int key) { entry.key = key; }
};

struct ScriptFontFamilyMap : WtfAbi::HashTable<ScriptFontFamilyTraits> {
    ScriptFontFamilyMap() = default;
    ScriptFontFamilyMap(const ScriptFontFamilyMap&) = delete;
    ScriptFontFamilyMap& operator=(const ScriptFontFamilyMap&) = delete;
    ~ScriptFontFamilyMap() { Destroy(); }

    void SetCommonFamily(const WtfAbi::String& family);

private:
    static constexpr unsigned InitialSize = 8;

    struct Storage {
        unsigned deletedCount;
        unsigned keyCount;
        unsigned sizeMask;
        unsigned size;
        Entry entries[InitialSize];
    };

    void createTable();
};

struct FontGenericFamilies {
    ScriptFontFamilyMap standardFontFamilyMap;
    ScriptFontFamilyMap serifFontFamilyMap;
    ScriptFontFamilyMap fixedFontFamilyMap;
    ScriptFontFamilyMap sansSerifFontFamilyMap;
    ScriptFontFamilyMap cursiveFontFamilyMap;
    ScriptFontFamilyMap fantasyFontFamilyMap;
    ScriptFontFamilyMap pictographFontFamilyMap;
};

struct SettingsValues {
    OptionalFlag authorAndUserStylesEnabledInspectorOverride;
    OptionalFlag iceCandidateFilteringEnabledInspectorOverride;
    OptionalFlag imagesEnabledInspectorOverride;
    OptionalFlag mediaCaptureRequiresSecureConnectionInspectorOverride;
    OptionalFlag mockCaptureDevicesEnabledInspectorOverride;
    OptionalFlag needsSiteSpecificQuirksInspectorOverride;
    OptionalFlag scriptEnabledInspectorOverride;
    OptionalFlag showDebugBordersInspectorOverride;
    OptionalFlag showRepaintCounterInspectorOverride;
    OptionalFlag webRTCEncryptionEnabledInspectorOverride;
    OptionalFlag webSecurityEnabledInspectorOverride;
    FontGenericFamilies fontGenericFamilies;
    WTF::Seconds backForwardCacheExpirationInterval{30 * 60};
    ClipboardAccessPolicy clipboardAccessPolicy{ClipboardAccessPolicy::RequiresUserGesture};
    double defaultFixedFontSize{13};
    double defaultFontSize{16};
    WtfAbi::String defaultTextEncodingName;
    WtfAbi::String defaultVideoPosterURL;
    std::uint32_t deviceHeight{0};
    std::uint32_t deviceWidth{0};
    EditableLinkBehavior editableLinkBehavior{EditableLinkBehavior::Default};
    EditingBehaviorType editingBehaviorType{EditingBehaviorType::Unix};
    FontLoadTimingOverride fontLoadTimingOverride{FontLoadTimingOverride::None};
    FontRenderingMode fontRenderingMode{FontRenderingMode::Normal};
    ForcedAccessibilityValue forcedColorsAreInvertedAccessibilityValue{ForcedAccessibilityValue::System};
    ForcedAccessibilityValue forcedDisplayIsMonochromeAccessibilityValue{ForcedAccessibilityValue::System};
    ForcedAccessibilityValue forcedPrefersContrastAccessibilityValue{ForcedAccessibilityValue::System};
    ForcedAccessibilityValue forcedPrefersReducedMotionAccessibilityValue{ForcedAccessibilityValue::System};
    ForcedAccessibilityValue forcedSupportsHighDynamicRangeValue{ForcedAccessibilityValue::System};
    FrameFlattening frameFlattening{FrameFlattening::Disabled};
    WtfAbi::String ftpDirectoryTemplatePath{WtfAbi::EmptyStringImpl()};
    HTMLParserScriptingFlagPolicy htmlParserScriptingFlagPolicy{HTMLParserScriptingFlagPolicy::OnlyIfScriptIsEnabled};
    double incrementalRenderingSuppressionTimeoutInSeconds{5};
    std::uint32_t javaScriptRuntimeFlags{0};
    std::uint32_t layoutFallbackWidth{980};
    double layoutViewportHeightExpansionFactor{0};
    WtfAbi::String localStorageDatabasePath;
    double maxParseDuration{-1};
    std::uint32_t maximumAccelerated2dCanvasSize{5120 * 2880};
    std::uint32_t maximumHTMLParserDOMTreeDepth{512};
    WtfAbi::String mediaKeysStorageDirectory;
    WtfAbi::String mediaTypeOverride{WtfAbi::MakeString(u"screen")};
    std::uint32_t minimumAccelerated2dCanvasSize{257 * 256};
    double minimumFontSize{0};
    double minimumLogicalFontSize{0};
    double passwordEchoDurationInSeconds{1};
    PDFImageCachingPolicy pdfImageCachingPolicy{PDFImageCachingPolicy::Enabled};
    PitchCorrectionAlgorithm pitchCorrectionAlgorithm{PitchCorrectionAlgorithm::BestAllAround};
    double sampledPageTopColorMaxDifference{0};
    double sampledPageTopColorMinHeight{0};
    std::uint32_t sessionStorageQuota{5 * 1024 * 1024};
    StorageBlockingPolicy storageBlockingPolicy{StorageBlockingPolicy::AllowAll};
    TextDirection systemLayoutDirection{TextDirection::LTR};
    TextDirectionSubmenuInclusionBehavior textDirectionSubmenuInclusionBehavior{TextDirectionSubmenuInclusionBehavior::AutomaticallyIncluded};
    WTF::Seconds timeWithoutMouseMovementBeforeHidingControls{3};
    UserInterfaceDirectionPolicy userInterfaceDirectionPolicy{UserInterfaceDirectionPolicy::Content};
    WtfAbi::URL userStyleSheetLocation{};
    std::uint32_t validationMessageTimerMagnification{50};
    std::uint32_t visibleDebugOverlayRegions{0};
#define NKWEBKIT_DECLARE_FLAG(name, value, key) bool name : 1 {value};
    NKWEBKIT_SETTINGS_FLAGS(NKWEBKIT_DECLARE_FLAG)
#undef NKWEBKIT_DECLARE_FLAG

    SettingsValues() = default;
    SettingsValues(const SettingsValues&) = delete;
    SettingsValues& operator=(const SettingsValues&) = delete;
    ~SettingsValues() { WtfAbi::Release(userStyleSheetLocation.impl); }
};

struct Settings {
    const void* vtable{};
    void* page{};
    WTF::Seconds minimumDOMTimerInterval{0.004};
    Timer imageLoadingSettingsTimer;
    WtfAbi::Vector<ContentType> mediaContentTypesRequiringHardwareSupport;
    std::uint32_t refCount{1};
    SettingsValues values;

    bool AreImagesEnabled() const { return values.imagesEnabledInspectorOverride.ValueOr(values.imagesEnabled); }
    bool AuthorAndUserStylesEnabled() const { return values.authorAndUserStylesEnabledInspectorOverride.ValueOr(values.authorAndUserStylesEnabled); }
    bool ICECandidateFilteringEnabled() const { return values.iceCandidateFilteringEnabledInspectorOverride.ValueOr(values.iceCandidateFilteringEnabled); }
    bool IsScriptEnabled() const { return values.scriptEnabledInspectorOverride.ValueOr(values.scriptEnabled); }
    bool NeedsSiteSpecificQuirks() const { return values.needsSiteSpecificQuirksInspectorOverride.ValueOr(values.needsSiteSpecificQuirks); }
    bool ShowDebugBorders() const { return values.showDebugBordersInspectorOverride.ValueOr(values.showDebugBorders); }
    bool ShowRepaintCounter() const { return values.showRepaintCounterInspectorOverride.ValueOr(values.showRepaintCounter); }
    bool WebRTCEncryptionEnabled() const { return values.webRTCEncryptionEnabledInspectorOverride.ValueOr(values.webRTCEncryptionEnabled); }
    bool WebSecurityEnabled() const { return values.webSecurityEnabledInspectorOverride.ValueOr(values.webSecurityEnabled); }
};

#define NKWEBKIT_CHECK_SETTINGS(member, offset) static_assert(offsetof(Settings, member) == offset);
#define NKWEBKIT_CHECK_SETTINGS_VALUES(member, offset) static_assert(offsetof(SettingsValues, member) == offset);

NKWEBKIT_SETTINGS_LAYOUT(NKWEBKIT_CHECK_SETTINGS)
NKWEBKIT_SETTINGS_VALUES_LAYOUT(NKWEBKIT_CHECK_SETTINGS_VALUES)

#undef NKWEBKIT_CHECK_SETTINGS
#undef NKWEBKIT_CHECK_SETTINGS_VALUES

static_assert(sizeof(FontGenericFamilies) == WebKitLayouts::FontGenericFamiliesSize);
static_assert(sizeof(SettingsValues) == WebKitLayouts::SettingsValuesSize);
static_assert(sizeof(Settings) == WebKitLayouts::SettingsSize);

struct SettingsRelease {
    void operator()(Settings* settings) const;
};

using SettingsHandle = std::unique_ptr<Settings, SettingsRelease>;

struct PageStart {
    bool backgroundExtendsBeyondPage{};
    bool usesFixedLayout{};
};

SettingsHandle CreateSettings();
SettingsHandle ShareSettings(Settings& settings);
bool SupportsAsyncScrolling(const Preferences& preferences);
void ApplyPreferences(Settings& settings, const Preferences& preferences, bool supportsAsyncScrolling);
void StartPage(Settings& settings, const Preferences& preferences, const PageStart& start);

}
