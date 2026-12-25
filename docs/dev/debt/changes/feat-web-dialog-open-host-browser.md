# libSceWebBrowserDialog

## change [libSceWebBrowserDialog]

- [libSceWebBrowserDialog](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) - no page is drawn in the app's own window: `sceWebBrowserDialogOpen`, `sceWebBrowserDialogOpenForPredeterminedContent` and `8r4EJ3FiX4w` finish at once and `sceWebBrowserDialogGetResult` reports that the user cancelled. The 424-byte allow-list parameter and its twenty optional address pointers are validated, but the addresses are not used. Minecraft Bedrock (PPSA17221) imports `sceWebBrowserDialogOpenForPredeterminedContent` (#5744).

## change with `ANYPS5_PSN_DIALOGS=show`, a successful open

- [sceWebBrowserDialogOpen, sceWebBrowserDialogOpenForPredeterminedContent](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - with `ANYPS5_PSN_DIALOGS=show`, a successful open shows AnyPS5's generic notice that the system feature is not available, unless the page was handed to the host's browser, the player declined that or it was refused because an earlier browser request was still active; no PlayStation Network link is claimed, since no source ties this dialog to it, and the console's own display is not measured.

## add Host-safety fallback

- [Web browser dialog host page](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - `sceWebBrowserDialogOpenForPredeterminedContent` never opens its page in the host's browser, because how the console matches its allow list is not known. A page the other open calls hand to that browser (`ANYPS5_OPEN_URLS=ask` or `always`) ignores the display mode, rectangle and callback, and the dialog finishes without waiting for it. A page counts as opened once the host opener has started, so a later failure of the opener shows no notice. A parameter that does not match opens nothing and still returns 0, because the console's error for it is not measured. The 328-byte open parameter with its URL at `+0x40` follows [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/Dialog/WebBrowserDialog.cs); Hello Kitty Island Adventure (PPSA18176, 2.18.1) passes that size and layout.
