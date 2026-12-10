# libSceNgs2.native

## add Functional

- [sceNgs2VoiceRunCommands port commands](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) - the port volume and port matrix forms of a command are validated against the rack's port count before any command is applied, and an index outside it returns `SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX`. The 13.40 native module validates the command list and returns an error code; PPSA09141 sends port 0 to a mastering rack, whose `max_ports` is 0, and aborted when this path threw `invalid_argument`. The console result for the mixed event and invalid port case is inferred from the validation order. Closes when: measured on a PS5.
