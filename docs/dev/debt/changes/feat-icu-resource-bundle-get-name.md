# libSceIcu

## add ICU C++ resource bundle name

- [ResourceBundle::getName](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) uses the ICU 68.2 x86-64 C++ resource pointer at byte 8, `UResourceBundle::fData` at byte 8 and `UResourceDataEntry::fName` at byte 0. Console-created objects, ABI and offsets remain unverified. Inaccessible fields and address overflow throw. The returned pointer is borrowed; the caller must keep the bundle alive and its mappings stable. Closes when: compared with console-created resource bundles.
