# libSceAudioOut

## add Functional

- [sceAudioOut2GetSystemState loudness](../../../core/libs/prx/libSceAudioOut/src/AudioOut2System.cpp) (libSceAudioOut) - always writes 0, as a float at `+0x00`. On a PS5 (firmware 12.40, payload process; a title process may differ) that float was -70.0 in three of nine reads ([one](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261017-gt-census.log#L271)), [-66.15](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261018-gt13-census.log#L271) in one and between -23.74 and -23.11 in five ([one](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261013-172400.log#L357)). What the console was playing and how it computes the value are not known.
