# libSceAvPlayer

## add Unknown function info

- [AvPlayer end of file](../../../core/libs/prx/libSceAvPlayer/src/Player.cpp) (libSceAvPlayer) - not measured on a console. When a source that is not looping ends, the player delivers `SCE_AVPLAYER_WARNING_ID` with `0x806A00A1` and then `SCE_AVPLAYER_STATE_STOP`. This follows the event callback shipped in PPSA03979 (eboot `0xdc1360`, read from disassembly): its Unreal media player maps only that warning to its end-of-playback event (`0xdc1506`) and maps `STATE_STOP` to a pause (`0xdc1384`). Its clock-based end check runs only while it is playing, so it does not run once the stop event arrives first. Whether the console sends the warning at a non-looping end, in which order relative to the stop event, and for every source type, is unverified.
