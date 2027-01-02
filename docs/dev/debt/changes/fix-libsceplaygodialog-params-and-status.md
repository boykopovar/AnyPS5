# libScePlayGoDialog

## change [scePlayGoDialogGetStatus and scePlayGoDialogUpdateStatus]

- [scePlayGoDialogGetStatus and scePlayGoDialogUpdateStatus](../../../core/libs/prx/libScePlayGoDialog/Export.cpp) refresh a running progress-bar dialog from `scePlayGoGetProgress` and otherwise return dialog state values without updating host dialog presentation. Disc-change and request-install modes copy their nested blocks and finish when that copy succeeds; their service-driven presentation remains unimplemented.

## change [scePlayGoDialogOpen]

- [scePlayGoDialogOpen](../../../core/libs/prx/libScePlayGoDialog/Export.cpp) copies the 104-byte nested parameter block from SharpProspero's PS5 bindings and queries PlayGo progress for progress-bar chunk lists. A handle other than 1, a mode other than 1 to 3, a progress-bar type other than 0 or 1, a disc-change type other than 0, a request-install type outside 0 to 2, a chunk count above 1000, an unterminated label, and a non-null nested pointer for a mode that does not use it throw `NotImplemented_nid_no_patch`. The host UI stub still finishes immediately when PlayGo reports the listed chunks complete; service-driven failures and transitions remain unimplemented. Closes when: measured on a PS5.
