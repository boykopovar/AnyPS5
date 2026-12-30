# libSceAjm.native

## change [AJM Opus mapping family 255 with several channels]

- [AJM Opus mapping family 255 with several channels](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) uses the first packet because initialization supplies neither stream counts nor a channel map. With identity mapping, the number of channels equals the stream count plus the coupled count. The decoder checks equal-duration stream boundaries using [self-delimited framing](https://datatracker.ietf.org/doc/html/rfc6716#appendix-B) and the final ordinary Opus packet. A unique stream count determines the coupled count even when a coupled stream starts in mono. Otherwise the decoder still infers coupling from each TOC stereo bit and throws if the channels do not add up. This can choose the wrong layout on ambiguous packets. The mapping and layout have not been verified on a console.
