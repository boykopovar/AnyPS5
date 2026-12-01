# libSceJson2

## add Unknown function info

- [sce::Json::String C-string guest-pointer checks](../../../core/libs/prx/libSceJson2/Export.cpp) (libSceJson2) - C-string construction treats inaccessible text like null text, equality returns false, searches return `npos`, and append and compare throw `invalid_argument`; counted zero-length operations do not read their pointer. Console behaviour for inaccessible or concurrently unmapped text is unmeasured. Closes when: invalid C-string arguments are measured on a PS5.
