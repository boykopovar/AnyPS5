#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

int AjmWVorbisBuildSetupPacket_nid_no_patch(std::int32_t channels, const std::uint8_t* input, std::size_t inputSize, std::size_t outputCapacity,
                                            std::vector<std::uint8_t>& packet);
