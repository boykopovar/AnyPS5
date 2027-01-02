# libc

## add Functional

- [Mixed numbered and unnumbered printf conversions](../../../core/libs/prx/libc/include/WindowsFormatting.hpp) (libc) differ from a payload process on a PS5 (firmware 13.60), where `snprintf` of `%2$d %1$d %d` with 1, 2 gives `2 1 1`: the guest formatter gives `2 1 2`, taking the position after the last numbered one. On Linux and macOS such a format uses the host libc: glibc gives `2 1 1`, but aborts when a position is skipped (`%3$d %d`) at `_FORTIFY_SOURCE` 2 or above, and macOS's libc gives `2 1 2` (read from its source, not run). One measured case does not settle the console's rule.
