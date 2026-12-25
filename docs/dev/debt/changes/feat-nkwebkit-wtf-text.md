# libSceNKWebKit

## add Unknown function info

- [WTF print streams](../../../core/libs/prx/libSceNKWebKit/src/WtfPrintStream.cpp) (libSceNKWebKit) - not compared with a console module. `PrintStream::printf`, `printInternal` and `dumpCharacter` follow [PrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp), and [`StringPrintStream`](../../../core/libs/prx/libSceNKWebKit/src/WtfStringPrintStream.cpp) follows [StringPrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.cpp). `TypedArrayMode` has the four values of 613.1.17 ([JSArrayBufferView.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/JSArrayBufferView.cpp)) instead of 11.x flags. Faults: an unknown `ClockType` or `TypedArrayMode`, and a formatting error on an empty `StringPrintStream`. Closes when: compared with a console module.
- [WTF dates and object dumps](../../../core/libs/prx/libSceNKWebKit/src/WtfGregorianDateTime.cpp) (libSceNKWebKit) - not compared with a console module. The `GregorianDateTime` constructors follow [GregorianDateTime.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/GregorianDateTime.cpp) of 613.1.17: fractions of a millisecond round down, and beyond the JavaScript range of 8.64e15 ms, for infinity and for NaN the fields are what its double arithmetic gives in a compiled engine, where conversions to `int` stop at the limits. 11.x cuts fractions and gives zeros there. `BitVector::dump`, `MetaAllocatorHandle::dump`, `MediaTime::toJSONString` and `String::numberToStringFixedWidth` give the text of a compiled 610.2.8 engine. Faults: `BitVector::dump` on an empty or deleted hash table value, and `numberToStringFixedWidth` with more than 2^31 places on a number that rounds to zero. Closes when: compared with a console module.
- [WTF symbols, symbol registry and external strings](../../../core/libs/prx/libSceNKWebKit/src/WtfSymbolRegistry.cpp) (libSceNKWebKit) - not compared with a console module. Symbols and `SymbolRegistry` (16 bytes) follow [SymbolImpl.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/SymbolImpl.cpp) and [SymbolRegistry.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/SymbolRegistry.cpp) of 613.1.17, [`ExternalStringImpl`](../../../core/libs/prx/libSceNKWebKit/src/WtfExternalString.cpp) the same text of 11.x. The registry holds 16-byte keys without a reference, so a registered symbol lives as long as its users and leaves the registry when it is freed. The constructor of the registry is not a named export, so its size is unverified. Faults: a null key. Closes when: compared with a console module.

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

## remove `_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE`

## remove `_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE`

## remove `_ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE`

## remove `_ZN3WTF6String24numberToStringFixedWidthEdj`

## remove `_ZNK3WTF9BitVector4dumpERNS_11PrintStreamE`

## remove `_ZNK3WTF9MediaTime12toJSONStringEv`

## remove `_ZN3WTF10StringImpl5adoptEONS_12StringBufferIDsEE`

## remove `_ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE`

## remove `_ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE`

## remove `_ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE`

## remove `_ZN3WTF10SymbolImpl16createNullSymbolEv`

## remove `_ZN3WTF10SymbolImpl6createERNS_10StringImplE`

## remove `_ZN3WTF17PrivateSymbolImpl6createERNS_10StringImplE`

## remove `_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE`

## remove `_ZN3WTF14SymbolRegistryD1Ev`

## remove `_ZN3WTF14SymbolRegistryD2Ev`
