# libSceIcu

## change [ICU string search exports]

- [ICU string search exports](../../../core/libs/prx/libSceIcu/StringSearch.cpp) are firmware 13.42 exports implemented over pinned ICU 78.1. Handles and retained UTF-16 buffers are registered under locks; foreign handles, unreadable guest memory and null status pointers throw. The console close export has not been identified, so individual handles remain registered until `u_cleanup`. Borrowed collators work with guest accessors and comparisons, while `ucol_close` rejects them. `USEARCH_ATTRIBUTE_VALUE_COUNT` reports `U_ILLEGAL_ARGUMENT_ERROR` even with an incoming failure. Console behavior is unverified. Closes when: compared with the console and the close export is identified.
