# libpng16

## remove [Callable exports]

## remove [Five additional callable NIDs]

## remove [Older callable NIDs]

## add Functional

- [PNG integer readers](../../../core/libs/prx/libpng16/IntegerReaders.cpp): `png_get_uint_16` and `png_get_uint_32` follow the [bundled libpng header](https://github.com/pnggroup/libpng/blob/cd952f49f95bb27154ae77dbb103032d95f6e580/png.h#L2784-L2791) for readable input buffers. Console behavior has not been measured.

- [libpng 1.6 public API](../../../core/libs/prx/libpng16/CMakeLists.txt): the other exports forward to the bundled libpng 1.6.59, with guest-ABI callbacks and guest `FILE` streams. Names were recovered by hashing public libpng names to the exported NIDs. Behavior of the console module is unmeasured, including exports of older libpng releases. Guest jump functions are recorded per PNG object and released once libpng has destroyed it; a destroy that the guest jumps out of keeps the record.
