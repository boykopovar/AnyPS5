# libSceNKWebKit

## add Functional

- [Content security policies](../../../core/libs/prx/libSceNKWebKit/src/ContentSecurityPolicy.cpp) (libSceNKWebKit) - a policy remembers its headers, sandbox flags, `upgrade-insecure-requests` and which directives it has, but not the allowed sources, nonces, hashes and addresses for reports: the functions that ask whether a load or a script is allowed still stop by name. From 9.00 on every member of the policy stops: its constructor takes a third argument there and is in no list of exports. Below 6.00 `http:` without a host is not upgraded, upstream does it: the URL parser here calls it invalid. The form depends on the SDK version of the program, our rule and not a measurement: 176 bytes for 3.00 and 4.00, 224 for 5.00, 232 for 6.00 to 8.60. Deleting a policy client through its abstract base class is a guest fault. Not compared with a console module. Closes when: the sources are kept and checked, 9.00 has a constructor and all of it is compared with a console module.
- [WebCore::SecurityPolicy::generateReferrerHeader](../../../core/libs/prx/libSceNKWebKit/src/SecurityPolicy.cpp) (libSceNKWebKit) - not compared with a console module. This 3.20 export follows WebKit's `SecurityPolicy::generateReferrerHeader`, reusing `ProtocolPrefix`, `shouldHideReferrer`, `SecurityPolicyReferrerToOriginString`, `SecurityOrigin::createFromString`, and `SecurityOrigin::canRequest`; unknown `ReferrerPolicy` values above `8` stop via `NotImplementedAt_nid_no_patch`. `SecurityPolicy::allowAccessTo(const UserContentURLPattern&)` stays a stub because `WebCore::UserContentURLPattern` has no modeled guest ABI (`parse` and `matches` are stubs). Closes when: compared with a console module.

## remove | `_ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE` | `9GF0V3-pKSg` |

## remove | `_ZN7WebCore21ContentSecurityPolicyD1Ev` | `M3zkWIxtrOQ` |

## remove | `_ZN7WebCore21ContentSecurityPolicyD2Ev` | `toINCwQIbPc` |

## remove | `_ZN7WebCore27ContentSecurityPolicyClientC2ERKS0_` | `mDeup2ozJz4` |

## remove | `_ZN7WebCore27ContentSecurityPolicyClientC2Ev` | `dQ3p09wGMvQ` |

## remove | `_ZN7WebCore27ContentSecurityPolicyClientD0Ev` | `UoaDfV72Frw` |

## remove | `_ZN7WebCore27ContentSecurityPolicyClientD1Ev` | `cMEdJ1S+9Pk` |

## remove | `_ZNK7WebCore21ContentSecurityPolicy15responseHeadersEv` | `g0McDMiyiN8` |

## remove | `_ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv` | `qvPRZI8SUG4` |

## remove | `_ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERN3WTF3URLENS0_19InsecureRequestTypeE` | `FLT8j7VcOko` |

## remove | `_ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERNS_15ResourceRequestENS0_19InsecureRequestTypeE` | `f+J50jd6woI` |
