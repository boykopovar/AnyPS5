# libSceNgs2.native

## add Functional

- [sceNgs2VoiceRunCommands port commands](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) - the port volume and port matrix forms of a command are validated against the rack's port count before any command is applied, and an index outside it returns `SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX`. The 13.40 native module validates the command list and returns an error code; PPSA09141 sends port 0 to a mastering rack, whose `max_ports` is 0, and aborted when this path threw `invalid_argument`. Measured on a PS5 console with firmware 13.60 (#32015) for the port volume command: with `max_ports` 1, port 0 returns 0 and ports 1 and 255 return `0x804a8357`; with `max_ports` 2, ports 0 and 1 return 0 and port 255 returns `0x804a8357`; a batch that mixes a valid command with a bad-port one returns `0x804a8357` and nothing in it applies. The port matrix form is not measured on a console.
