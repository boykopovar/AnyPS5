# libSceVoiceQoS

## change [sceVoiceQoSEnableChat, sceVoiceQoSDisableChat and sceVoiceQoSInitHQ]

- [sceVoiceQoSEnableChat, sceVoiceQoSDisableChat, sceVoiceQoSInitHQ and sceVoiceQoSSetMode](../../../core/libs/prx/libSceVoiceQoS/Export.cpp): zero-argument chat wrappers and sceVoiceQoSSetMode validate initialization and throw because the chat backend and mode setting are unimplemented; sceVoiceQoSInitHQ forwards directly to sceVoiceQoSInit. The sceVoiceQoSInitHQ forwarding, sceVoiceQoSSetMode error, and the chat wrappers' not-initialized result are not measured on a console and mirror the libSceVoice behaviour.
