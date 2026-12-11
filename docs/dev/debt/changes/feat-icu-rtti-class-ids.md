# libSceIcu

## add Functional

- [RTTI class identifiers](../../../core/libs/prx/libSceIcu/RttiClassIds.cpp) (libSceIcu) - `getStaticClassID` and `getDynamicClassID` for `Locale`, `ParsePosition`, `UnicodeString`, `UnicodeSet`, `UnicodeFilter` and `UnicodeFunctor` return the matching class identifier of the bundled ICU 78. ICU class identifiers are opaque unique addresses, so forwarding keeps the identity relationships callers rely on (`getDynamicClassID` equals the class's `getStaticClassID`, and distinct classes differ), but the console's own identifier values are unmeasured. Classes whose `getStaticClassID` the bundled ICU build does not link (`ResourceBundle`, `CanonicalIterator`, `UnicodeSetIterator`, `RuleBasedBreakIterator`, `StringCharacterIterator`, `UCharCharacterIterator`) are left unimplemented, and the service, collection and enumeration classes are not addressed here.
