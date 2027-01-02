#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr std::uint32_t USER_FX2_FLAG_FIRST_PROCESS = 1;
static constexpr std::uint32_t USER_FX2_FLAG_PARAM_CHANGED = 2;

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool PS4_LIBRARY = true;
#else
static constexpr bool PS4_LIBRARY = false;
#endif

static const char* BuiltInModuleName(std::uint32_t moduleId) {
    switch (moduleId) {
        case SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER: return "ChannelMixer";
        case SCE_NGS2_CUSTOM_MODULE_ID_GAIN: return "Gain";
        case SCE_NGS2_CUSTOM_MODULE_ID_REVERB: return "Reverb";
        case SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT: return "PitchShift";
        case SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION: return "Convolution";
        default: return nullptr;
    }
}

static std::uint32_t OptionWord(const Ngs2CustomModuleOption& option) {
    std::uint32_t word = 0;
    std::memcpy(&word, reinterpret_cast<const std::uint8_t*>(&option) + sizeof(option), sizeof(word));
    return word;
}

static int CheckBuiltInModule(const Ngs2CustomRackModuleInfo& info) {
    const auto stateSizeIs = [&info](std::uint32_t size) { return info.state_size == 0 || info.state_size == size; };
    if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_GAIN || info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX) {
        if (!stateSizeIs(0)) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER) {
        if (!stateSizeIs(0)) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
        if (info.option != nullptr && info.option->size != 4 && info.option->size != 8 && info.option->size != 16) {
            return SCE_NGS2_ERROR_INVALID_OPTION_SIZE;
        }
    } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_REVERB) {
        if (!stateSizeIs(0)) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
        if (info.option != nullptr && info.option->size != SCE_NGS2_CUSTOM_REVERB_OPTION_SIZE) return SCE_NGS2_ERROR_INVALID_OPTION_SIZE;
        if (info.option != nullptr && OptionWord(*info.option) > 1) return SCE_NGS2_ERROR_INVALID_REVERB_OPTION;
    } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) {
        if (!stateSizeIs(SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE)) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
        if (info.option != nullptr && info.option->size != SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE) return SCE_NGS2_ERROR_INVALID_OPTION_SIZE;
        if (info.option != nullptr && OptionWord(*info.option) != 0) {
            return SCE_NGS2_ERROR_INVALID_PITCH_SHIFT_OPTION;
        }
    } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION) {
        if (!stateSizeIs(64)) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    }
    return SCE_NGS2_OK;
}

static int CheckDelayModule(std::uint32_t rackId, const Ngs2CustomRackModuleInfo& info) {
    if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || info.state_size != 0 || info.state_offset != 0) {
        throw std::runtime_error("NGS2: this custom Delay rack or module state is not implemented");
    }
    if (info.option == nullptr) return SCE_NGS2_OK;
    if (info.option->size != sizeof(Ngs2CustomDelayModuleOption)) return SCE_NGS2_ERROR_INVALID_OPTION_SIZE;
    Ngs2CustomDelayModuleOption delay{};
    std::memcpy(&delay, info.option, sizeof(delay));
    if (!std::isfinite(delay.max_length) || delay.reserved != 0) {
        throw std::runtime_error("NGS2: these custom Delay module option values are not implemented");
    }
    const bool invalidType = delay.type > 1;
    const bool invalidTaps = delay.max_taps == 0 || delay.max_taps > 8;
    const bool invalidLength = delay.max_length < 1.0f || delay.max_length > 20000.0f;
    if (invalidType + invalidTaps + invalidLength > 1) {
        throw std::runtime_error("NGS2: custom Delay option error precedence is not implemented");
    }
    if (invalidType) return SCE_NGS2_ERROR_INVALID_DELAY_TYPE;
    if (invalidTaps) return SCE_NGS2_ERROR_INVALID_DELAY_MAX_TAPS;
    if (invalidLength) return SCE_NGS2_ERROR_INVALID_DELAY_MAX_LENGTH;
    return SCE_NGS2_OK;
}

static constexpr float CHANNEL_MIXER_LIMIT = 32.0f;

static bool IsMasteringModule(std::uint32_t moduleId) {
    return moduleId == SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER || moduleId == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER || moduleId == SCE_NGS2_CUSTOM_MODULE_ID_OUTPUT;
}

static int CheckMasteringModuleState(const Ngs2CustomRackOption& option, const Ngs2CustomRackModuleInfo& info) {
    const std::uint32_t required = info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER ? SCE_NGS2_CUSTOM_PEAK_METER_STATE_SIZE : 0;
    if (info.state_size != 0 && info.state_size != required) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    if (info.state_size == 0) {
        if (info.state_offset != 0) throw std::runtime_error("NGS2: a custom mastering module state offset without a state is not implemented");
        return SCE_NGS2_OK;
    }
    const bool inside = info.state_offset >= SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE && info.state_size <= option.state_size && info.state_offset <= option.state_size - info.state_size;
    return inside ? SCE_NGS2_OK : SCE_NGS2_ERROR_INVALID_STATE_OFFSET;
}

static int CheckMasteringModuleOption(const Ngs2CustomRackModuleInfo& info) {
    if (info.option == nullptr) return SCE_NGS2_OK;
    const auto size = info.option->size;
    if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER && (size == 4 || size == 8 || size == 16 || size == 20)) return SCE_NGS2_OK;
    if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER && size == 4) return SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS;
    throw std::runtime_error("NGS2: this custom mastering module option is not implemented");
}

