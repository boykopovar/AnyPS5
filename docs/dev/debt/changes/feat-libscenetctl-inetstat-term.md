# libSceNetCtl

## add Functional

- [sceInetStatTerm](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl, NID `W4wSTmiI4+0`) - an empty `void` function: in the 13.40 module its body at `0x5660`, right after `sceInetStatInit`, is a bare `ret` ([#27751](https://github.com/boykopovar/AnyPS5/pull/27751)), and the [version-pinned export records](https://gist.github.com/kyon-eth/3fbb1a4a6f95a936b4cd58e9c3d8c50c/5e3af709224ed8235af11337309af0725e5685cb) give it an ELF size of 1 byte in both images (`0x5600` and `0x5660`). So it reads no argument, changes nothing and writes no return value. It leaves the callback tables alone, although `sceNetCtlTerm` here clears the IPv4 one after KytyPS5 while its own 13.40 body is also a bare `ret`. Read from that disassembly, not measured on a console.
