# relinker

## add Build

- [ADCX/ADOX lowering](../../../core/relinker/codegen/src/x86/AdxLowering.cpp) under `--to-rosetta` follows their entries in [Intel SDM volume 2A](https://cdrdv2-public.intel.com/812383/253666-sdm-vol-2a.pdf) and keeps the other arithmetic flags. It is covered by the converter tests; execution under Rosetta is not measured.
