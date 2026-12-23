# libSceAgcDriver

## add Functional

- [In-place binding on integrated GPUs](../../../core/libs/prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp) - binding written and atomic elements in place and making no draw input mirror on an integrated GPU on Windows is unmeasured and untested on AMD and Intel integrated GPUs (tested only with a mocked policy on a discrete NVIDIA GPU), and this path gets no read traps over its host imports. An Intel UHD on Windows fails a host-import test ([#12522](https://github.com/boykopovar/AnyPS5/issues/12522)), and a 780M's import budget refuses imports, which keep the copy path ([#7047](https://github.com/boykopovar/AnyPS5/issues/7047)).
