# relinker

## change function bounds come from the executable's

- In `--frame-red-zone`, function bounds come from the executable's `.eh_frame` FDEs: each function is decoded from its FDE start to its FDE end, or to int3 padding or a relative jump table before it, and the relinker stops with an error when the executable has none. Code outside every FDE is framed only where the [function search](../../../core/relinker/codegen/src/x86/UnlistedFunctions.cpp) finds a whole function; a function whose FDE holds a jump table is not framed ([framer](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)).

## add Functional

- In `--frame-red-zone`, bytes inside an FDE that do not decode and are not a relative jump table the relinker finds stop the conversion with "Cannot decode instruction" ([framer](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)). Branch targets come from the whole executable segment: inside the FDEs, less their jump tables, by linear decoding from each start; elsewhere by linear decoding that resumes past bytes that do not decode, and from every offset of each gap that holds a jump table (in an SCE image, one before the SCE code end) or where that linear decoding skipped bytes. Gap code next to data that all decodes, such as zero padding of odd length followed by more code in the same gap, is decoded only linearly and can be read misaligned, hiding a branch. Decoding every offset costs about 0.04 µs per byte on one Windows x86-64 machine, 1.6 s for 40 MiB of random bytes; an SCE image pays it for the read-only data after its last FDE once a byte there does not decode.
