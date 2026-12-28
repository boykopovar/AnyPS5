# libSceIcu

## add Functional

- [StringPiece text constructors and compare](../../../core/libs/prx/libSceIcu/StringPieceInline.cpp) (libSceIcu) - 8 exports, the constructors from a C string and from a part of another piece, `set(const char*)` and `compare`, have no console ABI or behavior verification. They follow ICU 68.2's [stringpiece.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp). An object or text that cannot be read or written throws where ICU would fault. Closes when: compared with the console.
