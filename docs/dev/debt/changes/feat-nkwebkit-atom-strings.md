# libSceNKWebKit

## add Unknown function info

- [Atom strings](../../../core/libs/prx/libSceNKWebKit/src/WtfAtomString.cpp) (libSceNKWebKit) - unverified on a console. The table is a host container owned by the calling thread, so guest code that reads `AtomStringTable` itself finds no entries. An atom that a thread makes after its table has ended goes into a second table, which stays allocated, and so does every atom in it that another thread releases last; the free callback of an external buffer never runs then. An atom released on another thread stays allocated with a reference count of 0 until its own thread uses the same text again, sweeps its table or ends, and for good if that happens between the last sweep of the ending thread and the moment it clears the marks of its atoms (a later release frees); [AtomStringImpl.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomStringImpl.cpp) frees it at once and leaves the entry behind.
- [Text of atoms](../../../core/libs/prx/libSceNKWebKit/src/WtfAtomString.cpp) (libSceNKWebKit) - text that a program passes is read through one checked copy. If it becomes a new atom without being copied, as a literal does, its hash is calculated from the original. Text of strings that are already in the table is read directly, when an equal text is looked up and when the string leaves the table, so a literal or an external buffer has to stay readable while its atom lives.

## remove `_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_`

## remove `_ZN3WTF10AtomString6numberEi`

## remove `_ZN3WTF10AtomString6numberEj`

## remove `_ZN3WTF10AtomString6numberEm`

## remove `_ZN3WTF10AtomString6numberEy`

## remove `_ZN3WTF14AtomStringImpl10addLiteralEPKcj`

## remove `_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE`

## remove `_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE`

## remove `_ZN3WTF14AtomStringImpl3addEPKDsj`

## remove `_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE`

## remove `_ZN3WTF14AtomStringImpl3addEPKhj`

## remove `_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj`

## remove `_ZN3WTF14AtomStringImpl6lookUpEPKDsj`

## remove `_ZN3WTF14AtomStringImpl6lookUpEPKhj`

## remove `_ZNK3WTF10AtomString23convertToASCIILowercaseEv`

## remove `_ZNK3WTF10AtomString23convertToASCIIUppercaseEv`
