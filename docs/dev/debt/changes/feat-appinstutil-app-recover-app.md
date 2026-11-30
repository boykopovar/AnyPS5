# libSceAppInstUtil

## change [sceAppInstUtilAppPrepareOverwritePkg, sceAppInstUtilAppRecoverApp and sceAppInstUtilAppUnInstallTheme]

- [sceAppInstUtilAppPrepareOverwritePkg and sceAppInstUtilAppUnInstallTheme](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) - absent from the supplied system module and from the supplied decompiled callers; the old export inventory establishes names but not prototypes. The parameter lists (`const char*` path or content id) are from the [OpenOrbis AppInstUtil.h](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/AppInstUtil.h) (PS4). The PS5 exports may take more; the bodies still throw through `NotImplemented_nid_no_patch` and nothing here has been measured on a console.

## add Functional

- [sceAppInstUtilAppRecoverApp](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) (libSceAppInstUtil) - throws where the module sends the request to the install service; the host has no install service. Before that it returns what sibling functions return: 0x80A30003 for a null pointer or an unreadable title id, and 0x80A31000 while the initialization count is not positive. The parameter list (`const char* titleId`) follows the [OpenOrbis AppInstUtil.h](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/AppInstUtil.h) (PS4). Closes when: an install service exists on the host.