static int CheckMasteringModules(const Ngs2CustomRackOption& option) {
    if (option.num_buffers != 1) throw std::runtime_error("NGS2: custom mastering racks with modules and several buffers are not implemented");
    if (option.state_size < SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    for (std::uint32_t m = 0; m < option.num_modules; m++) {
        const auto& info = option.module[m];
        if (!IsMasteringModule(info.module_id)) throw std::runtime_error("NGS2: the custom mastering module " + Ngs2Hex(info.module_id) + " is not implemented");
        if (PS4_LIBRARY && (info.option != nullptr || info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_OUTPUT)) {
            NotImplemented_nid_no_patch("NGS2: legacy custom mastering module options and output module");
        }
        if (std::any_of(option.module, option.module + m, [&info](const auto& other) { return other.module_id == info.module_id; })) {
            throw std::runtime_error("NGS2: several custom mastering modules " + Ngs2Hex(info.module_id) + " are not implemented");
        }
        if (info.source_buffer_id != 0 || info.extra_buffer_id != 0 || info.dest_buffer_id != 0) throw std::runtime_error("NGS2: custom mastering module buffer ids other than 0 are not implemented");
        int result = CheckMasteringModuleState(option, info);
        if (result == SCE_NGS2_OK) result = CheckMasteringModuleOption(info);
        if (result != SCE_NGS2_OK) return result;
    }
    return SCE_NGS2_OK;
}

int Ngs2CheckCustomRack(std::uint32_t rackId, const Ngs2CustomRackOption& option, std::uint32_t maxInputs) {
    if (option.num_buffers == 0 || option.num_buffers > SCE_NGS2_CUSTOM_MAX_BUFFERS || option.num_buffers < maxInputs) {
        return SCE_NGS2_ERROR_INVALID_NUM_BUFFERS;
    }
    if (rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) {
        const auto& common = option.rack_option;
        if (common.max_ports == 0) return SCE_NGS2_ERROR_INVALID_MAX_PORTS;
        if (common.max_matrices == 0) return SCE_NGS2_ERROR_INVALID_MAX_MATRICES;
        if (common.max_matrices != 1 && option.state_size < SCE_NGS2_CUSTOM_SUBMIXER_MIN_STATE_SIZE) {
            throw std::runtime_error("NGS2: the custom submixer state size minimum with " + std::to_string(common.max_matrices) + " matrices is not implemented");
        }
        if (option.state_size < SCE_NGS2_CUSTOM_SUBMIXER_MIN_STATE_SIZE) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    }
    if (option.num_modules > SCE_NGS2_CUSTOM_MAX_MODULES || option.rack_option.max_ports > SCE_NGS2_CUSTOM_MAX_PORTS) APS5_INVALID_ARG_EX;
    if (rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING) {
        if (option.num_modules != 0) return CheckMasteringModules(option);
        if (!PS4_LIBRARY && option.state_size < SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE) return SCE_NGS2_ERROR_INVALID_STATE_SIZE;
    }
    for (std::uint32_t m = 0; m < option.num_modules; m++) {
        const auto& info = option.module[m];
        if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2) {
            if (info.option == nullptr || info.option->size != sizeof(Ngs2CustomUserFx2ModuleOption)) APS5_INVALID_ARG_EX;
            if (reinterpret_cast<const Ngs2CustomUserFx2ModuleOption*>(info.option)->process_handler == nullptr) APS5_INVALID_ARG_EX;
        } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_FILTER) {
            if (info.option != nullptr || info.state_size != 0 || info.state_offset != 0) APS5_INVALID_ARG_EX;
        } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX) {
            if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
                throw std::runtime_error("NGS2: the custom UserFx module on this rack is not implemented");
            }
            if (info.option != nullptr) throw std::runtime_error("NGS2: a custom UserFx module option is not implemented");
        } else if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_DELAY) {
            const int result = CheckDelayModule(rackId, info);
            if (result != SCE_NGS2_OK) return result;
        } else if (BuiltInModuleName(info.module_id) == nullptr) {
            throw std::runtime_error("NGS2: custom module id " + Ngs2Hex(info.module_id) + " is not implemented");
        }
        if (info.source_buffer_id >= option.num_buffers || info.extra_buffer_id >= option.num_buffers || info.dest_buffer_id >= option.num_buffers) {
            return SCE_NGS2_ERROR_INVALID_BUFFER_INDEX;
        }
        const int result = CheckBuiltInModule(info);
        if (result != SCE_NGS2_OK) return result;
    }
    if (option.num_buffers != 1) {
        const bool nativeSampler = !PS4_LIBRARY && rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
        if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && !nativeSampler) {
            throw std::runtime_error("NGS2: multiple custom buffers on this rack are not implemented");
        }
        for (std::uint32_t m = 0; m < option.num_modules; m++) {
            const auto moduleId = option.module[m].module_id;
            if (moduleId != SCE_NGS2_CUSTOM_MODULE_ID_GAIN && moduleId != SCE_NGS2_CUSTOM_MODULE_ID_USER_FX && moduleId != SCE_NGS2_CUSTOM_MODULE_ID_REVERB &&
                moduleId != SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER && moduleId != SCE_NGS2_CUSTOM_MODULE_ID_FILTER &&
                (moduleId != SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION || option.module[m].extra_buffer_id != 0)) {
                throw std::runtime_error("NGS2: custom module id " + Ngs2Hex(moduleId) + " with multiple custom buffers is not implemented");
            }
        }
    }
    for (std::uint32_t m = 0; m < option.num_modules; m++) {
        const auto moduleId = option.module[m].module_id;
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_GAIN && option.module[m].option != nullptr) throw std::runtime_error("NGS2: an option for the custom Gain module is not implemented");
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER) continue;
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_REVERB) continue;
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) continue;
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_GAIN) continue;
        if (moduleId == SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION) {
            const bool nativeSampler = !PS4_LIBRARY && rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && option.num_buffers == 1;
            if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && !nativeSampler) {
                throw std::runtime_error("NGS2: the custom Convolution module on this rack is not implemented");
            }
            if (const auto* moduleOption = option.module[m].option) {
                constexpr std::uint32_t ConvolutionOptionSize = 64;
                if (moduleOption->size != sizeof(Ngs2CustomModuleOption) && moduleOption->size != ConvolutionOptionSize) {
                    throw std::runtime_error("NGS2: this custom Convolution module option size is not implemented");
                }
            }
            continue;
        }
        const char* name = BuiltInModuleName(moduleId);
        if (name != nullptr) throw std::runtime_error(std::string("NGS2: the custom ") + name + " module is not implemented");
    }
    for (std::uint32_t p = 0; p < option.rack_option.max_ports; p++) {
        if (option.port[p].source_buffer_id >= option.num_buffers) APS5_INVALID_ARG_EX;
    }
    return SCE_NGS2_OK;
}

static Ngs2UserFx2SetupContext UserFxContext(Ngs2Rack& rack, std::size_t module, std::uint32_t voiceIndex) {
    auto& fx = rack.voices[voiceIndex].userFx[module];
    return {rack.userFxCommon[module].data(), rack.userFxParam[module].data(), fx.work.data(), rack.userFx[module].user_data,
            static_cast<std::uint32_t>(rack.voices.size()), voiceIndex, {}};
}

