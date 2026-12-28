# libSceAgc

## add Unknown function info

- [Marker text pointers](../../../core/libs/prx/libSceAgc/DcbState/src/Marker.cpp) (libSceAgc) - the eight `sceAgcDcb*Marker`/`sceAgcAcb*Marker` push and set functions copy the text with a checked guest copy and throw a named error for text that cannot be read. A PS5 (firmware 11.60, payload process, two equal runs; a title process may differ) raised SIGSEGV for the text 0x10 in the four Dcb functions, and a push or set of a null text wrote the three dwords of an empty text, as here. For a null text with length 4 `sceAgcDcbPushMarkerSpan` and `sceAgcDcbSetMarkerSpan` returned null and left the cursor, with three dwords of the packet already written; here every null text with a length still throws, because other lengths and the Acb functions are not measured.
