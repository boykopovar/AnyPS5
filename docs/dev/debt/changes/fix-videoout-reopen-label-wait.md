# libSceVideoOut

## change reopening a closed port waits for all submitted GPU work

- [sceVideoOutOpen](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - reopening a closed port can skip an unfinished submission containing only a black or blank flip for a different port or a memory wait outside the old configuration's buffer labels. It still waits for other unfinished submissions and drains recorded Vulkan work before replacing the old configuration. A mixed submission blocked on a title action after reopen can still stall the call. Closes when: reopening waits only for work that can access the previous configuration.
