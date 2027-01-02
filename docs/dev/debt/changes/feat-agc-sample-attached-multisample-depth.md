# libSceAgcDriver

## change [Native MSAA depth attachment feedback]

- [Native MSAA depth attachment feedback](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - a draw that samples the native multisampled depth target it attaches reads the attached image when it writes neither depth nor stencil. The render pass of such draws does not store the depth attachment, so a draw that writes the target begins another one. A draw that writes the target it samples, also through the `force_depth_write` render override, throws before pipeline creation, as does every such draw on a device without graphics pipeline libraries; what the console returns there is not measured. A draw whose samples the driver puts in the guest's order throws as well: its pass holds the image in the host's order, but the fetch passes the guest's sample index. The check compares the held native image views and their device and attachment identity; single-sample depth behavior is retained.
