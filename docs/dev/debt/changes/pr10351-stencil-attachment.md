# libSceAgcDriver

## add Functional

- [Stencil operation-value attachment fallback](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp): console behavior is unmeasured. Used without native stencil export for a replay-unsafe `REPLACE_OP` value, and on every device for an exported add or subtract operand. It requires independentBlend, unused color location 7, a single-sample depth/stencil target, one layer, late unordered tests, ALWAYS, KEEP on failure and the same full-byte pass operation on both faces; mesh/tessellation, face/channel splits, partial masks and non-COPY color ROPs throw. For a replacement the attachment starts as a copy of the stencil, rect lists throw, and the result is copied back. An operand starts at 0, and a compute step adds it to or subtracts it from the whole stencil plane after the pass. One attachment byte cannot hold two fragments of a pixel, so an operand draw must be a direct draw of one triangle or rectangle with one instance; others throw.
