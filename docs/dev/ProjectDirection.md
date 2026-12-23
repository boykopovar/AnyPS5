# Project directions

## Open discussions

### [GPU backend comparison](https://github.com/boykopovar/AnyPS5/discussions/32098)

The current AGC driver remains the default. Performance PRs for it are welcome while we follow
[AnyKyty](https://github.com/simnJS/AnyPS5/tree/AnyKyty) and [XatiX's Recode](https://github.com/XatiX/AnyPS5/tree/recode/main).

We will compare all three backends on Linux and Windows across multiple titles and hardware configurations.
For each comparison, we will run the same scene on the same machine with matching settings, test cold and warm
caches, and publish frame times, FPS, memory use and rendering issues in [#32098](https://github.com/boykopovar/AnyPS5/discussions/32098).

If an alternative consistently performs better for a particular title or hardware configuration and renders
correctly, we will offer it as an optional backend.

#### Related discussions

- [Kyty as a second AGC backend](https://github.com/boykopovar/AnyPS5/discussions/22713)
- [Benchmark comparing the current AGC driver, AnyKyty and XatiX Recode (Unified)](https://github.com/boykopovar/AnyPS5/discussions/31511)

### Testing

- [Compare `libc` and `libSceRtc` results with PS5 measurements in CTest](https://github.com/boykopovar/AnyPS5/discussions/31901)
- [Cross-check import resolution in the loader and the import audit](https://github.com/boykopovar/AnyPS5/discussions/31605)
- [Require file isolation tests for changes to `/app0` and `/hostapp` lookups](https://github.com/boykopovar/AnyPS5/discussions/31859)

### Graphics and memory

- [Adapt PS5 unified memory access to different host GPUs](https://github.com/boykopovar/AnyPS5/discussions/30732)
- [Resolve buffer, image and sampler descriptors on the GPU](https://github.com/boykopovar/AnyPS5/discussions/1612)

## Closed discussions

- [Reduce test rebuilds after AGC or shader header changes](https://github.com/boykopovar/AnyPS5/discussions/10125)
- [Track coverage of imported functions alongside declared exports](https://github.com/boykopovar/AnyPS5/discussions/9751)
- [Bisect CI failures on `main` to identify the responsible merge](https://github.com/boykopovar/AnyPS5/discussions/4345)
