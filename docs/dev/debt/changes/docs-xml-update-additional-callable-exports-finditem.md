# libSceXml

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceXml/Export.cpp) - 10 callable NIDs match the [public 3.20 catalogue](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceXml.c) and the [selected export metadata](https://gist.github.com/kyon-eth/d35bcd082a172a28ada2052647b0ff20/72a4f16fcb238e61dc8c6424dc26eee106e6c8ce) from two version-labelled images (SHA-256 `3d83607a2ed81110a37d677e5ba1936a01cb78c5847a2e9b582a4a981d313050`). The labels are not authenticated. The names match the pinned NID name database above and hash to the recorded NIDs. Eight of the 10 now have prototypes and behaviour recorded above, including `findItem(const String*)`; the remaining two, `findItem(NodeId)` and `getXmlMeta`, keep throw-through declarations because their PS5 behaviour is not established.