int Ngs2SetupUserFx(Ngs2Rack& rack, const Ngs2CustomRackOption& option) {
    const bool hasPitchShift = std::any_of(option.module, option.module + option.num_modules,
        [](const auto& module) { return module.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT; });
    rack.customPortBuffers.resize(option.rack_option.max_ports);
    for (std::size_t p = 0; p < rack.customPortBuffers.size(); p++) rack.customPortBuffers[p] = option.port[p].source_buffer_id;
    rack.customModuleIds.resize(option.num_modules);
    rack.customModules.resize(option.num_modules);
    rack.customModuleOptions.resize(option.num_modules);
    rack.userFx.resize(option.num_modules);
    rack.userFxCommon.resize(option.num_modules);
    rack.userFxParam.resize(option.num_modules);
    for (auto& voice : rack.voices) {
        voice.customBuffers.resize(option.num_buffers - 1);
        voice.userFx.resize(option.num_modules);
        voice.customUserFx.resize(option.num_modules);
        voice.customGain.assign(option.num_modules, {});
        voice.customChannelMixer.assign(option.num_modules, {});
        voice.customFilter.assign(option.num_modules, {});
        voice.customDelay.assign(option.num_modules, {});
        voice.customConvolution.assign(option.num_modules, {});
        voice.customReverb.resize(option.num_modules);
        if (hasPitchShift) voice.customPitchShift.resize(option.num_modules);
    }
    for (std::uint32_t m = 0; m < option.num_modules; m++) {
        rack.customModuleIds[m] = option.module[m].module_id;
        const auto& info = option.module[m];
        if (info.option != nullptr) {
            const auto* data = reinterpret_cast<const std::uint8_t*>(info.option);
            rack.customModuleOptions[m].assign(data, data + info.option->size);
        }
        rack.customModules[m] = {info.module_id, info.source_buffer_id, info.extra_buffer_id, info.dest_buffer_id, static_cast<std::uint16_t>(info.state_offset), info.state_size, 0, 0};
        if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER) rack.masteringMeterStateOffset = info.state_offset;
        if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_DELAY && info.option != nullptr) {
            Ngs2CustomDelayModuleOption delayOpt{};
            std::memcpy(&delayOpt, info.option, sizeof(delayOpt));
            for (auto& voice : rack.voices) {
                voice.customDelay[m].type = delayOpt.type;
                voice.customDelay[m].maxTaps = delayOpt.max_taps;
                voice.customDelay[m].maxLengthMs = delayOpt.max_length;
            }
            continue;
        }
        if (info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_REVERB) {
            const auto size = info.option == nullptr ? 1u : OptionWord(*info.option);
            for (auto& voice : rack.voices) voice.customReverb[m] = Ngs2CreateCustomReverb(size);
            continue;
        }
        if (option.module[m].module_id == SCE_NGS2_CUSTOM_MODULE_ID_FILTER) continue;
        if (option.module[m].module_id == SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) {
            for (auto& voice : rack.voices) voice.customPitchShift[m].channels.resize(rack.maxChannels);
        }
        if (option.module[m].module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2) {
            const auto& module = *reinterpret_cast<const Ngs2CustomUserFx2ModuleOption*>(option.module[m].option);
            rack.userFx[m] = module;
            rack.userFxCommon[m].resize(module.common_size);
            rack.userFxParam[m].resize(module.param_size);
            for (std::uint32_t i = 0; i < rack.voices.size(); i++) {
                auto& fx = rack.voices[i].userFx[m];
                fx.param.resize(module.param_size);
                fx.work.resize(module.work_size);
                fx.state.resize(option.module[m].state_size);
                fx.flags = USER_FX2_FLAG_FIRST_PROCESS;
                if (module.setup_handler != nullptr) {
                    auto context = UserFxContext(rack, m, i);
                    int result;
                    {
                        const Ngs2Unlocked unlocked;
                        result = module.setup_handler(&context);
                    }
                    if (result < 0) return result;
                }
            }
            for (auto& voice : rack.voices) {
                auto& fx = voice.userFx[m];
                fx.param = rack.userFxParam[m];
                fx.initialParam = fx.param;
            }
        } else if (option.module[m].module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX) {
            for (std::uint32_t i = 0; i < rack.voices.size(); i++) {
                rack.voices[i].customUserFx[m].flags = 1;
            }
        }
    }
    return SCE_NGS2_OK;
}

void Ngs2CleanupUserFx(Ngs2Rack& rack) {
    for (std::size_t m = 0; m < rack.userFx.size(); m++) {
        if (rack.customModuleIds[m] != SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2) continue;
        if (rack.userFx[m].cleanup_handler == nullptr) continue;
        for (std::uint32_t i = 0; i < rack.voices.size(); i++) {
            auto context = UserFxContext(rack, m, i);
            int result;
            {
                const Ngs2Unlocked unlocked;
                result = rack.userFx[m].cleanup_handler(&context);
            }
            if (result < 0) break;
        }
    }
}

void Ngs2ResetUserFx2(Ngs2Voice& voice) {
    for (auto& fx : voice.userFx) {
        std::copy(fx.initialParam.begin(), fx.initialParam.end(), fx.param.begin());
        if (voice.rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || voice.pendingControls.empty()) {
            fx.controlParam.clear();
            fx.configured = false;
        }
        fx.active = false;
        fx.flags = USER_FX2_FLAG_FIRST_PROCESS;
    }
}

void Ngs2CheckCustomSubmixerSetup(const Ngs2Voice& voice, const Ngs2CustomSubmixerVoiceSetupParam& setup) {
    for (const auto count : {setup.num_input_channels, setup.num_output_channels}) {
        if (PS4_LIBRARY && ((count != 1 && count != 2 && count != 6 && count != 8) || count > voice.rack->maxChannels)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS};
    }
    if (setup.flags != 0) throw std::runtime_error("NGS2: custom submixer setup flags are not implemented");
    if (setup.num_input_channels != setup.num_output_channels) throw std::runtime_error("NGS2: custom submixer channel conversion is not implemented");
    if (setup.num_input_channels == 0 || setup.num_input_channels > voice.rack->maxChannels || setup.num_input_channels > NGS2_MAX_CHANNELS) APS5_INVALID_ARG_EX;
}

static void SetupCustomSubmixer(Ngs2Voice& voice, const Ngs2CustomSubmixerVoiceSetupParam& setup) {
    Ngs2CheckCustomSubmixerSetup(voice, setup);
    if (Ngs2HasPitchShift(voice)) voice.ResetSetup();
    else {
        Ngs2ResetUserFx2(voice);
        Ngs2ResetCustomReverb(voice);
    }
    for (auto& gain : voice.customGain) if (gain.configured) gain.lifecycleUnknown = true;
    ++voice.waveformRevision;
    voice.channels = setup.num_input_channels;
}

static void SetUserFxParam(Ngs2Voice& voice, std::uint32_t index, const Ngs2CustomVoiceUserFx2Param& param) {
    if (index >= voice.userFx.size()) APS5_INVALID_ARG_EX;
    const auto& module = voice.rack->userFx[index];
    if (module.control_handler != nullptr) throw std::runtime_error("NGS2: UserFx2 control handlers require immediate dispatch");
    auto& fx = voice.userFx[index];
    if (param.data_size != fx.param.size() || (param.data == nullptr && param.data_size != 0)) APS5_INVALID_ARG_EX;
    if (param.data_size != 0) std::memcpy(fx.param.data(), param.data, param.data_size);
    fx.controlParam = fx.param;
    fx.configured = true;
    fx.active = true;
    fx.flags |= USER_FX2_FLAG_PARAM_CHANGED;
}

std::uint32_t Ngs2CustomUserFxIndex(const Ngs2Voice& voice, std::uint32_t id) {
    auto index = id & 0x1fu;
    if (PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
        if (index == 0 || index - 1 >= voice.customUserFx.size()) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
        index--;
    }
    if (index >= voice.customUserFx.size()) APS5_INVALID_ARG_EX;
    if (index >= voice.rack->customModuleIds.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_USER_FX) {
        APS5_INVALID_ARG_EX;
    }
    return index;
}

static void SetCustomUserFxParam(Ngs2Voice& voice, std::uint32_t index, const Ngs2CustomVoiceUserFxParam& param) {
    auto& fx = voice.customUserFx[index];
    fx.handler = param.handler;
    fx.data = {param.user_data0, param.user_data1, param.user_data2};
    fx.flags |= 2;
}

std::uint32_t Ngs2CustomGainIndex(const Ngs2Voice& voice, std::uint32_t id) {
    auto index = id & 0xffu;
    if (PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
        if (index == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
        index--;
    }
    if (index >= voice.rack->customModuleIds.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_GAIN) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    }
    return index;
}

std::uint32_t Ngs2CustomChannelMixerIndex(const Ngs2Voice& voice, std::uint32_t id) {
    auto index = id & 0xffu;
    if (PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
        if (index == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
        index--;
    }
    if (index >= voice.customChannelMixer.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    }
    return index;
}

bool Ngs2IsCustomModuleFilter(const Ngs2Voice& voice, std::uint32_t index) {
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) return true;
    const auto& modules = voice.rack->customModuleIds;
    return PS4_LIBRARY && std::any_of(modules.begin(), modules.begin() + index, [](std::uint32_t id) { return id != SCE_NGS2_CUSTOM_MODULE_ID_FILTER; });
}

