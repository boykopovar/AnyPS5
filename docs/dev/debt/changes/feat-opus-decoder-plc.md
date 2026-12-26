# libSceOpusDec

## change [libSceOpusDec]

- [libSceOpusDec](../../../core/libs/prx/libSceOpusDec/Export.cpp) uses bundled libopus 1.6.1 for mono/stereo signed-16 decoding at 8000, 12000, 16000, 24000 and 48000 Hz. The supplied module confirms the exported arguments, context inputs, 640-byte state size and creation rates. Validation errors and their precedence are recovered. The multistream context lifecycle (`sceOpusMultistreamDecInitialize`/`Terminate`) forwards to the single-stream host registry; the terminate parameter is inferred from `sceOpusDecTerminate`, not measured on a console. Multistream create and decode cover single-stream mono and coupled stereo; wider layouts, uncoupled stereo and finite timeouts still throw. Packet loss concealment calls libopus with a null packet and zero length for the last packet's duration (20 ms before the first), cut to the output capacity in 2.5 ms steps; the console's convention and PCM equivalence are unmeasured. AJM failures, context ownership and termination with live decoders remain unimplemented. Decoder state is kept in host registries, not the native guest layout.

## change [sceOpusDecCtl]

- [sceOpusDecCtl](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec, also sceOpusCeltDecCtl): the effect of requests 4012/4013, 4028, 4029, 4031, 4034/4045, 4046/4047 and 4050/4051 on decoding is not measured; their numbers match libopus's CTLs. Their argument checks, error codes, initial values, stored values and reset follow libSceOpusDec.sprx and libSceOpusCeltDec.sprx (firmware 13.42, run on a PC with AJM stubbed, not measured on a console). Gain and phase inversion go to libopus, and the final range is libopus's; that the AJM decoder scales and reports them the same way is not measured. Reset checks the AJM result words, which the host decoder has none of. Request -1 returns those words: it writes 0 to both before the first decode and throws after one. 4050 set to 1 is stored until reset, but its effect is unknown, so decoding with it set throws. In-band FEC is stored but is not applied to a later packet.

## add Functional

- [libSceOpusDec](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - the host context registry is shared by the single-stream and multistream exports, so a context id is interchangeable between them and either export can terminate the other's idle context; the console's owner and API-family scoping are unverified

# libSceOpusCeltDec

## change [sceOpusCeltDecDecode]

- [sceOpusCeltDecDecode](../../../core/libs/prx/libSceOpusCeltDec/Export.cpp): the original forwards packets to AJM codec 16 without a local CELT-only check. The backend response to SILK/hybrid packets is unresolved; packets whose TOC configuration is below 16 still throw. Decoding uses the bundled libopus decoder of [OpusDecoderLibrary](../../../core/libs/prx/libSceOpusDec/include/OpusDecoder.hpp) and shares its limits. Packet loss concealment uses libopus with a null packet and zero length, for the last packet's duration (20 ms before the first packet), cut to the output capacity in 2.5 ms steps; the console's duration convention is unmeasured. Asynchronous AJM execution is not implemented.
