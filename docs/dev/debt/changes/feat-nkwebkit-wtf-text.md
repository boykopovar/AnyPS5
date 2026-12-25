# libSceNKWebKit

## add Unknown function info

- [WTF print streams](../../../core/libs/prx/libSceNKWebKit/src/WtfPrintStream.cpp) (libSceNKWebKit) - not compared with a console module. `PrintStream::printf`, `printInternal` and `dumpCharacter` follow [PrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp), and [`StringPrintStream`](../../../core/libs/prx/libSceNKWebKit/src/WtfStringPrintStream.cpp) follows [StringPrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.cpp). `TypedArrayMode` has the four values of 613.1.17 ([JSArrayBufferView.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/JSArrayBufferView.cpp)) instead of 11.x flags. Faults: an unknown `ClockType` or `TypedArrayMode`, and a formatting error on an empty `StringPrintStream`. Closes when: compared with a console module.

## remove `_ZN3WTF11PrintStream20printfVariableFormatEPKcz`

## remove `_ZN3WTF11PrintStream6printfEPKcz`

## remove `_ZN3WTF13dumpCharacterERNS_11PrintStreamEc`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEN3JSC14TypedArrayModeE`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEPKc`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEa`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEb`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEd`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEf`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEh`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEi`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEj`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEl`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEm`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEs`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEt`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEx`

## remove `_ZN3WTF13printInternalERNS_11PrintStreamEy`

## remove `_ZN3WTF17StringPrintStream11tryToStringEv`

## remove `_ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv`

## remove `_ZN3WTF17StringPrintStream5resetEv`

## remove `_ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag`

## remove `_ZN3WTF17StringPrintStream8toStringEv`

## remove `_ZN3WTF17StringPrintStream9toCStringEv`

## remove `_ZN3WTF17StringPrintStreamC1Ev`

## remove `_ZN3WTF17StringPrintStreamC2Ev`

## remove `_ZN3WTF17StringPrintStreamD0Ev`

## remove `_ZN3WTF17StringPrintStreamD1Ev`

## remove `_ZN3WTF17StringPrintStreamD2Ev`
