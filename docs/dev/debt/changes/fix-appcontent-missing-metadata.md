# libSceAppContent

## change [sceAppContentAppParamGetInt]

- [sceAppContentAppParamGetInt](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - the console result for an incomplete title is unverified. A user-defined parameter lookup that finds neither `param.json` nor `param.sfo` returns `SCE_APP_CONTENT_ERROR_NOT_FOUND` as a host fallback and leaves the output untouched. Returning `SCE_APP_CONTENT_ERROR_PARAMETER` for an unwritable non-null output is also a host fallback with console behavior unmeasured.
