# libSceXml

## add Functional

- [DocumentBuilder::initialize allocation failures](../../../core/libs/prx/libSceXml/src/DocumentBuilder.cpp) (libSceXml) - firmware 13.42 faults when allocation 2 or 9 returns null. Both raise a guest fault after releasing earlier blocks. The host also rolls back earlier blocks if an allocator throws. Recovery from callback exceptions is unmeasured.

- [SAX parser allocation failures](../../../core/libs/prx/libSceXml/src/SaxParser.cpp) (libSceXml) - recovery after allocation or callback exceptions is unmeasured. The host releases earlier initialization blocks and temporary attribute lists on exceptions. If replacing the handler fails after freeing its adapter, parsing reports a missing handler until another is installed. Firmware 13.42 leaves a dangling adapter on this allocation failure.
