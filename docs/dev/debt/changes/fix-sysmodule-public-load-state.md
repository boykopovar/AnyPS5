# libSceSysmodule

## change accept the 141 ids

- [sceSysmoduleIsLoaded, sceSysmoduleLoadModule, sceSysmoduleUnloadModule](../../../core/libs/prx/libSceSysmodule/Export.cpp) (libSceSysmodule) - the modules behind 21 accepted public IDs without table names are unknown. The [firmware 13.60 payload logs](https://gist.github.com/orezraey/cd0ba9c059768de8cba81383c6847aa5#file-psysmod3-log) show all 141 accepted IDs initially unloaded (0x805A1001), including those 21, and every other ID invalid (0x805A1000), including 51 named by older firmware. The public calls track loads by ID. The reference counts measured for 0x008c are assumed for the other accepted IDs. Loading 0x00ff ended the payload process. PPSA04354 checks 0x96 at twelve sites and loads it only on 0x805A1001.