Ngs2SamplerVoiceFilterParam Ngs2CustomFilterParam(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const auto rackId = voice.rack->rackId;
    if (PS4_LIBRARY && rackId == SCE_NGS2_RACK_ID_SAMPLER) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID};
    if (rackId == SCE_NGS2_RACK_ID_SAMPLER) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) {
        throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
    }
    const auto index = param.id & 0x1f;
    const auto& modules = voice.rack->customModuleIds;
    Ngs2SamplerVoiceFilterParam filter{};
    filter.header = {sizeof(filter), 0, param.id};
    filter.index = index;
    filter.location = 1;
    if (PS4_LIBRARY) {
        if (index >= modules.size()) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID};
        if (modules[index] != SCE_NGS2_CUSTOM_MODULE_ID_FILTER) APS5_INVALID_ARG_EX;
        if (param.size == sizeof(Ngs2CustomVoiceFilterParam)) {
            const auto& custom = reinterpret_cast<const Ngs2CustomVoiceFilterParam&>(param);
            filter.channel_mask = custom.channel_mask;
            filter.type = custom.type;
            filter.frequency = custom.param.fcq.frequency;
            filter.q = custom.param.fcq.q;
            filter.level = custom.param.fcq.level;
        } else if (param.size == sizeof(Ngs2Ps4CustomVoiceFilterParam)) {
            const auto& custom = reinterpret_cast<const Ngs2Ps4CustomVoiceFilterParam&>(param);
            filter.channel_mask = custom.channel_mask;
            filter.type = custom.type;
            filter.frequency = custom.fcq.frequency;
            filter.q = custom.fcq.q;
            filter.level = custom.fcq.level;
        } else {
            throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_SIZE};
        }
        return filter;
    }
    if (param.size < sizeof(Ngs2CustomVoiceFilterParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
    const auto& custom = reinterpret_cast<const Ngs2CustomVoiceFilterParam&>(param);
    if (custom.type >= 1 && custom.type <= 11 && rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && voice.customBuffers.empty() &&
        std::any_of(modules.begin(), modules.begin() + index, [](std::uint32_t id) { return id != SCE_NGS2_CUSTOM_MODULE_ID_FILTER; })) {
        throw std::runtime_error("NGS2: a custom filter module after another module is not implemented");
    }
    filter.channel_mask = custom.channel_mask;
    filter.type = custom.type;
    filter.frequency = custom.param.fcq.frequency;
    filter.q = custom.param.fcq.q;
    filter.level = custom.param.fcq.level;
    filter.reserved[0] = custom.param.fcq.reserved;
    filter.reserved[1] = custom.param.fcq.reserved2;
    if (rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && filter.type >= 12) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_FILTER_TYPE};
    return filter;
}

const Ngs2ReverbI3DL2Param& Ngs2CustomReverbParam(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const auto rackId = voice.rack->rackId;
    if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) {
        throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
    }
    const auto index = param.id & 0x1f;
    if (index >= voice.customReverb.size() || !voice.customReverb[index]) APS5_INVALID_ARG_EX;
    const auto& params = ParamAs<Ngs2ReverbVoiceI3DL2Param>(param).i3dl2;
    Ngs2CheckReverbParams(params);
    return params;
}

static void RefreshHasSamples(Ngs2Voice& voice) {
    voice.hasSamples = std::any_of(voice.samples.begin(), voice.samples.end(), [](float sample) { return sample != 0.0f; });
    for (const auto& buffer : voice.customBuffers) {
        voice.hasSamples |= std::any_of(buffer.begin(), buffer.end(), [](float sample) { return sample != 0.0f; });
    }
}

static void CopyCustomBuffer(Ngs2Voice& voice, std::uint32_t source, std::uint32_t dest) {
    if (source == dest) return;
    const auto& from = voice.Samples(source);
    auto& to = voice.Samples(dest);
    if (from.size() != to.size()) throw std::runtime_error("NGS2: custom buffers of different sizes are not implemented");
    std::copy(from.begin(), from.end(), to.begin());
    RefreshHasSamples(voice);
}

static void ProcessGain(Ngs2Voice& voice, std::size_t module, std::uint32_t grain) {
    auto& gain = voice.customGain[module];
    if (!gain.configured) throw std::runtime_error("NGS2: custom Gain processing before its first parameter set is not verified");
    if (gain.lifecycleUnknown) throw std::runtime_error("NGS2: custom Gain processing after setup or stop is not verified");
    const auto& info = voice.rack->customModules[module];
    const auto& source = voice.Samples(info.source_buffer_id);
    auto& dest = voice.Samples(info.dest_buffer_id);
    for (std::uint32_t c = 0; c < voice.channels; c++) {
        const auto offset = static_cast<std::size_t>(c) * grain;
        const float from = gain.current[c];
        const float to = gain.target[c];
        if (from == to) {
            if (to == 0.0f) std::fill_n(dest.data() + offset, grain, 0.0f);
            else if (to == 1.0f) {
                if (source.data() != dest.data()) std::copy_n(source.data() + offset, grain, dest.data() + offset);
            }
            else for (std::uint32_t i = 0; i < grain; i++) dest[offset + i] = source[offset + i] * to;
        } else {
            const float step = (to - from) / static_cast<float>(grain);
            for (std::uint32_t i = 0; i < grain; i++) dest[offset + i] = source[offset + i] * (from + step * static_cast<float>(i));
        }
    }
    RefreshHasSamples(voice);
    gain.current = gain.target;
}

bool Ngs2IsMasteringModuleParam(const Ngs2Voice& voice, std::uint32_t id) {
    return voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING && voice.rack->numModules != 0 && (id >> 16) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 >> 16;
}

bool Ngs2HasCustomModule(const Ngs2Rack& rack, std::uint32_t moduleId) {
    return std::find(rack.customModuleIds.begin(), rack.customModuleIds.end(), moduleId) != rack.customModuleIds.end();
}

bool Ngs2MasteringOutputUnbound(const Ngs2Voice& voice, std::uint32_t numBuffers) {
    return voice.outputId >= numBuffers && Ngs2HasCustomModule(*voice.rack, SCE_NGS2_CUSTOM_MODULE_ID_OUTPUT);
}

int Ngs2CheckMasteringParamId(const Ngs2Rack& rack, std::uint32_t id) {
    if (id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN) return PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID : SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID;
    const auto control = id & 0xffffu;
    if ((id >> 16) == SCE_NGS2_RACK_ID_CUSTOM_MASTERING && control >= 2 && control <= 6) return SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID;
    if (rack.numModules == 0) return SCE_NGS2_OK;
    if ((id & 0xffff00e0u) == 0x40000000u) {
        const auto index = id & 0x1fu;
        return index < rack.customModuleIds.size() && rack.customModuleIds[index] == ((id >> 8) & 0xffu) ? SCE_NGS2_OK : SCE_NGS2_ERROR_INVALID_PARAM_ID;
    }
    if ((id >> 16) == SCE_NGS2_RACK_ID_MASTERING && (control == 2 || control == 3 || control == 4 || control == 6)) return SCE_NGS2_ERROR_INVALID_PARAM_ID;
    return SCE_NGS2_OK;
}

