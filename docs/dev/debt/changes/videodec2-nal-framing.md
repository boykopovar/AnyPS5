# libSceVideodec2

## add Functional

- [Videodec2 NAL framing](../../../core/libs/prx/libSceVideodec2/Export.cpp) uses an unambiguous length-prefixed unit to clear the decoder's prior three-byte Annex B framing hint. A following length prefix can then begin with the same bytes as an Annex B start code. Fully ambiguous transitions still use the current decoder hint. Console behavior on mixed-framing streams is unmeasured.
