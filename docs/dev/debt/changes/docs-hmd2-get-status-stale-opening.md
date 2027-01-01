# libSceHmd2

## change PPSA09030 imports from its

- [sceHmd2ReprojectionGetStatus](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - inside a session on firmware 13.40 (PPSA01317) it answered 0 and wrote 0x68 bytes (zeros to 0x28, four advancing timestamps at 0x28/0x30/0x38/0x40, then zeros) and 0x8A720008 for a null output. It answers `0x8a72000b` without a session without writing, and inside a session clears the 0x68 bytes and writes the process time advanced by the session timing at those offsets; the timestamp bases and increments are not measured.
