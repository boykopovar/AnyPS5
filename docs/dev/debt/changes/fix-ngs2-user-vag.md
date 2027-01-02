# libSceNgs2.native

## add Unknown function info

- [sceNgs2ParseWaveformUser for VAGp](../../../core/libs/prx/libSceNgs2.native/src/System.cpp) (libSceNgs2.native) - not measured on a console. The header and the declared data size are read through the handler (256 MiB at most, as for RIFF) and parsed as `sceNgs2ParseWaveformData` parses them. Which ranges the module requests from the handler is unmeasured.
