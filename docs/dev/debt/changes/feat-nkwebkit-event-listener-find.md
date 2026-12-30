# libSceNKWebKit

## add Functional

- [EventListenerMap::find](../../../core/libs/prx/libSceNKWebKit/src/EventListenerMap.cpp) (libSceNKWebKit) - the const lookup returns a borrowed pointer from a caller-supplied map. The SDK selects [pointer entries](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/EventListenerMap.h#L62-L75) before 9.00 and for an unspecified version. From 9.00 the call stops by name. [WebKit 616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/dom/EventListenerMap.h#L66-L77) exports the non-const overload and embeds the vector in each entry. No console comparison or title call. Closes when: verified against console modules.
