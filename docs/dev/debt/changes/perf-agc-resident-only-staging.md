# libSceAgcDriver

## add Functional

- [Resident-only staging on discrete GPUs](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - on a discrete GPU a written element above the written staging window that no dispatch sweeps is bound in place until its range is used 8 times in a 10 s window, then only through one resident range of up to 64 MiB (`APS5_RESIDENT_WRITTEN_MAX_KIB`), never a per-build shadow. The bound and the rule come from one title on one NVIDIA Linux system (PPSA01284); AMD, Intel and Windows are not measured. Nothing measures whether an element is faster staged, so one whose guest memory changes before every use pays a whole copy-in per use. Above 16 MiB a range has no compare shadow, so its copy-in is skipped only under the write watch. The buffers are outside the live-shadow limit; each use's copy-back snapshot is inside it. A refused promotion or snapshot binds the element in place until the next 10 s window.
