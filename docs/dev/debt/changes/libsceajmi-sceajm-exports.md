# libSceAjmi

## add Context and batch aliases

- Console behavior remains unverified for the `sceAjm*` [lifecycle, batch submission and parser exports](../../../core/libs/prx/libSceAjmi/Export.cpp) of this module (context, module, memory, instance, batch wait, cancel, start-buffer and error-dump calls, `sceAjmStrError` and the two parsers). The names are in the [3.20 export table of `libSceAjmi`](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceAjmi.c); they forward to `libSceAjm.native` and so share its handles, state and [known gaps](libSceAjm.native.md). `sceAjmInstanceExtend` and `sceAjmInstanceSwitch` are not exported here.
