#pragma once

namespace IcuDataMemoryOwnership {

void Register(void* pointer, const void* pHeader, void* mapAddr, void* map);
bool TryClose(void* pointer);
bool IsRegistered(void* pointer);

}
