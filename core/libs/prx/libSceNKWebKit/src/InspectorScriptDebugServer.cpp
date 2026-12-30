// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/inspector/ScriptDebugServer.cpp
/*
 * Copyright (C) 2008, 2009, 2013, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2010-2011 Google Inc. All rights reserved.
 * Copyright (C) 2013 University of Washington. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorScriptDebugServerExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

using NKWebKit::InspectorAbi::BreakpointAction;
using NKWebKit::InspectorAbi::BreakpointActions;
using NKWebKit::InspectorAbi::ScriptDebugServer;

struct BreakpointTraits {
    using Entry = BreakpointActions;
    using Key = std::uint64_t;

    static constexpr Key Deleted = std::numeric_limits<Key>::max();
    static bool IsEmpty(const Entry& entry) { return !entry.breakpoint; }
    static bool IsDeleted(const Entry& entry) { return entry.breakpoint == Deleted; }
    static bool Matches(const Entry& entry, Key key) { return entry.breakpoint == key; }
    static void Store(Entry& entry, Key key) { entry.breakpoint = key; }
    static void MarkDeleted(Entry& entry) { entry.breakpoint = Deleted; }
    static Key KeyOf(const Entry& entry) { return entry.breakpoint; }
    static unsigned Hash(Key key) { return NKWebKit::WtfAbi::HashPointer(reinterpret_cast<const void*>(key)); }
};

}  // namespace

namespace NKWebKit::InspectorAbi {

BreakpointActions::~BreakpointActions() {
    for (unsigned i = 0; i < actionCount; ++i) actions[i].~BreakpointAction();
    if (actions) _ZN3WTF8fastFreeEPv(actions);
}

}  // namespace NKWebKit::InspectorAbi

extern "C" {

void APS5_VABI _ZN9Inspector17ScriptDebugServer23removeBreakpointActionsEm(ScriptDebugServer* self, std::size_t breakpoint) {
    if (!self) throw std::invalid_argument("null Inspector::ScriptDebugServer");
    NKWebKit::WtfAbi::HashTable<BreakpointTraits> table{self->breakpointActions};
    if (BreakpointActions* const entry = table.Find(breakpoint)) table.Remove(entry);
    self->breakpointActions = table.table;
}

}
