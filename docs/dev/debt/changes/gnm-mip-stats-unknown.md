# libSceGnmDriver

## add Unknown function info

- [sceGnmDisableMipStatsReport, sceGnmRequestMipStatsReportAndReset, sceGnmSetupMipStatsReport](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver) - console behavior is unmeasured, including return values before and after setup, on a repeated disable, and whether pending counters survive. All three imports still throw `NotImplemented_nid_no_patch`. Closes when: measured on a console or firmware module.
