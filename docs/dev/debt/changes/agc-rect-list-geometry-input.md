# libSceAgcDriver

## add Functional

- [Rect lists through geometry programs](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - user-config primitive type 7 with a geometry program decodes as three input vertices per input primitive, like a triangle list, because the front end expands each rect into one three-vertex triangle before the geometry stage; PPSA38500 draws twenty-one such pipelines and its compiled programs read exactly three input-vertex slots from the exported shared memory, and the console renders those draws correctly. The PS5 GPU has no hardware geometry stage, so whether the drivers NGG path feeds any other vertex count for a rect list is inferred from the title program shape and console rendering, not measured on console hardware. Quad strips (type 17) with a geometry program still throw.
