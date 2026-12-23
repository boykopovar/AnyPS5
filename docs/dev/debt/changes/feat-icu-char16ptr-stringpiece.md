# libSceIcu

## add Functional

- [Char16Ptr, ConstChar16Ptr and inline StringPiece members](../../../core/libs/prx/libSceIcu/Char16Ptr.cpp) - their 8-byte pointer and 16-byte `StringPiece` layouts, argument order and clamping in [StringPieceInline.cpp](../../../core/libs/prx/libSceIcu/StringPieceInline.cpp) follow the [ICU 68.2 char16ptr.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/char16ptr.h), [stringpiece.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/stringpiece.h) and [stringpiece.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp), not console measurements. The destructors read nothing; an unreadable or unwritable object throws where ICU would fault.
