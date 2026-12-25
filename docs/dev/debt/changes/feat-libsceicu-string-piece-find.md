# libSceIcu

## add Functional

- [StringPiece::find](../../../core/libs/prx/libSceIcu/StringPiece.cpp) - follows the [ICU 68.2 member](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp#L54-L71), not console measurements: a needle may match past the text length and a negative offset reads before the text. A text or needle byte the loop reads that the guest cannot read faults, as does an unreadable piece. Guest bytes are read in aligned 4096-byte blocks, which assumes that readability does not change within one block.
