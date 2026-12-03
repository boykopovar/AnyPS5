# libSceJsc

## add Functional

- [Inspector::ContentSearchUtilities::lineEndings guest pointer validation](../../../core/libs/prx/libSceJsc/src/ContentSearchUtilities.cpp) (libSceJsc) - null, overflowing, unreadable or unwritable `result`, `text`, `StringImpl`, character storage or allocated buffer spans throw `std::invalid_argument` while preserving `errno` and releasing any allocated buffer where WebKit faults; character storage is read-prepared once and preflighted across its full span before scanning in bounded chunks. Closes when: console behavior on invalid pointers is measured.
