#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfTextBreakIterator.hpp"

extern "C" {

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_(NKWebKit::WtfAbi::GraphemeClusterIterator* self, NKWebKit::WtfAbi::GraphemeClusterIterator* other);
void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_(NKWebKit::WtfAbi::GraphemeClusterIterator* self, NKWebKit::WtfAbi::GraphemeClusterIterator* other);
void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev(NKWebKit::WtfAbi::GraphemeClusterIterator* self);
void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorD2Ev(NKWebKit::WtfAbi::GraphemeClusterIterator* self);
NKWebKit::WtfAbi::GraphemeClusterIterator* APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorppEv(NKWebKit::WtfAbi::GraphemeClusterIterator* self);
NKWebKit::WtfAbi::StringView APS5_VABI _ZNK3WTF10StringView16GraphemeClusters8IteratordeEv(const NKWebKit::WtfAbi::GraphemeClusterIterator* self);
bool APS5_VABI _ZNK3WTF10StringView16GraphemeClusters8IteratoreqERKS2_(const NKWebKit::WtfAbi::GraphemeClusterIterator* self, const NKWebKit::WtfAbi::GraphemeClusterIterator* other);
bool APS5_VABI _ZN3WTF15isWordTextBreakEP14UBreakIterator(UBreakIterator* iterator);
UBreakIterator* APS5_VABI _ZN3WTF17wordBreakIteratorENS_10StringViewE(NKWebKit::WtfAbi::StringView string);
UBreakIterator* APS5_VABI _ZN3WTF21sentenceBreakIteratorENS_10StringViewE(NKWebKit::WtfAbi::StringView string);
NKWebKit::WtfAbi::TextBreakIteratorCache* APS5_VABI _ZN3WTF22TextBreakIteratorCache9singletonEv();
void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(NKWebKit::WtfAbi::NonSharedCharacterBreakIterator* self, NKWebKit::WtfAbi::StringView string);
void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorC2ENS_10StringViewE(NKWebKit::WtfAbi::NonSharedCharacterBreakIterator* self, NKWebKit::WtfAbi::StringView string);
void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(NKWebKit::WtfAbi::NonSharedCharacterBreakIterator* self);
void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorD2Ev(NKWebKit::WtfAbi::NonSharedCharacterBreakIterator* self);

}
