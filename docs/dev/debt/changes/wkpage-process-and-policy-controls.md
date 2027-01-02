# libSceNKWebKit

## add Functional

- [WKPage process and policy controls](../../../core/libs/prx/libSceNKWebKit/src/PageProcessControls.cpp) (libSceNKWebKit) - no web process runs: `WKPageGetProcessIdentifier` returns an identifier made up from 1000 for a process that has started. `WKPageListenForLayoutMilestones`, `WKPageSetMockCameraOrientation` and `WKPageUpdateWebsitePolicies` only record their value. Pages share processes as upstream: one per page, the related page's, or one for all with `WKContextSetUsesSingleWebProcess`. `WKPageTerminate` drops the queued steps of every page of the process, resets their load state and calls `webProcessDidTerminate`, following `WebProcessProxy::requestTermination`; pages are told in the order they were added, where upstream's hash map has no fixed order. A closed page still ends the process it was in, as upstream. Not compared with a console module. Closes when: compared with a console module.

## remove ad80l3NdwB0

## remove llISO4CgRb8

## remove nyocBnafYt8

## remove VHxoAYeD2q4

## remove x5CgqP9ManE

## remove ky0keBcpiTk
