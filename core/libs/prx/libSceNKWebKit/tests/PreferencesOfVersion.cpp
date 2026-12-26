#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

enum Program { For613, For616 };

constexpr std::uint32_t kSdkVersions[] = {0x08000000, 0x09000000};

std::array<std::byte, 0x60> processParameters{};

void Start(Program program) {
    std::memcpy(processParameters.data() + 0x14, &kSdkVersions[program], sizeof(kSdkVersions[program]));
}

void Check(bool value, const char* name, Program program, int line) {
    if (value) return;
    std::fprintf(stderr, "WKPreferences check failed at line %d: %s in a program of SDK version %08x\n", line, name, kSdkVersions[program]);
    std::abort();
}

#define Require(value) Check((value), name.c_str(), program, __LINE__)

using Preferences = NKWebKit::Retained<NKWebKit::Preferences>;

Preferences Create() {
    return Preferences::Adopt(NKWebKit::Cast<NKWebKit::Preferences>(WKPreferencesCreate(), __func__));
}

template<typename Function>
bool Stops(Function function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct KeyCase {
    const char16_t* key;
    const char* startAndList[2];
};

const KeyCase keyCases[]{
    {u"AcceleratedDrawingEnabled", {"1-", "1I"}},
    {u"AriaReflectionEnabled", {"1I", "0E"}},
    {u"AsyncFrameScrollingEnabled", {"1I", "1I"}},
    {u"CSSColor4", {"1E", "1E"}},
    {u"CSSColorMixEnabled", {"0E", "1E"}},
    {u"CSSLogicalEnabled", {"0I", "0-"}},
    {u"CoreMathMLEnabled", {"0E", "0I"}},
    {u"EnterKeyHintEnabled", {"0I", "0I"}},
    {u"FTPEnabled", {"0E", "0B"}},
    {u"FullScreenEnabled", {"0I", "0B"}},
    {u"ImageBitmapEnabled", {"1E", "0-"}},
    {u"InputEventsEnabled", {"1-", "0-"}},
    {u"LineHeightUnitsEnabled", {"0I", "1E"}},
    {u"MasonryEnabled", {"0-", "0E"}},
    {u"MediaEnabled", {"1-", "1B"}},
    {u"PassiveWheelListenersAsDefaultOnDocument", {"1E", "1B"}},
    {u"PreferSandboxedMediaParsing", {"0-", "1I"}},
    {u"ResolutionMediaFeatureEnabled", {"0E", "0-"}},
    {u"SelectionAcrossShadowBoundariesEnabled", {"1I", "0-"}},
    {u"SimpleLineLayoutEnabled", {"1I", "1B"}},
    {u"StorageAPIEnabled", {"0E", "0E"}},
    {u"SubgridEnabled", {"0-", "1E"}},
    {u"UserGesturePromisePropagationEnabled", {"1E", "1I"}},
    {u"WebGLEnabled", {"1-", "1E"}},
    {u"WebGPUEnabled", {"0-", "0I"}},
    {u"WebSocketEnabled", {"0-", "1B"}},
};

void TestKey(const KeyCase& entry, Program program) {
    const std::u16string key(entry.key);
    const std::string name(key.begin(), key.end());
    const bool start = entry.startAndList[program][0] == '1';
    const char list = entry.startAndList[program][1];
    const auto keyRef = NKWebKit::Make<NKWebKit::String>(key);
    Require(Create()->GetBool(key) == start);

    const auto experimental = Create();
    WKPreferencesSetExperimentalFeatureForKey(experimental.Get(), !start, keyRef.Get());
    Require((experimental->GetBool(key) != start) == (list == 'E' || (program == For616 && list != '-')));
    const auto internal = Create();
    WKPreferencesSetInternalDebugFeatureForKey(internal.Get(), !start, keyRef.Get());
    Require((internal->GetBool(key) != start) == (list == 'I' || (program == For616 && list != '-')));

    const auto changed = Create();
    changed->Set(key, false);
    WKPreferencesEnableAllExperimentalFeatures(changed.Get());
    Require(changed->GetBool(key) == (list == 'E'));
    changed->Set(key, !start);
    WKPreferencesResetAllInternalDebugFeatures(changed.Get());
    Require((changed->GetBool(key) == start) == (list == 'I'));
}

struct ConstantCase {
    void (APS5_VABI *set)(const void*, bool);
    bool (APS5_VABI *get)(const void*);
    bool start;
    Program constantSince;
    bool constant;
};

const ConstantCase constantCases[]{
    {WKPreferencesSetAVFoundationNSURLSessionEnabled, WKPreferencesGetAVFoundationNSURLSessionEnabled, false, For616, true},
    {WKPreferencesSetJavaEnabled, WKPreferencesGetJavaEnabled, true, For616, false},
    {WKPreferencesSetJavaEnabledForLocalFiles, WKPreferencesGetJavaEnabledForLocalFiles, true, For616, false},
    {WKPreferencesSetKeygenElementEnabled, WKPreferencesGetKeygenElementEnabled, false, For616, false},
    {WKPreferencesSetLoadsSiteIconsIgnoringImageLoadingPreference, WKPreferencesGetLoadsSiteIconsIgnoringImageLoadingPreference, false, For616, false},
    {WKPreferencesSetPaginateDuringLayoutEnabled, WKPreferencesGetPaginateDuringLayoutEnabled, false, For616, false},
    {WKPreferencesSetRequestAnimationFrameEnabled, WKPreferencesGetRequestAnimationFrameEnabled, true, For616, true},
    {WKPreferencesSetSubpixelAntialiasedLayerTextEnabled, WKPreferencesGetSubpixelAntialiasedLayerTextEnabled, false, For616, false},
};

void TestConstant(const ConstantCase& entry, Program program) {
    const std::string name = "constant " + std::to_string(&entry - constantCases);
    entry.set(nullptr, !entry.constant);
    Require(entry.get(nullptr) == entry.constant);
    const auto preferences = Create();
    const bool isConstant = program >= entry.constantSince;
    const bool start = isConstant ? entry.constant : entry.start;
    Require(entry.get(preferences.Get()) == start);
    entry.set(preferences.Get(), !start);
    Require(entry.get(preferences.Get()) == (isConstant ? start : !start));
}

void TestMedia(Program program) {
    const std::string name = "media";
    const auto preferences = Create();
    const auto sourceBuffer = NKWebKit::Make<NKWebKit::String>(std::u16string(u"SourceBufferChangeTypeEnabled"));
    if (program == For616) {
        Require(Stops([&] { WKPreferencesGetMediaSourceEnabled(preferences.Get()); }));
        Require(Stops([&] { WKPreferencesGetEncryptedMediaAPIEnabled(preferences.Get()); }));
        Require(Stops([&] { WKPreferencesGetSourceBufferChangeTypeEnabled(preferences.Get()); }));
        Require(Stops([&] { WKPreferencesSetExperimentalFeatureForKey(preferences.Get(), false, sourceBuffer.Get()); }));
        const auto source = NKWebKit::Make<NKWebKit::String>(std::u16string(u"MediaSourceEnabled"));
        WKPreferencesSetExperimentalFeatureForKey(preferences.Get(), false, source.Get());
        Require(!WKPreferencesGetMediaSourceEnabled(preferences.Get()));
        const auto copy = Preferences::Adopt(NKWebKit::Cast<NKWebKit::Preferences>(WKPreferencesCreateCopy(preferences.Get()), __func__));
        Require(!WKPreferencesGetMediaSourceEnabled(copy.Get()));
        Require(Stops([&] { WKPreferencesGetSourceBufferChangeTypeEnabled(copy.Get()); }));
    } else {
        Require(!WKPreferencesGetMediaSourceEnabled(preferences.Get()));
        WKPreferencesSetExperimentalFeatureForKey(preferences.Get(), true, sourceBuffer.Get());
        WKPreferencesSetInternalDebugFeatureForKey(preferences.Get(), true, sourceBuffer.Get());
        Require(!WKPreferencesGetSourceBufferChangeTypeEnabled(preferences.Get()));
        Require(!WKPreferencesGetEncryptedMediaAPIEnabled(preferences.Get()));
    }
    struct MediaPair {
        void (APS5_VABI *set)(const void*, bool);
        bool (APS5_VABI *get)(const void*);
    };
    for (const auto& [set, get] : {MediaPair{WKPreferencesSetMediaSourceEnabled, WKPreferencesGetMediaSourceEnabled},
             MediaPair{WKPreferencesSetEncryptedMediaAPIEnabled, WKPreferencesGetEncryptedMediaAPIEnabled},
             MediaPair{WKPreferencesSetSourceBufferChangeTypeEnabled, WKPreferencesGetSourceBufferChangeTypeEnabled}}) {
        for (const bool value : {true, false}) {
            set(preferences.Get(), value);
            Require(get(preferences.Get()) == value);
        }
    }
}

}

int main() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) return 1;
    for (const auto program : {For613, For616}) {
        Start(program);
        for (const auto& entry : keyCases) TestKey(entry, program);
        for (const auto& entry : constantCases) TestConstant(entry, program);
        TestMedia(program);
    }
}
