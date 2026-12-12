# shader

## add Functional

- In a pointer-keyed [image table](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp), a bit field as the high word paired with a record-read low word stays refused. At run time a dispatch that selects an uncaptured non-null pointer faults "outside the snapshot" unless a table fault takes precedence. A null pointer follows the existing lookup: a matching captured entry is used; otherwise `TableOutsideCode` gives an `unmapped` fault, with a table fault taking precedence. A real record pointer derived by a shift and a mask is no longer refused at compile time: the walk skips an edge whose low word is a bit field of any word, `(x >> s) & m` or `(x & m) >> s` with constant `s` from 1 to 31 and constant `m`, together with its high word. The skipped edge contributes no capture candidate; the caller still needs the other edges' record reads, so the change can replace a compile-time refusal only when otherwise valid record candidates remain.
