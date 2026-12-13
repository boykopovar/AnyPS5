# libSceOpusDec

## add Functional

- [libSceOpusDec multistream decoders](../../../core/libs/prx/libSceOpusDec/Export.cpp) - `sceOpusMultistreamDecCreate`, `CreateEx`, the six `Decode*` exports, `Ctl`, `Cancel` and `Destroy` decode single-stream mono (1ch, 1 stream, 0 coupled) and coupled stereo (2ch, 1 stream, 1 coupled) via bundled libopus (`opus_multistream_decoder_create`). Layouts >2ch or uncoupled stereo still throw until the channel-mapping argument is established; finite timeouts still throw, and console PCM equivalence is unverified. Closes when: the mapping argument is established and console behavior is measured on a PS5.
