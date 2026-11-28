#pragma once

namespace IcuDataMemoryOwnership {

struct TrustedRecord {
    const void* pHeader;
    void* mapAddr;
    void* map;
};

bool IsQuarantined(void* pointer);
void Register(void* pointer, const void* pHeader, void* mapAddr, void* map);
bool TryTakeAndQuarantine(void* pointer, TrustedRecord& out, void*& evictedToFree);

}
