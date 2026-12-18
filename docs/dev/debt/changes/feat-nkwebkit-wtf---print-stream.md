# libSceNKWebKit

## add Unknown function info

- [WTF::PrintStream](../../../core/libs/prx/libSceNKWebKit/src/PrintStream.cpp) (libSceNKWebKit) - not compared with a console module. `printf` and `printfVariableFormat` forward the SysV `va_list` to the virtual `vprintf` slot (slot 2) of `WTF::PrintStream` following [PrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp#L41-L63). Closes when: compared with a console module.

## remove `_ZN3WTF11PrintStream20printfVariableFormatEPKcz`

## remove `_ZN3WTF11PrintStream6printfEPKcz`
