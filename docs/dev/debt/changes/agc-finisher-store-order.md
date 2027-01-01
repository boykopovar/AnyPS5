# libSceAgcDriver

## add Opt-in draw paths

- [Stores beside the draw finisher](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/DrawPipeline.cpp) (`APS5_DRAW_PIPELINE`) - opt-in. A store the queue 0 worker makes under the GPU lock while the draw finisher holds an earlier draw cannot wait for it: it prints `[finisher] a store ... under the GPU lock` once and stays unordered against that draw. COPY_DATA, DMA_DATA, packets that let the title see progress and stores outside the lock drain the finisher first; in Demon's Souls gameplay the stores under the lock were write-backs of earlier GPU work. A title's CPU write that no packet orders against the draw is also seen by the finisher, where a read at the packet would not see it. Closes when: the finisher reads its draw's memory at the packet, which orders both the stores under the lock and the CPU writes.
