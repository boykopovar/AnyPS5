# libSceAgcDriver

## add Functional

- [Compare ahead on revalidation](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - proving a cached draw or dispatch again compares an image table's textures that the write watch does not cover on the compare helper threads before its lookups, as a build does. A write the CPU makes to such a surface after its compare and before its lookup in the same proof is seen by the next proof instead (`APS5_NO_RERESOLVE_COMPARE_AHEAD=1` compares inside each lookup).
