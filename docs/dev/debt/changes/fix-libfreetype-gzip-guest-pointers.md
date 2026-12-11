# libfreetype

## add Functional

- [FT_Gzip_Uncompress guest pointers](../../../core/libs/prx/libfreetype/src/Gzip.cpp) (libfreetype) copies `outputLength`, `input` and `output` and reads each memory callback through `GuestCopyIn`/`GuestCopyOut`, preserving `errno`. An unreadable `outputLength`, an unreadable or null `alloc`, `free` or `realloc` read when FreeType 2.15.0 calls it, and an unwritable `outputLength` or output byte that FreeType writes call `GuestFault_nid_no_patch`, because [ftgzip.c](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/gzip/ftgzip.c#L710-L770) dereferences `*output_len` first and `inflateInit2` always allocates through `alloc`; `realloc` is never read. The output and length FreeType writes before a faulting `free` are written first. An unreadable input throws through `NotImplemented_nid_no_patch`: how far zlib reads it before stopping is not modeled.
