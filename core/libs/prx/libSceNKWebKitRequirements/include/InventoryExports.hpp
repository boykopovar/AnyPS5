#pragma once

#include "SceTypes.hpp"

#include <cstdint>

namespace NKWebKit {

struct WpePasteboardString {
    char* data;
    std::uint64_t length;
};

static_assert(sizeof(WpePasteboardString) == 16);

struct WpePasteboardStringVector {
    WpePasteboardString* strings;
    std::uint64_t length;
};

static_assert(sizeof(WpePasteboardStringVector) == 16);

struct WpePasteboardStringPair {
    WpePasteboardString type;
    WpePasteboardString string;
};

static_assert(sizeof(WpePasteboardStringPair) == 32);

struct WpePasteboardStringMap {
    WpePasteboardStringPair* pairs;
    std::uint64_t length;
};

static_assert(sizeof(WpePasteboardStringMap) == 16);

struct WpePasteboard;

struct WpePasteboardInterface {
    void* (APS5_VABI* initialize)(WpePasteboard*);
    void (APS5_VABI* getTypes)(void*, WpePasteboardStringVector*);
    void (APS5_VABI* getString)(void*, const char*, WpePasteboardString*);
    void (APS5_VABI* write)(void*, WpePasteboardStringMap*);
    void (APS5_VABI* reserved0)();
    void (APS5_VABI* reserved1)();
    void (APS5_VABI* reserved2)();
    void (APS5_VABI* reserved3)();
};

static_assert(sizeof(WpePasteboardInterface) == 64);

struct WpePasteboard {
    WpePasteboardInterface* interface;
    void* interfaceData;
};

static_assert(sizeof(WpePasteboard) == 16);

} // namespace NKWebKit

extern "C" {

int APS5_VABI libSceNKWebKitRequirementsUnknown__plus__plus_QInfMOBN0_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown__plus_oA7tlz2Aiw_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_1MRhOnElUw4_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_1T7K_minus_PY5paE_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_3yG30EKj_minus_64_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_4dTqu8uWd6Q_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_6_minus_rd4IXD0mM_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_68aoiQnJutE_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_8u1QXzSpyno_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_JwB900c8Nyo_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_KCP1Db_minus_mniM_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_NCGIxzXT_minus_KA_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_TAGTeghnmJs_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_TNO_minus_EUJZf3c_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_Wz6vEl9ATDQ_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_YpZ1fAOlVoo_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_ZSkWe_minus_fNsuY_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_cgNin5rMqA8_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_cq16C8ickjY_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_hjlKZNuv_plus_v8_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_o6hmqtmcw10_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_o7ktMsqiCBU_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_rW6yS0aJbjQ_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_rgWcud6b43M_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_soW4BQ5l3Os_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_tc5h_plus_wVQWZI_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_tu7_plus_XEdsUA8_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_u4SbDPju5eo_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_uXf4oddEz5E_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_uiTgPO1VRaA_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_x2xMh95HEb4_nid_no_patch();
int APS5_VABI libSceNKWebKitRequirementsUnknown_z5L7zirdMWM_nid_no_patch();

int APS5_VABI wpe_loader_get_loaded_implementation_library_name();
int APS5_VABI wpe_loader_init();
NKWebKit::WpePasteboard* APS5_VABI wpe_pasteboard_get_singleton();
void APS5_VABI wpe_pasteboard_get_string(NKWebKit::WpePasteboard* pasteboard, const char* type, NKWebKit::WpePasteboardString* outString);
void APS5_VABI wpe_pasteboard_get_types(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringVector* outTypes);
void APS5_VABI wpe_pasteboard_string_free(NKWebKit::WpePasteboardString* string);
void APS5_VABI wpe_pasteboard_string_initialize(NKWebKit::WpePasteboardString* string, const char* contents, std::uint64_t length);
void APS5_VABI wpe_pasteboard_string_vector_free(NKWebKit::WpePasteboardStringVector* vector);
void APS5_VABI wpe_pasteboard_write(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringMap* map);
}
