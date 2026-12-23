# libSceXml

## add Functional

- [SAX parser allocation failures](../../../core/libs/prx/libSceXml/src/SaxParser.cpp) (libSceXml) - recovery after allocation or callback exceptions is unmeasured. The host releases earlier initialization blocks and temporary attribute lists on exceptions. If replacing the handler fails after freeing its adapter, parsing reports a missing handler until another is installed. Firmware 13.42 leaves a dangling adapter on this allocation failure.
