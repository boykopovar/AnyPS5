# libSceErrorDialog

## add Functional

- [sceErrorDialogClose](../../../core/libs/prx/libSceErrorDialog/Export.cpp) (libSceErrorDialog) - returns 0 and keeps the status when the dialog is initialized and none is open, as on a PS5 (firmware 12.40, payload process; a title process may differ) after an open that the console refused with `0x80ED0007` ([census](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261017-gt-census.log#L565-L570)). Unmeasured: closing right after `sceErrorDialogInitialize` without an open, which takes the same path here, and closing before `sceErrorDialogInitialize` or after the dialog finished, which return `0x80ED0005`.
