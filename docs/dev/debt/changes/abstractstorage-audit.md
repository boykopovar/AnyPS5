# libSceAbstractStorage

## add Silent stubs

- [Inert class metadata and destructor stubs](../../../core/libs/prx/libSceAbstractStorage/Export.cpp) (`_ZN15AbstractStorage12SerializableD1Ev`, `_ZN15AbstractStorage12SerializableD2Ev`, `_ZNK15AbstractStorage14MemfileContent10GetServiceEv`, `_ZNK15AbstractStorage14MemfileContent13GetCapabilityEv`, `_ZNK15AbstractStorage6Folder7GetTypeEv`, `_ZNK15AbstractStorage7Content7GetTypeEv`, `_ZNK15AbstractStorage7Storage7GetTypeEv`): audited constant/empty firmware-matched bodies (`Serializable` dtors are no-ops, `GetService` returns `-1`, `GetCapability` returns `0x17C1A`, `Storage`/`Folder`/`Content` `GetType` return `1`/`2`/`3` without dereferencing `this` or backed instances); documented rather than throwing because titles inspect metadata queries alongside `readExternal`/`writeExternal`. Closes when: full AbstractStorage object lifecycle and backend dispatch are implemented.
