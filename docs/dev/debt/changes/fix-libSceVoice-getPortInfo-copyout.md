# libSceVoice

## add Functional

- [sceVoiceGetPortInfo guest output](../../../core/libs/prx/libSceVoice/Export.cpp) (libSceVoice) - returning `SCE_VOICE_ERROR_INVALID_ARGUMENT` for an unwritable `portInfo` pointer is a host-safety fallback; whether the console faults or returns an argument error on unmapped memory is unmeasured. Writability of the written output range (full `VoicePortInfo` before the first `sceVoiceStart`, or the `port_type`/`state` and `byte_count`/`frame_size` pairs after it) is checked with `GuestWritable_nid_no_patch` before copying, leaving the destination untouched if it is not writable; concurrent protection changes between the check and copy are not serialized.
