# libSceAvPlayer

## add Functional

- How a console handles [prefetched loop audio during fast-forward](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) is unmeasured. When a title polls video at forward trick speed, the host drops audio through the current playback time but keeps audio queued for later passes.
