# libSceJson2

## add Unknown 3.20 import declarations

- [sce::Json::Value payload handle and type guards](../../../core/libs/prx/libSceJson2/Export.cpp) (libSceJson2) - `AssignPayload` throws through `NotImplemented_nid_no_patch` for a complex source with a null handle (a String, Array or Object type with a null `String*`, `Array*` or `Object*`) and for a source type outside `TypeNull` to `TypeObject`. The type-specific constructors and setters taking `String`, `Array` or `Object` admit only storage-backed handles and return early on a missing header, so these paths are reachable only through crafted guest `Value` bytes, including via the `Value` copy constructor and assignment operator, which forward the source `Value`; what the reference module and the console do with them is unmeasured. Closes when: measured on a PS5 or read from the reference module.
