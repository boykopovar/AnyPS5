# libSceNKWebKit

## add Unknown function info

- [WTF::SymbolImpl::createNullSymbol and create](../../../core/libs/prx/libSceNKWebKit/src/WtfSymbolImpl.cpp) (libSceNKWebKit) - not compared with a console module. Follows pinned [SymbolImpl.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/SymbolImpl.h) and [SymbolImpl.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/SymbolImpl.cpp): allocates a 40-byte `BufferSubstring` `SymbolImpl` with `StringSymbol`, advances the shared `nextHashForSymbol` counter, unwraps `BufferSubstring` owners, and uses guest `EmptyStringImpl` for null symbols. `Release` frees unregistered symbols and terminates on registered symbols (`SymbolRegistry` is unimplemented). Unreadable inputs, null buffers, nested substring owners, and overflowing refcounts throw. Closes when: compared with a console module.

## remove `_ZN3WTF10SymbolImpl16createNullSymbolEv`
## remove `_ZN3WTF10SymbolImpl6createERNS_10StringImplE`
