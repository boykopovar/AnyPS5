# libSceFreeTypeOt

## add Functional

- [FT_Stream_Open file callback](../../../core/libs/prx/libSceFreeTypeOt/src/System.cpp) (libSceFreeTypeOt) - not measured on a PS5: for an offset above `std::streamoff` max a read returns 0 bytes and a seek to a new position returns 1, which a zero-length `FT_Stream_ReadAt` reports as an error. The 2.4.12 [ft_ansi_stream_io](https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftsystem.c#L200-L218) ignores a failed `fseek` and skips it when `pos` already equals the offset, so there a read continues at the current file position and a seek within a `size` the guest enlarged succeeds. A read at a lower offset the host file refuses also returns 0 bytes instead of continuing.
