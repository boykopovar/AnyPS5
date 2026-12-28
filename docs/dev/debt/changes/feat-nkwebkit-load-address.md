# libSceNKWebKit

## remove | `WKPageLoadFileWithUserData` |

## add Functional

- [File loads](../../../core/libs/prx/libSceNKWebKit/src/LocalFile.cpp) (libSceNKWebKit) - only files that upstream takes for `text/html` or `text/plain` by their name are shown. Every other type throws once the program lets it through, and so do `WKFramePolicyListenerDownload` and going back to the page of a file. A `..` next to an encoded slash or backslash (`..%2F`, `..%5C`) throws: upstream lets the first leave the resource directory, and our path mapping reads a backslash as a slash, which the console does not. As upstream, a file outside the directories that the program has named gets no callback at all and its address stays pending. A file is read whole in one step, so nothing can stop a load halfway through a file. Not compared with a console module. Closes when: compared with a console module.
