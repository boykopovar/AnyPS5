#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstdint>

namespace NKWebKit::Dom {

enum class Validity : std::uint8_t { Unchecked, Valid, Invalid };

bool CanBeDisabled(const Element& element);
bool IsDisabled(const Element& element);
bool IsReadWrite(const Element& element);
bool IsRequired(const Element& element);
bool IsOptional(const Element& element);
bool IsChecked(const Element& element);
bool IsIndeterminate(const Element& element);
bool IsDefault(const Element& element);
bool IsInRange(const Element& element);
bool ShowsPlaceholder(const Element& element);
Validity ValidityOf(const Element& element);

}
