# libSceEsvm

## add Additional callable exports

- [Widevine provisioning and decoder-mode exports](../../../core/libs/prx/libSceEsvm/Export.cpp) (libSceEsvm) - parameterless `int` import placeholders that throw through `NotImplemented_nid_no_patch`; signatures and behavior are unverified, and no provisioning, certificate handling, decryption or decoder selection is implemented. The firmware 12.70 module exports `sceEsvmCreateMediaKeys2`, `sceEsvmGetMetrics`, `sceEsvmGetProvisioningRequest`, `sceEsvmGetServiceCertificateRequest`, `sceEsvmHandleProvisioningResponse`, `sceEsvmIsProvisioned`, `sceEsvmMediaKeysDecryptAudioData`, `sceEsvmParseAndLoadServiceCertificateResponse`, `sceEsvmSetMediaKeys` and `sceEsvmSetServiceCertificate` through its `libSceEsvmWidevine` library and `sceEsvmUseCustomMusicCoreForDecoderMode` through `libSceEsvmDecoderModeEx`; each name hashes to its NID.
