# libSceAvPlayer

## change [AvPlayer loop warnings]

- [AvPlayer loop warnings](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) are queued when the first audio or video frame of a loop is delivered, following [KytyPS5's playback boundary tracking](https://github.com/KytyPS5/KytyPS5/blob/a6f4e8e7f456b8697d3102823d3f16400c3e121e/src/libs/avPlayer.cpp#L1038-L1043). The console's exact callback timing is unverified. Decode-ahead does not announce a loop while the caller is consuming the previous pass. Disabling looping lets the current pass finish and suppresses prefetched passes. A pass whose warning has already been queued counts as started. This cutoff has not been measured on a console.
