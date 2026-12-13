# libSceAgcDriver

## add Functional

- [Transfer queue](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - Windows only, off unless `APS5_TRANSFER_QUEUE` is set: only draw input mirror uploads move to the transfer queue; storage uploads, staging copies, write-backs and shadow publishes stay on the main queue. The copy reads and writes through buffers aliasing the memory of the host snapshot and the mirror, so no queue family ownership transfer is recorded; the batch that recorded the copy waits for it at the vertex input and transfer stages only, so a later reader of a mirror in another stage of the same batch is not ordered after it (mirrors are bound only as vertex and index buffers and copied from). The copy has no GPU timing range (`[gputime]` no longer lists it). A device whose transfer-only family has every queue taken by the settle and sparse queues keeps the copies on the main queue. Not measured on AMD or Intel GPUs.
