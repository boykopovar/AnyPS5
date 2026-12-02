// https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/CSSPrimitiveValue.cpp
/*
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2012, 2013 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "prx/libSceNKWebKit/include/CSSPrimitiveValueExports.hpp"

extern "C" {

WebCore::CSSMutationError APS5_VABI _ZN7WebCore17CSSPrimitiveValue13setFloatValueENS_11CSSUnitTypeEd(const void*, std::uint8_t, double) {
    return {{WebCore::NoModificationAllowedError, {}}, false};
}

WebCore::CSSMutationError APS5_VABI _ZN7WebCore17CSSPrimitiveValue14setStringValueENS_11CSSUnitTypeERKN3WTF6StringE(const void*, std::uint8_t, const NKWebKit::WtfAbi::String&) {
    return {{WebCore::NoModificationAllowedError, {}}, false};
}

}
