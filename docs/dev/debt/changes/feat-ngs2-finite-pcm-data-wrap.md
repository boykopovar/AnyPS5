# libSceNgs2.native

## change [NGS2 looped PCM blocks past their data]

- [NGS2 looped PCM blocks past their data](../../../core/libs/prx/libSceNgs2.native/src/Render.cpp) (libSceNgs2.native) - After a last block stalls at data end in firmware, what happens next is unknown. Callbacks at data wraps and byte counts for a partial pass are unverified. For PCM with more samples than data, the data cursor wraps alone at data end. Both cursors restart at sample end. Each restart consumes a repeat, per @BunnyFl's [13.42 disassembly and emulation](https://github.com/boykopovar/AnyPS5/issues/15090#issuecomment-6610770093). No console test. We require whole frames and zero skip. Endless loops need a later nonempty block or an earlier endless block (PPSA14408). Finite loops also need a fully backed successor in the list and a repeat count divisible by the data passes per sample window, rounded up. Other short finite loops still throw, including on PS4. We queue no callback on data-only wraps.
