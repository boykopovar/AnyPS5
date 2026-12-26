# libSceAgcDriver

## add Functional

- [GPU stores during a join](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - on Windows a join is a new host-pointer import over pages that older imports still serve, and the import writes byte 0 of each page back, so a GPU store that lands in between is lost (RTX 5070, driver 621.47: 4.6 lost pages per 100 joins in `agc_driver_join_under_gpu_fill` without a wait). A join waits for recorded work that writes into its run only when the calling thread holds the GPU lock and is not in a completion: in `HostImportJoinedFor` and in the join pass of `UploadFinish`. The sparse heap join in `UploadFinish`'s region loop, joins on other threads and imports that are not joins are made at once. Closes when: every import over pages that recorded work writes waits for that work, or guest memory is exportable Vulkan memory.
