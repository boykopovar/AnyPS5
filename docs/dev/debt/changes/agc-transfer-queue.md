# libSceAgcDriver

## add Functional

- [Transfer queue](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - Windows only, off unless `APS5_TRANSFER_QUEUE` is set; not measured on AMD or Intel GPUs. Only draw input mirrors and flush-hook shadow publishes use the transfer queue; storage uploads, staging copies, storage image write-backs (they would need concurrent images) and label or GPU-reader publishes stay on the main queue. A mirror's batch waits for it at the vertex input and transfer stages only. A later batch waits for a copy-back only when its noted reads or writes overlap the range or it keeps the slab, so the ordering relies on read tracking. Mirrors stay on the main queue while a copy-back runs, and so do copies without an alias (sparse imports, or every transfer queue taken). The copies have no GPU timing range.
