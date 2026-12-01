# libSceAppContent

## change [Download partition expansion]

- [Download partition expansion](../../../core/libs/prx/libSceAppContent/Export.cpp) - the quota units and hardware shrink behavior remain unverified. `/download0`, `/download1` and `/download2` expansion tracks size monotonically and reports available space in `sceAppContentDownloadDataGetAvailableSpaceKb`; `/download0` counts its size in MiB, as PPSA01649 passes it, `/download1` and `/download2` in bytes. The module read for the shrink entry above does not check the size of `sceAppContentDownload1Expand` for 0, so this library throws for 0 as it does for sceAppContentDownload0Expand.
