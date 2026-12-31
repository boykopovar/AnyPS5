# libSceNgs2.native

## add Functional

- [NGS2 mastering voice state](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native, rack 0x3000) - `sceNgs2VoiceGetState` answers the 8-byte common state and returns `0x804A8011` for other sizes, as [measured on a PS5](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6792157201) (section B, firmware 13.590.001, payload process). The PS4 library throws: its state was not measured
- [NGS2 custom module controls during rendering](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native) - a custom ChannelMixer, Filter or Reverb control sent while the system renders applies from the next grain, as other queued controls do. Console timing is not measured
