#include "prx/libSceIcu/Normalizer2ImplNorm16.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU norm16 check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireRejected(TCall call, std::source_location location = std::source_location::current()) {
    errno = 77;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 77, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

struct Data {
    const void* vtable = nullptr;
    std::uint16_t limits[12] = {0xc0, 0x300, 0x300, 0x100, 0x200, 0x300, 0x320, 0x340, 0x360, 0x400, 0x50, 0xfb00};
    const void* normTrie = nullptr;
    const std::uint16_t* maybeYesCompositions = nullptr;
    const std::uint16_t* extraData = nullptr;
};

std::uint16_t extra[0x200];
Data data;

const Icu::Normalizer2Impl* Impl() {
    return reinterpret_cast<const Icu::Normalizer2Impl*>(&data);
}

void Ranges() {
    Require(!_ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(Impl(), 0x2ff) && _ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(Impl(), 0x300));
    Require(_ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(Impl(), 0xfaff) && !_ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(Impl(), 0xfb00));
    Require(!_ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(Impl(), 0xfaff) && _ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(Impl(), 0xfb00));
    Require(_ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(Impl(), 0xfe00) && !_ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(Impl(), 0xfe02));
    Require(!_ZNK6icu_6815Normalizer2Impl18isMaybeOrNonZeroCCEt_nid_postfix(Impl(), 0xfaff) && _ZNK6icu_6815Normalizer2Impl18isMaybeOrNonZeroCCEt_nid_postfix(Impl(), 0xfe02));
    Require(_ZNK6icu_6815Normalizer2Impl11isHangulLVTEt_nid_postfix(Impl(), 0x201) && !_ZNK6icu_6815Normalizer2Impl11isHangulLVTEt_nid_postfix(Impl(), 0x200));
    Require(_ZNK6icu_6815Normalizer2Impl18isCompYesAndZeroCCEt_nid_postfix(Impl(), 0x2ff) && !_ZNK6icu_6815Normalizer2Impl18isCompYesAndZeroCCEt_nid_postfix(Impl(), 0x300));
    Require(!_ZNK6icu_6815Normalizer2Impl21isDecompNoAlgorithmicEt_nid_postfix(Impl(), 0x3ff) && _ZNK6icu_6815Normalizer2Impl21isDecompNoAlgorithmicEt_nid_postfix(Impl(), 0x400));
}

void Mappings() {
    extra[0x202 >> 1] = 0xe602;
    extra[0x204 >> 1] = 0x01ff;
    extra[0x206 >> 1] = 0x0200;
    Require(_ZNK6icu_6815Normalizer2Impl10getMappingEt_nid_postfix(Impl(), 0x203) == extra + 0x101);
    Require(_ZNK6icu_6815Normalizer2Impl30getTrailCCFromCompYesAndZeroCCEt_nid_postfix(Impl(), 0x100) == 0);
    Require(_ZNK6icu_6815Normalizer2Impl30getTrailCCFromCompYesAndZeroCCEt_nid_postfix(Impl(), 0x202) == 0xe6);
    Require(_ZNK6icu_6815Normalizer2Impl19getAlgorithmicDeltaEt_nid_postfix(Impl(), 0x400) == 0x80 - 0x50);
    Require(_ZNK6icu_6815Normalizer2Impl19getAlgorithmicDeltaEt_nid_postfix(Impl(), 0x8) == 1 - 0x50);
}

void Boundaries() {
    Require(_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x2ff, 0xfe02));
    Require(!_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x300, 0xfe02));
    Require(_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x300, 0x33f) && !_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x300, 0x340));
    Require(_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x300, 0x400) && !_ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(Impl(), 0x300, 0xfb00));
    Require(_ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 1));
    Require(_ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 0x402) && !_ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 0x404));
    Require(_ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 0x204) && !_ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 0x206));
    Require(!_ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(Impl(), 0x204, 0) && _ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(Impl(), 0x207, 0));
    Require(_ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(Impl(), 0x205, 1) && !_ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(Impl(), 0x207, 1));
}

void Unreadable() {
    RequireRejected([] { _ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(Unmapped<Icu::Normalizer2Impl>(), 0); });
    data.extraData = Unmapped<std::uint16_t>();
    RequireRejected([] { _ZNK6icu_6815Normalizer2Impl30getTrailCCFromCompYesAndZeroCCEt_nid_postfix(Impl(), 0x202); });
    RequireRejected([] { _ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(Impl(), 0x202); });
}

}

int main() {
    data.extraData = extra;
    Ranges();
    Mappings();
    Boundaries();
    Unreadable();
}
