#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

bool DataMissingOrOk(std::int32_t status) {
    return status <= 0 || status == 2 || status == 4;
}

}

int main() {
    std::int32_t status = 0;

    udtitvfmt_close_nid_postfix(nullptr);
    udtitvfmt_closeResult_nid_postfix(nullptr);
    const char16_t skel[] = u"yMMMd";
    if (auto* dif = udtitvfmt_open_nid_postfix("en_US", skel, 5, nullptr, 0, &status)) {
        auto* diRes = udtitvfmt_openResult_nid_postfix(&status);
        Require(status <= 0 && diRes != nullptr);
        udtitvfmt_formatToResult_nid_postfix(dif, 1700000000000.0, 1700086400000.0, diRes, &status);
        if (const auto* diVal = udtitvfmt_resultAsValue_nid_postfix(diRes, &status)) {
            std::int32_t diLen = 0;
            const char16_t* diStr = ufmtval_getString_nid_postfix(diVal, &diLen, &status);
            Require(status <= 0 && diStr != nullptr && diLen > 0);
        }
        udtitvfmt_closeResult_nid_postfix(diRes);
        udtitvfmt_close_nid_postfix(dif);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    ulistfmt_close_nid_postfix(nullptr);
    ulistfmt_closeResult_nid_postfix(nullptr);
    if (auto* lf = ulistfmt_openForType_nid_postfix("en_US", 0, 0, &status)) {
        const char16_t* items[] = {u"A", u"B"};
        const std::int32_t lens[] = {1, 1};
        char16_t lfBuf[64]{};
        const auto lfLen = ulistfmt_format_nid_postfix(lf, items, lens, 2, lfBuf, 64, &status);
        Require(DataMissingOrOk(status));
        if (status <= 0) Require(lfLen > 0);
        ulistfmt_close_nid_postfix(lf);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    udatpg_close_nid_postfix(nullptr);
    if (auto* dtpg = udatpg_open_nid_postfix("en_US", &status)) {
        char16_t pat[64]{};
        const auto patLen = udatpg_getBestPattern_nid_postfix(dtpg, skel, 5, pat, 64, &status);
        Require(DataMissingOrOk(status));
        if (status <= 0) Require(patLen > 0);
        udatpg_close_nid_postfix(dtpg);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    unumsys_close_nid_postfix(nullptr);
    if (auto* ns = unumsys_open_nid_postfix("en_US", &status)) {
        Require(unumsys_getName_nid_postfix(ns) != nullptr);
        unumsys_close_nid_postfix(ns);
    } else {
        Require(DataMissingOrOk(status));
    }
    status = 0;
    if (auto* nsEnum = unumsys_openAvailableNames_nid_postfix(&status)) {
        Require(uenum_count_nid_postfix(nsEnum, &status) >= 0);
        uenum_close_nid_postfix(nsEnum);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    uplrules_close_nid_postfix(nullptr);
    if (auto* pr = uplrules_openForType_nid_postfix("en_US", 0, &status)) {
        if (auto* kwEnum = uplrules_getKeywords_nid_postfix(pr, &status)) {
            uenum_close_nid_postfix(kwEnum);
        }
        uplrules_close_nid_postfix(pr);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    ureldatefmt_close_nid_postfix(nullptr);
    if (auto* rdt = ureldatefmt_open_nid_postfix("en_US", nullptr, 0, 256, &status)) {
        char16_t rdtBuf[64]{};
        ureldatefmt_format_nid_postfix(rdt, -1.0, 4, rdtBuf, 64, &status);
        Require(DataMissingOrOk(status));
        ureldatefmt_close_nid_postfix(rdt);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    uldn_close_nid_postfix(nullptr);
    if (auto* ldn = uldn_openForContext_nid_postfix("en_US", nullptr, 0, &status)) {
        char16_t ldnBuf[64]{};
        uldn_localeDisplayName_nid_postfix(ldn, "fr_FR", ldnBuf, 64, &status);
        Require(DataMissingOrOk(status));
        uldn_close_nid_postfix(ldn);
    } else {
        Require(DataMissingOrOk(status));
    }

    status = 0;
    ures_close(nullptr);
    if (auto* rb = ures_open(nullptr, "en_US", &status)) {
        Require(ures_getSize_nid_postfix(rb) >= 0);
        ures_close(rb);
    } else {
        Require(DataMissingOrOk(status));
    }

    return 0;
}
