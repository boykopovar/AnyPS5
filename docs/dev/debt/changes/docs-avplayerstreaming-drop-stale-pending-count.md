# libSceAvPlayerStreaming

## change [libSceAvPlayerStreaming pending exports]

- [libSceAvPlayerStreaming pending exports](../../../core/libs/prx/libSceAvPlayerStreaming/Export.cpp) - 11 named callable exports (`MvpHttpAbort`, `MvpHttpDeInit`, `MvpHttpGet`, `MvpHttpHead`, `MvpHttpHeadCleanup`, `MvpHttpInit`, `MvpHttpPost`, `MvpHttpSetCert`, `MvpHttpSetRecvTimeout`, `MvpHttpSetRedirectCb`, `sceTsOpenFileEx`) from the [PS5 3.20 export table](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceAvPlayerStreaming.c) (cross-checked against PS5 firmware 13.60) still have unverified signatures and behaviour; their declarations use the no-parameter unknown-signature convention and throw through `NotImplemented_nid_no_patch`. The other 23 exports in `Export.cpp` are covered by the entries below.
