# libSceAgcDriver

## change [Native multisampled depth import]

- [Native multisampled depth import](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - refuses an HTILE that is not pipe-aligned (`0x2af` bit 18 is zero) and holds more than one word: which tile each word describes is not decoded for that layout. When every word is the same, their order proves nothing else, so such an HTILE is imported if that word proves the depth and stencil clear. Sonic Superstars (PPSA06888) uses the layout with iterate-256 also off (`DB_Z_INFO` bit 20 is zero) on its 2x depth targets; the title was not run with this. The size of the range is the pipe-aligned one.
