# libSceAgcDriver

## add Functional

- [Direct draw census](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - while a trace or the overlay totals record, each drawn draw counts one `Graphics.DirectCensus.<reason>` amount. The `image` reason is approximate: an image table counts as served when the program uses the bindless heap at all, because the census does not see which descriptors the heap holds for that draw. Whether the draw's color and depth targets are resident is not classified, so `qualifies` can include draws that a direct path would still refuse for their targets. Driver passes that reach no shader draw, such as CB metadata and depth expand passes, are not counted.