void Ngs2CheckMasteringModuleParam(const Ngs2VoiceParamHeader& param) {
    if ((param.id & 0xe0u) != 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    switch (param.id & ~0xffu) {
        case SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER:
            if (param.size < sizeof(Ngs2CustomVoiceChannelMixerParam)) throw std::runtime_error("NGS2: a channel mixer param shorter than its table is not implemented");
            return;
        case SCE_NGS2_CUSTOM_VOICE_PARAM_PEAK_METER:
            if (ParamAs<Ngs2VoicePeakMeterParam>(param).detect_type > 2) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE};
            return;
        case SCE_NGS2_CUSTOM_VOICE_PARAM_OUTPUT: ParamAs<Ngs2MasteringVoiceOutputParam>(param); return;
        default: throw std::runtime_error("NGS2: voice param " + Ngs2Hex(param.id) + " is not implemented");
    }
}

static void ApplyMasteringModuleParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    Ngs2CheckMasteringModuleParam(param);
    switch (param.id & ~0xffu) {
        case SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER: {
            auto& mixer = voice.customChannelMixer[param.id & 0x1fu];
            const auto& matrix = reinterpret_cast<const Ngs2CustomVoiceChannelMixerParam&>(param);
            std::copy(&matrix.level[0][0], &matrix.level[0][0] + mixer.level.size(), mixer.level.begin());
            for (auto& level : mixer.level) level = std::clamp(level, -CHANNEL_MIXER_LIMIT, CHANNEL_MIXER_LIMIT);
            mixer.configured = true;
            return;
        }
        case SCE_NGS2_CUSTOM_VOICE_PARAM_PEAK_METER: Ngs2SetPeakMeter(voice, ParamAs<Ngs2VoicePeakMeterParam>(param).detect_type); return;
        default: voice.outputId = ParamAs<Ngs2MasteringVoiceOutputParam>(param).output_id; return;
    }
}

static void SetCustomFilter(Ngs2Voice& voice, const Ngs2SamplerVoiceFilterParam& param) {
    auto& filter = voice.customFilter[param.index];
    if (param.type == 0 || param.type >= 11 + !PS4_LIBRARY) {
        filter = {};
        return;
    }
    filter.parameter = param;
    filter.enabled = true;
    filter.pending = true;
    filter.bypassMask = param.channel_mask;
    filter.history.assign(voice.channels, {});
}

static void ProcessFilter(Ngs2Voice& voice, std::size_t module, std::uint32_t grain, std::uint32_t sampleRate) {
    const auto& info = voice.rack->customModules[module];
    CopyCustomBuffer(voice, info.source_buffer_id, info.dest_buffer_id);
    auto& filters = voice.IsMultiBufferSampler() ? voice.filters : voice.customFilter;
    if (module >= filters.size() || !filters[module].enabled) return;
    auto& filter = filters[module];
    if (filter.pending) {
        Ngs2ConfigureFilter(filter, filter.parameter, static_cast<float>(sampleRate));
        filter.pending = false;
    }
    if (filter.history.size() < voice.channels) filter.history.resize(voice.channels);
    Ngs2FilterChannels(filter, voice.Samples(info.dest_buffer_id).data(), voice.channels, grain);
    RefreshHasSamples(voice);
}

static void Radix2Fft(std::vector<float>& real, std::vector<float>& imag, bool inverse) {
    const std::size_t n = real.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(real[i], real[j]);
            std::swap(imag[i], imag[j]);
        }
    }
    constexpr double kPi = 3.14159265358979323846;
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double angle = (inverse ? 2.0 : -2.0) * kPi / static_cast<double>(len);
        const float wLenReal = static_cast<float>(std::cos(angle));
        const float wLenImag = static_cast<float>(std::sin(angle));
        const std::size_t half = len >> 1;
        for (std::size_t i = 0; i < n; i += len) {
            float wReal = 1.0f;
            float wImag = 0.0f;
            for (std::size_t j = 0; j < half; ++j) {
                const float uReal = real[i + j];
                const float uImag = imag[i + j];
                const float vReal = real[i + j + half] * wReal - imag[i + j + half] * wImag;
                const float vImag = real[i + j + half] * wImag + imag[i + j + half] * wReal;
                real[i + j] = uReal + vReal;
                imag[i + j] = uImag + vImag;
                real[i + j + half] = uReal - vReal;
                imag[i + j + half] = uImag - vImag;
                const float nextReal = wReal * wLenReal - wImag * wLenImag;
                wImag = wReal * wLenImag + wImag * wLenReal;
                wReal = nextReal;
            }
        }
    }
    if (inverse && n > 0) {
        const float scale = 1.0f / static_cast<float>(n);
        for (std::size_t i = 0; i < n; ++i) {
            real[i] *= scale;
            imag[i] *= scale;
        }
    }
}

static void EnsureConvolutionPrepared(Ngs2VoiceCustomConvolution& conv, std::uint32_t channels, std::size_t partSize) {
    std::size_t fftSize = 1;
    while (fftSize < partSize * 2) fftSize <<= 1;
    const std::size_t numPartitions = (conv.impulse.size() + partSize - 1) / partSize;
    const bool rebuildImpulse = conv.partitionSize != partSize || conv.fftSize != fftSize || conv.irFreqReal.size() != numPartitions;
    if (!rebuildImpulse && conv.fdlReal.size() == channels) return;

    std::vector<std::vector<float>> irFreqReal;
    std::vector<std::vector<float>> irFreqImag;
    if (rebuildImpulse) {
        irFreqReal.assign(numPartitions, std::vector<float>(fftSize, 0.0f));
        irFreqImag.assign(numPartitions, std::vector<float>(fftSize, 0.0f));
        for (std::size_t p = 0; p < numPartitions; ++p) {
            const std::size_t offset = p * partSize;
            const std::size_t count = std::min(partSize, conv.impulse.size() - offset);
            std::copy_n(conv.impulse.data() + offset, count, irFreqReal[p].data());
            Radix2Fft(irFreqReal[p], irFreqImag[p], false);
        }
    }
    decltype(conv.fdlReal) fdlReal(channels, std::vector<std::vector<float>>(numPartitions, std::vector<float>(fftSize, 0.0f)));
    auto fdlImag = fdlReal;
    std::vector<std::vector<float>> overlap(channels, std::vector<float>(partSize, 0.0f));
    std::vector<float> accumReal(fftSize);
    std::vector<float> accumImag(fftSize);

    if (rebuildImpulse) {
        conv.irFreqReal.swap(irFreqReal);
        conv.irFreqImag.swap(irFreqImag);
        conv.partitionSize = partSize;
        conv.fftSize = fftSize;
    }
    conv.fdlReal.swap(fdlReal);
    conv.fdlImag.swap(fdlImag);
    conv.overlap.swap(overlap);
    conv.accumReal.swap(accumReal);
    conv.accumImag.swap(accumImag);
    conv.fdlCursor = 0;
    conv.partitionOffset = 0;
    conv.pendingTail = 0;
}

