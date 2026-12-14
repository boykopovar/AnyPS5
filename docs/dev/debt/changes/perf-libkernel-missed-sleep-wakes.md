# libkernel

## change batch completion action or writes a label from the CPU, or VideoOut completes a flip

- [Short sleeps ended by GPU and flip completions](../../../core/libs/prx/libkernel/Time/SleepWake.cpp) (libkernel) - a `sceKernelUsleep`, `usleep`, `nanosleep` or `sceKernelNanosleep` of 1 ms or less returns before the requested time, which FreeBSD and the console do not do: it ends once the AGC driver reports a completed GPU batch or batch completion action or writes a label from the CPU, or VideoOut completes a flip, so a title that polls a GPU label or the flip status between sleeps does not sleep the rest. One of these since the end of the thread's previous sleep in the run, or since its last AGC submit, ends the next sleep at once, so one that arrives between the poll and the sleep is not missed. A title that paces frames with such a sleep can wake up to 1 ms early. A thread returns early at most 8 times in a run of sleeps; the run restarts when the thread submits AGC work or did not sleep the requested time since its last sleep, so a loop that counts sleeps to time out still sleeps all but 8 in full. `APS5_NO_SLEEP_WAKE=1` keeps every sleep in full

## remove batch completion action, or VideoOut completes a flip
