# libSceAgcDriver

## add Functional

- [4_4_4_4 partial writes with color logic operations](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a partial write of a 4_4_4_4 UNORM target throws for a color logic operation other than COPY. The single-sample shader merge and the multisample staged merge only replace the selected bits. A full write uses the attachment logic operation.