static void ProcessDelay(Ngs2Voice& voice, std::size_t module, std::uint32_t grain, std::uint32_t sampleRate) {
    if (module >= voice.customDelay.size()) return;
    auto& delay = voice.customDelay[module];
    if (!delay.configured || sampleRate == 0) return;
    const std::size_t maxSamples = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(static_cast<double>(delay.maxLengthMs) * static_cast<double>(sampleRate) / 1000.0))) + 1;
    if (delay.ring.size() != voice.channels || (!delay.ring.empty() && delay.ring[0].size() != maxSamples)) {
        delay.ring.assign(voice.channels, std::vector<float>(maxSamples, 0.0f));
        delay.writePos = 0;
    }
    std::array<std::size_t, 8> tapSamples{};
    for (std::uint32_t t = 0; t < delay.maxTaps && t < 8; ++t) {
        if (!delay.taps[t].active) continue;
        const auto s = static_cast<std::size_t>(std::llround(static_cast<double>(delay.taps[t].delayMs) * static_cast<double>(sampleRate) / 1000.0));
        tapSamples[t] = std::min(s, maxSamples - 1);
    }
    for (std::uint32_t i = 0; i < grain; ++i) {
        const std::size_t wp = delay.writePos;
        for (std::uint32_t c = 0; c < voice.channels; ++c) {
            auto& buf = delay.ring[c];
            const float in = voice.samples[static_cast<std::size_t>(c) * grain + i];
            float wet = 0.0f;
            float feedbackSum = 0.0f;
            for (std::uint32_t t = 0; t < delay.maxTaps && t < 8; ++t) {
                if (!delay.taps[t].active) continue;
                const std::size_t rp = (wp + maxSamples - tapSamples[t]) % maxSamples;
                const float delayed = tapSamples[t] == 0 ? in : buf[rp];
                wet += delayed * delay.taps[t].wetLevel;
                feedbackSum += delayed * delay.taps[t].feedback;
            }
            buf[wp] = in + feedbackSum;
            voice.samples[static_cast<std::size_t>(c) * grain + i] = in * delay.dryLevel + wet;
        }
        delay.writePos = (wp + 1) % maxSamples;
    }
    RefreshHasSamples(voice);
}

static void ConvolutionHistory(Ngs2VoiceCustomConvolution& conv, std::uint32_t channel, std::size_t first) {
    std::fill(conv.accumReal.begin(), conv.accumReal.end(), 0.0f);
    std::fill(conv.accumImag.begin(), conv.accumImag.end(), 0.0f);
    const auto partitions = conv.irFreqReal.size();
    for (std::size_t p = first; p < partitions; ++p) {
        const auto index = (conv.fdlCursor + partitions - p) % partitions;
        const auto& xR = conv.fdlReal[channel][index];
        const auto& xI = conv.fdlImag[channel][index];
        const auto& hR = conv.irFreqReal[p];
        const auto& hI = conv.irFreqImag[p];
        for (std::size_t k = 0; k < conv.fftSize; ++k) {
            conv.accumReal[k] += xR[k] * hR[k] - xI[k] * hI[k];
            conv.accumImag[k] += xR[k] * hI[k] + xI[k] * hR[k];
        }
    }
    Radix2Fft(conv.accumReal, conv.accumImag, true);
}

static void ConvolveChannel(Ngs2VoiceCustomConvolution& conv, std::uint32_t channel, const float* input, float* output, std::size_t count) {
    auto& real = conv.fdlReal[channel][conv.fdlCursor];
    auto& imag = conv.fdlImag[channel][conv.fdlCursor];
    auto& overlap = conv.overlap[channel];
    const auto offset = conv.partitionOffset;
    const auto size = conv.partitionSize;
    std::copy_n(input, count, real.data() + offset);

    if (count != size) {
        if (offset == 0) {
            ConvolutionHistory(conv, channel, 1);
            imag.swap(conv.accumReal);
        }
        const auto taps = std::min(size, conv.impulse.size());
        for (std::size_t i = 0; i < count; ++i) {
            const float sample = real[offset + i];
            float* target = imag.data() + offset + i;
            for (std::size_t j = 0; j < taps; ++j) target[j] += sample * conv.impulse[j];
        }
        for (std::size_t i = 0; i < count; ++i) {
            const float wet = imag[offset + i] + overlap[offset + i];
            output[i] = input[i] * conv.dryLevel + wet * conv.wetLevel;
        }
        if (offset + count != size) return;
        std::copy_n(imag.data() + size, size, overlap.data());
    }
    std::fill(real.begin() + size, real.end(), 0.0f);
    std::fill(imag.begin(), imag.end(), 0.0f);
    Radix2Fft(real, imag, false);
    if (count != size) return;
    ConvolutionHistory(conv, channel, 0);
    for (std::size_t i = 0; i < count; ++i) {
        const float wet = conv.accumReal[i] + overlap[i];
        output[i] = input[i] * conv.dryLevel + wet * conv.wetLevel;
    }
    std::copy_n(conv.accumReal.data() + size, size, overlap.data());
}

static void ProcessConvolution(Ngs2Voice& voice, std::size_t module, std::uint32_t grain) {
    if (module >= voice.customConvolution.size()) return;
    const auto& info = voice.rack->customModules[module];
    auto& conv = voice.customConvolution[module];
    if (!conv.configured || conv.impulse.empty() || grain == 0) {
        CopyCustomBuffer(voice, info.source_buffer_id, info.dest_buffer_id);
        RefreshHasSamples(voice);
        return;
    }
    const auto& source = voice.Samples(info.source_buffer_id);
    auto& dest = voice.Samples(info.dest_buffer_id);
    if (source.size() != dest.size()) throw std::runtime_error("NGS2: custom buffers of different sizes are not implemented");
    const bool sampler = voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
    constexpr std::size_t TargetPartitions = 32;
    const auto maxSubmixerPartition = std::bit_floor(voice.rack->system->option.max_grain_samples);
    const auto partition = sampler ? grain : std::clamp<std::size_t>(std::bit_ceil(conv.impulse.size()) / TargetPartitions, MIN_GRAIN_SAMPLES, maxSubmixerPartition);
    EnsureConvolutionPrepared(conv, voice.channels, partition);
    if (sampler) {
        conv.pendingTail = conv.pendingTail > grain ? conv.pendingTail - grain : 0;
        if (conv.wetLevel != 0.0f && conv.impulseTail != 0) {
            for (std::uint32_t c = 0; c < voice.channels; ++c) {
                const auto* begin = source.data() + static_cast<std::size_t>(c) * grain;
                const auto* end = begin + grain;
                const auto last = std::find_if(std::make_reverse_iterator(end), std::make_reverse_iterator(begin), [](float value) { return value != 0.0f; });
                if (last == std::make_reverse_iterator(begin)) continue;
                const auto silentSamples = static_cast<std::size_t>(last - std::make_reverse_iterator(end));
                if (conv.impulseTail > silentSamples) conv.pendingTail = std::max(conv.pendingTail, conv.impulseTail - silentSamples);
            }
        }
        if (voice.samplerEnded && voice.state == Ngs2PlayState::Empty && conv.pendingTail != 0) {
            NotImplemented_nid_no_patch("NGS2: custom sampler Convolution tail after the source ends");
        }
    }
    for (std::size_t frame = 0; frame < grain;) {
        const auto count = std::min(grain - frame, conv.partitionSize - conv.partitionOffset);
        for (std::uint32_t c = 0; c < voice.channels; ++c) {
            const auto offset = static_cast<std::size_t>(c) * grain + frame;
            ConvolveChannel(conv, c, source.data() + offset, dest.data() + offset, count);
        }
        conv.partitionOffset += count;
        if (conv.partitionOffset == conv.partitionSize) {
            conv.partitionOffset = 0;
            conv.fdlCursor = (conv.fdlCursor + 1) % conv.irFreqReal.size();
        }
        frame += count;
    }
    RefreshHasSamples(voice);
}

