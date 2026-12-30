# libSceJsc

## add Unknown function info

- [JSString handle guards](../../../core/libs/prx/libSceJsc/Export.cpp) (libSceJsc) - `JSStringGetMaximumUTF8CStringSize_nid_postfix`, `JSStringGetUTF8CString_nid_postfix`, `JSStringIsEqual` and `JSStringIsEqualToUTF8CString` probe non-null `GuestJSString` handles with `GuestCopyIn_nid_no_patch` while preserving `errno`, and `JSStringRetain_nid_postfix` checks `GuestWritable_nid_no_patch` on a readable handle, calling `GuestFault_nid_no_patch` when inaccessible or read-only because WebKit dereferences those handles directly. `JSStringCreateWithCharacters_nid_postfix`, `JSStringCreateWithUTF8CString_nid_postfix` and `JSStringIsEqualToUTF8CString` copy guest character inputs directly via `GuestCopyIn_nid_no_patch`. Console behaviour on bad handles is unmeasured.
