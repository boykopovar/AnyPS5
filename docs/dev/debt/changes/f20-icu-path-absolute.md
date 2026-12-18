# libSceIcu

## add Unknown function info

- [uprv_pathIsAbsolute](../../../core/libs/prx/libSceIcu/PathAbsolute.cpp) (libSceIcu) follows the Unix branch of ICU 68.2 [putil.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/putil.cpp): a leading slash is absolute; null, empty, backslash and drive-letter paths are not. Host Windows path rules do not change the PS5 result. Checked reads throw for unreadable non-null pointers; the console ABI and invalid-memory behavior remain unmeasured. Closes when: measured on a PS5.
