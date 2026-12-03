# libkernel

## change [direct memory]

- On Linux, [direct memory](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) lives in one sparse memfd at file offset = physical address, so the [GPU imports](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) can share one udmabuf buffer object per 64 MiB of it. Released direct memory is not punched out of the file, because a live import of its chunk pins the pages and the GPU would keep reading the old ones: its pages stay committed (the process keeps the high-water mark of the direct memory it used) and are zeroed when the range is allocated again. They are zeroed through one view of the whole file that stays mapped, so a range reused every frame does not fault again: reused pages stay counted in RSS, twice while the guest also maps them, and their page tables, up to about 27 MiB for all 13.5 GiB, stay allocated.
