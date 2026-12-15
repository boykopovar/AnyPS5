# libSceAudioOut

## change [sceAudioOut2ContextPush](

- [sceAudioOut2ContextPush](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - a blocking Push waits for room before it queues its grain and again after, so it returns once fewer grains than the queue depth wait to be played (each wait ends after at most 200 ms, so on a queue that never drains a blocking Push returns after up to 400 ms). Inferred from PPSA02530, whose sound engine pushes one grain per call from a feeder thread and wakes its renderer after each push: while Push returned as soon as the grain was queued, the renderer found the queue full and slept until the next rendered frame. When the console's blocking Push returns is unmeasured. A push that is waiting when another thread destroys its context stops waiting and returns 0x80260503, the code of a handle that is not live; what the console does with such a push is unknown.

## change [AudioOut2 context handles]

- [AudioOut2 context handles](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) are the context's host address, checked against the set of live contexts. A call keeps the context it found alive until it returns; `sceAudioOut2ContextDestroy` on another thread closes its devices and releases its ports at once, and a `Push` or `Advance` that takes the context lock after that returns 0x80260503. A destroyed handle becomes valid again if a later `sceAudioOut2ContextCreate` gets the same allocation. What the console returns for a reused or concurrently destroyed handle is unknown.

## change [sceAudioOut2ContextAdvance and sceAudioOut2ContextPush](

- [sceAudioOut2ContextAdvance and sceAudioOut2ContextPush](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - console buffer ownership, read timing, backlog limit and empty-queue errors are unverified. With an SDL device, Advance completes a grain from each port's PCM and gain: a buffer given by a set plays the copy taken at that set (PPSA02433, Wwise, clears its mix buffers after setting them and before Advance); a repeated buffer is read at Advance (PPSA26358 rewrites one 12-channel buffer in place on a producer thread and pushes on another). Push consumes completed grains in order; a blocking Push waits for Advance, a nonblocking one without a completed grain throws (runtime restriction). In 39 local titles, 66 direct Push calls pass blocking 0 (19), 1 (43), not constant (4). Unconsumed grains stay queued, so memory grows with the backlog. Without an SDL device the wall-clock path remains
