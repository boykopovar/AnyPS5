# libSceAgcDriver

## add Functional

- [Partial depth storage writes after HTILE replacement](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - A later partial store through a newer owner can be lost when a retired depth surface sharing the replaced HTILE is rebound. Restoring a saved clear while preserving later stores requires per-texel write coverage, including writes that store the owner's existing value. The `agc_driver_depth_surface_from_storage` reproduction binds two surfaces that share HTILE, consumes the replacement clear on one, and writes a row through a newer D32S8 owner before rebinding the other. The rebind produced 2,048 passing pixels instead of 2,031 on main `130043164aa` and with saved-clear restoration. [Reproduction details](https://github.com/boykopovar/AnyPS5/pull/28938#discussion_r4810645004)
