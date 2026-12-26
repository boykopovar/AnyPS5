# libSceGnmDriver

## change [Submission pacing]

- [Submission pacing](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - queued work can trail the title and read reused command buffer memory or rebuilt descriptor tables, as seen in CUSA04865. The opt-in `APS5_GNM_SUBMIT_WAIT_IDLE=1` waits up to five seconds for earlier work, including across `sceGnmSubmitDone`. A compute queue parked on a title label can yield the pacing wait. A graphics queue can also yield on a confirmed unsatisfied 32-bit title label once the other queues and draw pipeline are idle or parked. With `APS5_GNM_ORDER_COMPUTE_GRAPHICS=1` the graphics queue keeps the stricter pacing rule. Other waits can still delay a submit until the timeout. The synthetic GNM test covers reuse of submitted command words. Descriptor reuse in a title remains unverified.
