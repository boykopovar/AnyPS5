# libSceWebBrowserDialog

## add Functional

- [sceWebBrowserDialogOpen parameter check](../../../core/libs/prx/libSceWebBrowserDialog/Export.cpp) (libSceWebBrowserDialog) - a common-dialog base at `+0x00` that is not valid returns `0x80B8000A`, for `8r4EJ3FiX4w` too, which shares the check in firmware 9.00. On a PS5 (firmware 12.40, payload process; a title process may differ) a zeroed 0x100-byte block and one with only 0x100 in its first word returned that code ([census](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261017-gt-census.log#L594-L596)). Both blocks have a bad base and 0 instead of 0x148 at `+0x30`, so which check refused them is not known. A valid base with another size at `+0x30` or an unusable URL is unmeasured: it opens nothing and still returns 0. That the dialog keeps its state after a refusal is also unmeasured.
