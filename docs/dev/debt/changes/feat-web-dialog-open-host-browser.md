# libSceWebBrowserDialog

## change [libSceWebBrowserDialog]

- [libSceWebBrowserDialog](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) - no page is drawn in the app's own window: `sceWebBrowserDialogOpen`, `sceWebBrowserDialogOpenForPredeterminedContent` and `8r4EJ3FiX4w` finish at once and `sceWebBrowserDialogGetResult` reports that the user cancelled. The 424-byte allow-list parameter and its twenty optional address pointers are validated, but the addresses are not used. Minecraft Bedrock (PPSA17221) imports `sceWebBrowserDialogOpenForPredeterminedContent` (#5744).

## add Host-safety fallback

- [Web browser dialog host page](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - with `ANYPS5_OPEN_URLS=ask` or `always` the page opens in the host's default browser, under the address checks and limits of `sceSystemServiceLaunchWebBrowser`. The dialog does not wait for that browser, the allow list does not restrict it, and the display mode, rectangle and callback are ignored. The 328-byte open parameter with its URL at `+0x40` follows [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/Dialog/WebBrowserDialog.cs); Hello Kitty Island Adventure (PPSA18176, 2.18.1) passes that size and layout. A parameter that does not match opens nothing and still returns 0, because the console's error for it is not measured.
