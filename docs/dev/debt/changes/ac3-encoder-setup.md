# libSceAjm.native

## add Functional

- [AC-3 encoder setup](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - codec 7 supports the control job and record observed in [libSceAc3Enc on firmware 13.42](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738). The host opens FFmpeg's ac3 encoder for 5.1 at 48 kHz and 640 kbit/s. Both observed modes can initialize. Their PCM representation, channel order and metadata meanings remain unknown. Encoding and other codec 7 jobs throw. The stock FFmpeg recipe at 9ac4cfd195f1 omits the ac3 encoder. The setup job reports a fatal codec error when the codec is absent or FFmpeg cannot open it. Enabling ac3 in that recipe supplies the backend.
