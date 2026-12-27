# libSceNKWebKit

## add Functional

- [Image types by WebKit version](../../../core/libs/prx/libSceNKWebKit/src/Mime.cpp) (libSceNKWebKit) - not compared with a console module. `isSupportedImageMIMEType` takes other names of the image types, such as `image/jpg`, below 6.00 and from 9.00 on; [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/MIMETypeRegistry.cpp#L705-L710) refuses them for CURL ports. `canShowMIMEType` then answers false without asking the media player, whose list of types is unknown. `image/webp` counts from 5.00 on, when Sony's build options switch it on. Closes when: compared with console modules of the three WebKit versions.
