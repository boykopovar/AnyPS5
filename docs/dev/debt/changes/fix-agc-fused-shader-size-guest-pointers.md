# libSceAgc

## add Unknown function info

- [sceAgcGetFusedShaderSize](../../../core/libs/prx/libSceAgc/Misc/src/ShaderFusion.cpp) (libSceAgc) - not measured on a console: what `sceAgcGetFusedShaderSize` and `sceAgcGetFusedShaderSize_0080` return for a shader header they cannot read or a size output they cannot write. Both copy the two shader headers in and the size record out through the checked guest copies and refuse an unreadable or unwritable pointer like a null one (an invalid-argument exception) instead of faulting on the host. The output range is checked writable under a `GuestArena::HostWrite` bracket before the record is stored, so an output that crosses into a read-only page is refused without a partial write; a write-watch-armed page is not exercised by a test. Only the two headers and the size record are covered: the register, semantic and code pointers behind the headers, which `sceAgcFuseShaderHalves_0200` and the geometry layout also read, are not checked here.
