# libSceNKWebKit

## add Functional

- [Input event makers](../../../core/libs/prx/libSceNKWebKit/src/InputEvents.cpp) (libSceNKWebKit) - not compared with a console module. The event forms are those of the WebKit sources for 3.00 and later on [Sony's page](https://www.playstation.com/en-us/oss/ps5/webkit/) (the package for 2.30 does not hold that source; 12.00 and later were not read): `WKKeyboardEventMake` takes and stores `key` and `code` for programs built for 7.00 or later and for programs without a version (64 bytes), and leaves them out for older ones (48 bytes); the mouse and wheel events are the same in all of them. Padding bytes keep their old content, as in the compiled source. Sony's 7.00 to 8.60 source empties `key` and `code` for some titles (`DISABLE_KEYBOARD_EVENT_KEY_AND_CODE`), which is not modelled. The functions that take the events, such as `WKPageHandleKeyboardEvent`, still throw. Closes when: compared with a console module.
- [Page context menu client](../../../core/libs/prx/libSceNKWebKit/src/PageContextMenu.cpp) (libSceNKWebKit) - `WKPageSetPageContextMenuClient` does nothing, because the WebKit sources for 3.00 to 9.00 and 11.x on [Sony's page](https://www.playstation.com/en-us/oss/ps5/webkit/) are built with `ENABLE_CONTEXT_MENUS` off ([OptionsPlayStation.cmake L257](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/cmake/OptionsPlayStation.cmake#L257)); no console module was checked. A suspended page throws for programs built for 6.00 or later, where [WKPage.cpp L977-L979](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/UIProcess/API/C/WKPage.cpp#L977-L979) crashes; no page of this port can be suspended. Closes when: compared with a console module.
- [User agent of a page](../../../core/libs/prx/libSceNKWebKit/src/PageUserAgent.cpp) (libSceNKWebKit) - `WKPageCopyUserAgent` and `WKPageCopyStandardUserAgentWithApplicationName` answer from the page's custom user agent and application name and from `WebCore::standardUserAgent`, whose entry names what is not measured. A null application name throws, where WebKit reads address 0. Closes when: compared with a console module.

## remove `WKSecurityOriginCreateFromString` | `SfMLraLeAvo`

## remove `WKKeyboardEventMake` | `UJXHm7AkPK8`

## remove `WKMouseEventMake` | `4LPi8JtvxYQ`

## remove `WKPageCopyUserAgent` | `Koswc4Sp+N4`

## remove `WKPageCopyStandardUserAgentWithApplicationName` | `5ZB8LnSchsU`

## remove `WKPageSetPageContextMenuClient` | `LddfS0Uiwr0`
