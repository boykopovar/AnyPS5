// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Path.h
/*
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Rob Buis <buis@kde.org>
 * Copyright (C) 2007-2008 Torch Mobile, Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfGrowableVector.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

struct CairoContext;

namespace NKWebKit::WebCoreAbi {

enum class PathElementType : std::uint8_t {
    MoveTo,
    LineTo,
    QuadCurveTo,
    CurveTo,
    CloseSubpath,
};

struct PathElement {
    WebCore::FloatPoint points[3];
    PathElementType type;
};

using PathElements = WtfAbi::GrowableVector<PathElement>;

struct Path {
    CairoContext* context{nullptr};
    std::optional<PathElements> elements;
};

template<typename T>
class Optional610 {
public:
    Optional610() {}
    Optional610(const Optional610&) = delete;
    Optional610& operator=(const Optional610&) = delete;
    ~Optional610() { reset(); }

    explicit operator bool() const { return m_isEngaged; }
    T& operator*() { return m_value; }
    const T& operator*() const { return m_value; }
    T* operator->() { return &m_value; }
    const T* operator->() const { return &m_value; }

    T& emplace() {
        reset();
        std::construct_at(&m_value);
        m_isEngaged = true;
        return m_value;
    }
    void reset() {
        if (std::exchange(m_isEngaged, false)) std::destroy_at(&m_value);
    }

private:
    bool m_isEngaged{false};
    union {
        T m_value;
    };
};

struct Path610 {
    CairoContext* context{nullptr};
    Optional610<PathElements> elements;
};

struct PathFunctionWrapper;

struct PathFunctionVtable {
    void (APS5_VABI* completeDestructor)(PathFunctionWrapper* self);
    void (APS5_VABI* deletingDestructor)(PathFunctionWrapper* self);
    void (APS5_VABI* call)(PathFunctionWrapper* self, const PathElement& element);
};

struct PathFunctionWrapper {
    const PathFunctionVtable* vtable;
};

struct PathFunction {
    PathFunctionWrapper* wrapper;
};

static_assert(sizeof(PathElement) == 28 && offsetof(PathElement, type) == 24);
static_assert(sizeof(std::optional<PathElements>) == 24);
static_assert(sizeof(Path) == 32);
static_assert(offsetof(Path, elements) == 8);
static_assert(sizeof(Path610) == 32);
static_assert(offsetof(Path610, elements) == 8);
static_assert(sizeof(PathFunction) == 8);

template<typename TPath>
void ConstructPath(TPath& self, const TPath& other);
template<typename TPath>
void AssignPath(TPath& self, const TPath& other);
template<typename TPath>
void DestroyPath(TPath& self);

}  // namespace NKWebKit::WebCoreAbi
