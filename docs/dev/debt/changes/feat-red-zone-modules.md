# relinker

## add Functional

- `--frame-red-zone` frames the bundled guest modules too, each from its own `.eh_frame` FDEs as for the executable; a module without them is left unframed rather than refused ([framing](../../../core/relinker/relinker/src/pipeline/RedZoneFraming.cpp)). A Windows executable converted with `--frame-red-zone` carries a `.rzframe` section of three 32-bit counts over the executable and those modules: red-zone leaves found, leaves left unframed, and modules without function bounds. Zeros in the last two do not cover code outside every FDE, host libraries, or guest modules loaded from outside the conversion.
