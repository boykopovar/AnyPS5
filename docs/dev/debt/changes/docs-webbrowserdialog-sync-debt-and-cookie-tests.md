# libSceWebBrowserDialog

## remove the no-parameter prototypes follow

## change inferred from the existing dialog lifecycle

- [sceWebBrowserDialogGetEvent, sceWebBrowserDialogNavigate, sceWebBrowserDialogSetZoom](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - `sceWebBrowserDialogGetEvent` checks for null, requires the dialog to be open (otherwise returning `COMMON_DIALOG_ERROR_NOT_INITIALIZED`, `0x80B80003`), validates `size` and `reserved`, and zeroes `data`, `firstString`, and `secondString` without delivering live browser events. `sceWebBrowserDialogNavigate` and `sceWebBrowserDialogSetZoom` validate `CommonDialogBaseParam`, `size`, `url` length or zoom mode/bounds, and `reserved` before checking open state (`0x80B80003`), throwing `NotImplemented_nid_no_patch` while open. Argument layouts and precedence beyond observed validation remain unmeasured on a PS5. Closes when: measured on a PS5

## change import-resolution placeholder throws through

- [Additional callable export](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp): `8r4EJ3FiX4w#H#A` is a function record in `libSceWebBrowserDialog.sprx` from images labelled 3.20 and 13.60. The dynamic metadata maps library ID 7 to `libSceWebBrowserDialogLimited` and module ID 0 to `libSceWebBrowserDialog`. The labels do not authenticate retail firmware provenance. `libSceWebBrowserDialogUnknown_8r4EJ3FiX4w_nid_no_patch(const void* param)` forwards to `OpenDialog(param)` like `sceWebBrowserDialogOpen`, while its official name, full parameter layout, and console behavior remain unverified. Closes when: measured on a PS5

## change sceWebBrowserDialogGetResult, sceWebBrowserDialogSetCookie

- [sceWebBrowserDialogGetResult, sceWebBrowserDialogSetCookie, sceWebBrowserDialogResetCookie, sceWebBrowserDialogOpen, sceWebBrowserDialogOpenForPredeterminedContent, sceWebBrowserDialogGetEvent, sceWebBrowserDialogNavigate, sceWebBrowserDialogSetZoom](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - returning `COMMON_DIALOG_ERROR_ARG_NULL` (`0x80B8000D`) or `COMMON_DIALOG_ERROR_PARAMETER` (`0x80B8000A`) for unwritable or unreadable guest pointers is a host-safety fallback; console behaviour for unmapped memory is unmeasured. Closes when: measured on a PS5