static void ProcessChannelMixer(Ngs2Voice& voice, std::size_t module, std::uint32_t grain) {
    const auto& info = voice.rack->customModules[module];
    const auto& mixer = voice.customChannelMixer[module];
    if (!mixer.configured) {
        CopyCustomBuffer(voice, info.source_buffer_id, info.dest_buffer_id);
        return;
    }
    const auto& source = voice.Samples(info.source_buffer_id);
    auto& dest = voice.Samples(info.dest_buffer_id);
    if (source.size() != dest.size()) throw std::runtime_error("NGS2: custom buffers of different sizes are not implemented");
    const std::vector<float> input(source.begin(), source.end());
    for (std::uint32_t o = 0; o < voice.channels; o++) {
        auto* out = dest.data() + static_cast<std::size_t>(o) * grain;
        const auto* levels = mixer.level.data() + o * SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS;
        for (std::uint32_t i = 0; i < grain; i++) {
            float sum = 0.0f;
            for (std::uint32_t c = 0; c < voice.channels; c++) sum += levels[c] * input[static_cast<std::size_t>(c) * grain + i];
            out[i] = sum;
        }
    }
    RefreshHasSamples(voice);
}

Ngs2ConvolutionControl Ngs2CaptureConvolutionControl(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const auto index = param.id & 0xffu;
    if ((index & 0xe0u) != 0) throw std::runtime_error("NGS2: custom Convolution parameter position bits 5 to 7 are not implemented");
    if (index >= voice.customConvolution.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    }
    if (param.size < sizeof(Ngs2CustomVoiceConvolutionParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
    const auto& convolution = reinterpret_cast<const Ngs2CustomVoiceConvolutionParam&>(param);
    constexpr std::uint32_t MaxImpulseSamples = 16u * 48000u;
    if (convolution.ir_length > MaxImpulseSamples) NotImplemented_nid_no_patch(__func__);
    if (!std::isfinite(convolution.wet_level) || !std::isfinite(convolution.dry_level)) APS5_INVALID_ARG_EX;
    Ngs2ConvolutionControl control{index, convolution.wet_level, convolution.dry_level, {}};
    if (convolution.impulse_response != nullptr && convolution.ir_length > 0) {
        const std::size_t bytes = convolution.ir_length * sizeof(float);
        if (!GuestReadable_nid_no_patch(convolution.impulse_response, bytes)) APS5_INVALID_ARG_EX;
        control.impulse.resize(convolution.ir_length);
        if (!GuestCopyIn_nid_no_patch(control.impulse.data(), convolution.impulse_response, bytes)) APS5_INVALID_ARG_EX;
    }
    return control;
}

void Ngs2ApplyConvolutionControl(Ngs2Voice& voice, Ngs2ConvolutionControl control) {
    auto& conv = voice.customConvolution[control.index];
    conv = {};
    conv.wetLevel = control.wetLevel;
    conv.dryLevel = control.dryLevel;
    conv.impulse = std::move(control.impulse);
    conv.configured = !conv.impulse.empty();
    const auto last = std::find_if(conv.impulse.rbegin(), conv.impulse.rend(), [](float value) { return value != 0.0f; });
    if (last != conv.impulse.rend()) conv.impulseTail = static_cast<std::size_t>(last.base() - conv.impulse.begin() - 1);
}

const Ngs2CustomVoiceDelayParam& Ngs2CheckDelayControl(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const auto index = param.id & 0xffu;
    if ((index & 0xe0u) != 0) throw std::runtime_error("NGS2: custom Delay parameter position bits 5 to 7 are not implemented");
    if (index >= voice.customDelay.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_DELAY) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PARAM_ID};
    }
    if (param.size < sizeof(Ngs2CustomVoiceDelayParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
    const auto& value = reinterpret_cast<const Ngs2CustomVoiceDelayParam&>(param);
    if (value.tap_index >= voice.customDelay[index].maxTaps || value.tap_index >= 8) APS5_INVALID_ARG_EX;
    if (!std::isfinite(value.delay_ms) || !std::isfinite(value.feedback) || !std::isfinite(value.wet_level) || !std::isfinite(value.dry_level)) APS5_INVALID_ARG_EX;
    return value;
}

void Ngs2ApplyCustomParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const auto rackId = voice.rack->rackId;
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN) {
        const auto index = Ngs2CustomGainIndex(voice, param.id);
        const auto& gain = ParamAs<Ngs2CustomVoiceGainParam>(param);
        std::copy(std::begin(gain.gain), std::end(gain.gain), voice.customGain[index].target.begin());
        voice.customGain[index].configured = true;
        return;
    }
    if (Ngs2IsMasteringModuleParam(voice, param.id)) {
        ApplyMasteringModuleParam(voice, param);
        return;
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_PITCH_SHIFT) {
        const auto index = param.id & 0x1fu;
        if (index >= voice.customPitchShift.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) APS5_INVALID_ARG_EX;
        const auto& pitch = ParamAs<Ngs2CustomVoicePitchShiftParam>(param);
        auto& state = voice.customPitchShift[index];
        state.ratio = exp2f_nid_postfix(static_cast<float>(std::clamp(pitch.cents, -1200, 1200)) / 1200.0f);
        state.bypassMask = pitch.bypass_mask;
        state.changed = true;
        return;
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_DELAY) {
        const auto& delayParam = Ngs2CheckDelayControl(voice, param);
        auto& delay = voice.customDelay[param.id & 0xffu];
        auto& tap = delay.taps[delayParam.tap_index];
        tap.delayMs = std::clamp(delayParam.delay_ms, 0.0f, delay.maxLengthMs);
        tap.feedback = std::clamp(delayParam.feedback, -0.99f, 0.99f);
        tap.wetLevel = delayParam.wet_level;
        tap.active = true;
        delay.dryLevel = delayParam.dry_level;
        delay.configured = true;
        return;
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION) {
        Ngs2ApplyConvolutionControl(voice, Ngs2CaptureConvolutionControl(voice, param));
        return;
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER) {
        auto& mixer = voice.customChannelMixer[Ngs2CustomChannelMixerIndex(voice, param.id)];
        std::array<float, SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS * SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS> level{};
        const auto payload = param.size > sizeof(Ngs2VoiceParamHeader) ? static_cast<std::size_t>(param.size) - sizeof(Ngs2VoiceParamHeader) : std::size_t{0};
        std::memcpy(level.data(), reinterpret_cast<const std::uint8_t*>(&param) + sizeof(Ngs2VoiceParamHeader), std::min(payload, level.size() * sizeof(float)));
        for (auto& value : level) value = std::clamp(value, -CHANNEL_MIXER_LIMIT, CHANNEL_MIXER_LIMIT);
        mixer.level = level;
        mixer.configured = true;
        return;
    }
    if (param.id == SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP) {
        if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
        SetupCustomSubmixer(voice, ParamAs<Ngs2CustomSubmixerVoiceSetupParam>(param));
        return;
    }
    if ((param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER) {
        const auto filter = Ngs2CustomFilterParam(voice, param);
        if (Ngs2IsCustomModuleFilter(voice, filter.index)) SetCustomFilter(voice, filter);
        else Ngs2SetFilter(voice, filter);
        return;
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_REVERB) {
        const auto& params = Ngs2CustomReverbParam(voice, param);
        Ngs2SetCustomReverbParams(voice.customReverb[param.id & 0x1f], params);
        return;
    }
    if ((param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2) {
        if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) {
            throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
        }
        SetUserFxParam(voice, param.id & 0x1f, ParamAs<Ngs2CustomVoiceUserFx2Param>(param));
        return;
    }
    if ((param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX) {
        if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
            throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
        }
        const auto index = Ngs2CustomUserFxIndex(voice, param.id);
        SetCustomUserFxParam(voice, index, ParamAs<Ngs2CustomVoiceUserFxParam>(param));
        return;
    }
    if (rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
    throw std::runtime_error("NGS2: voice param " + Ngs2Hex(param.id) + " is not implemented");
}

struct UserFxProcessFrame {
    Ngs2UserFxProcessContext context;
    std::array<float*, 2 * NGS2_MAX_RACK_CHANNELS> channels;
};
static_assert(offsetof(UserFxProcessFrame, channels) == sizeof(Ngs2UserFxProcessContext));

static void SetUserFxBuffers(Ngs2Voice& voice, std::size_t module, UserFxProcessFrame& frame, std::vector<float*>& channels) {
    const auto& rack = *voice.rack;
    if (PS4_LIBRARY || rack.rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || rack.numBuffers > 3 || module + 1 != rack.customModules.size()) {
        throw std::runtime_error("NGS2: this multi-buffer UserFx handler layout is not implemented");
    }
    if ((voice.channels != 2 && voice.channels != 4) || voice.InputChannels() != voice.channels ||
        std::any_of(voice.customBuffers.begin(), voice.customBuffers.end(), [&](const auto& buffer) { return buffer.size() != voice.samples.size(); })) {
        throw std::runtime_error("NGS2: these multi-buffer UserFx channel counts are not implemented");
    }
    const auto& info = rack.customModules[module];
    const bool useRackTable = info.source_buffer_id == 0 && info.extra_buffer_id == 0;
    const auto extra = useRackTable ? 1u : info.extra_buffer_id;
    if (extra != info.source_buffer_id && extra != info.dest_buffer_id) {
        for (std::size_t p = 0; p < voice.ports.size(); p++) {
            if (voice.ports[p].dest != nullptr && rack.customPortBuffers[p] == extra) {
                throw std::runtime_error("NGS2: output from a separate UserFx extra buffer is not verified");
            }
        }
    }
    if (useRackTable) channels.resize(rack.numBuffers * NGS2_MAX_RACK_CHANNELS);
    auto** table = useRackTable ? channels.data() : frame.channels.data();
    const auto extraSlot = useRackTable ? NGS2_MAX_RACK_CHANNELS : voice.channels;
    for (std::uint32_t c = 0; c < voice.channels; c++) {
        const auto offset = static_cast<std::size_t>(c) * frame.context.num_grain_samples;
        table[c] = voice.Samples(info.source_buffer_id).data() + offset;
        table[extraSlot + c] = voice.Samples(extra).data() + offset;
    }
    frame.context.channel_data = table;
}

void Ngs2ProcessUserFx(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t sampleRate) {
    if (voice.userFx.empty() && voice.customUserFx.empty()) return;
    const auto revision = voice.waveformRevision;
    const auto channelCount = voice.channels;
    const auto checkLayout = [&] {
        if (voice.waveformRevision != revision || voice.channels != channelCount || voice.samples.size() != static_cast<std::size_t>(channelCount) * grain) {
            throw std::runtime_error("NGS2: voice setup changes during custom processing are not implemented");
        }
    };
    checkLayout();
    std::vector<float*> channels(voice.channels);
    for (std::uint32_t c = 0; c < voice.channels; c++) channels[c] = voice.samples.data() + static_cast<std::size_t>(c) * grain;
    for (std::size_t m = 0; m < voice.rack->customModuleIds.size(); m++) {
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_REVERB) {
            Ngs2ProcessCustomReverb(voice, m, grain, sampleRate);
            RefreshHasSamples(voice);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_DELAY) {
            ProcessDelay(voice, m, grain, sampleRate);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION) {
            ProcessConvolution(voice, m, grain);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER) {
            ProcessChannelMixer(voice, m, grain);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER) {
            Ngs2UpdatePeakMeter(voice, grain);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_FILTER &&
            (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || voice.IsMultiBufferSampler() || (PS4_LIBRARY && voice.customFilter[m].enabled))) {
            ProcessFilter(voice, m, grain, sampleRate);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) {
            Ngs2ProcessPitchShift(voice, m, grain);
            continue;
        }
        if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_GAIN) {
            ProcessGain(voice, m, grain);
        } else if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2) {
            auto& fx = voice.userFx[m];
            const auto& module = voice.rack->userFx[m];
            if (!fx.active || module.process_handler == nullptr) continue;
            Ngs2UserFx2ProcessContext context{channels.data(), voice.rack->userFxCommon[m].data(), fx.param.data(), fx.work.data(), fx.state.data(),
                                              module.user_data, voice.UserFxFlags(fx.flags), voice.channels, voice.channels, grain, sampleRate, 0, {}};
            int result;
            {
                const Ngs2Unlocked unlocked;
                result = module.process_handler(&context);
            }
            checkLayout();
            if (result != SCE_NGS2_OK) throw std::runtime_error("NGS2: the UserFx2 process handler failed with " + std::to_string(result));
            fx.flags = 0;
            voice.hasSamples = std::any_of(voice.samples.begin(), voice.samples.end(), [](float sample) { return sample != 0.0f; });
        } else if (voice.rack->customModuleIds[m] == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX) {
            const auto& info = voice.rack->customModules[m];
            CopyCustomBuffer(voice, info.source_buffer_id, info.dest_buffer_id);
            if (m < voice.customUserFx.size() && voice.customUserFx[m].handler != nullptr) {
                auto& fx = voice.customUserFx[m];
                UserFxProcessFrame frame{{channels.data(), fx.data[0], fx.data[1], fx.data[2],
                                          voice.UserFxFlags(fx.flags), voice.channels, grain, sampleRate}, {}};
                if (!voice.customBuffers.empty()) SetUserFxBuffers(voice, m, frame, channels);
                int result;
                {
                    const Ngs2Unlocked unlocked;
                    result = fx.handler(&frame.context);
                }
                checkLayout();
                if (result != SCE_NGS2_OK) throw std::runtime_error("NGS2: the UserFx process handler failed with " + std::to_string(result));
                fx.flags = 0;
                if (info.source_buffer_id == info.dest_buffer_id) RefreshHasSamples(voice);
                else CopyCustomBuffer(voice, info.source_buffer_id, info.dest_buffer_id);
            }
        }
    }
}

void Ngs2ProcessLegacyUserFx(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t sampleRate) {
    if (voice.userFxHandler == nullptr) return;
    std::array<float*, NGS2_MAX_RACK_CHANNELS> channels{};
    for (std::uint32_t c = 0; c < voice.channels; ++c) channels[c] = voice.samples.data() + static_cast<std::size_t>(c) * grain;
    Ngs2UserFxProcessContext context{channels.data(), voice.userFxData[0], voice.userFxData[1], voice.userFxData[2],
                                    voice.UserFxFlags(voice.userFxFlags), voice.channels, grain, sampleRate};
    int result;
    {
        const Ngs2Unlocked unlocked;
        result = voice.userFxHandler(&context);
    }
    if (result != SCE_NGS2_OK) throw std::runtime_error("NGS2: the UserFx process handler failed with " + std::to_string(result));
    voice.userFxFlags = 0;
    voice.hasSamples = std::any_of(voice.samples.begin(), voice.samples.end(), [](float sample) { return sample != 0.0f; });
}
