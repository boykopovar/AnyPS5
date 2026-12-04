# libSceIcu

## add ICU string search attributes

- [usearch_setAttribute](../../../core/libs/prx/libSceIcu/StringSearch.cpp) is exported by firmware 13.42 and delegates all three search attributes and their values to pinned ICU 78.1. Invalid attributes and sentinel values retain ICU's status behavior: `USEARCH_ATTRIBUTE_VALUE_COUNT` reports `U_ILLEGAL_ARGUMENT_ERROR` even for an incoming failure, while other prefailed calls skip handle access. Console behavior is unverified. Closes when: compared with the console.
