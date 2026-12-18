# libSceIcu

## add Functional

- [StringPiece constructors, set and compare](../../../core/libs/prx/libSceIcu/StringPiece.cpp) have no PS5 ABI or behavior measurements. The eight exports follow [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp), assuming signed char and the existing 16-byte guest layout. An unreadable source object, unwritable destination or unreadable byte reached by the length scan or comparison faults. Like find, these scans assume uniform readability within each aligned 4096-byte block.
