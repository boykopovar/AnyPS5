# libSceIcu

## change [ICU IDNA exports]

- [ICU IDNA exports](../../../core/libs/prx/libSceIcu/Idna.cpp) are unverified on a console. They run ICU 78.1 with its Unicode 17 `uts46.nrm`. [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uts46.cpp), whose names the NIDs carry, maps with Unicode 13, disallows U+2260, U+226E and U+226F under `UIDNA_USE_STD3_RULES`, and accepts an ACE label that decodes to one starting with `xn--`. Only the result is written, with a terminator if it fits, and nothing on failure; ICU may leave intermediate text in the rest of the buffer. A null `UErrorCode`, inaccessible buffers, a null handle passed to a conversion, and a handle that is closed or was not opened here call `GuestFault_nid_no_patch`; a closed handle whose address a later open reused acts as the new one, as with a console pointer. Closes when: compared with the console.
