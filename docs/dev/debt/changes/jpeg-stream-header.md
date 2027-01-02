# libSceJpegDec

## change [sceJpegDecDecodeWithInputControl]

- [sceJpegDecDecodeWithInputControl](../../../core/libs/prx/libSceJpegDec/Export.cpp) (libSceJpegDec): mode 1, format 9, unlisted parse scales, decode without parse or at another scale throw. Y8/Y8U8Y8V8 unmeasured. Missing frame header gives 0x80650012 on 13.42 (ParseHeader: 0x80650010/0x80650002). Host matches [13.42 callback counts](https://github.com/boykopovar/AnyPS5/pull/9760#issuecomment-6412520723) on testorig.jpg; other layouts, malformed SOS and native decode refill counts (13.60 0x3F0 threshold) are unverified. Freeing work memory without Delete leaks the host buffer. Whether a failed parse clears an earlier parsed stream is unmeasured; the host drops the failed stream. Reentrant calls on the same stream throw (console response unknown); delete or a new parse leaves an active call reading its own stream.
