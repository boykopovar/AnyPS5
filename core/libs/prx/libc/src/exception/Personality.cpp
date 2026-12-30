#include "prx/libc/include/exceptions/Unwind.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"

namespace {

_Unwind_Reason_Code FatalError(_Unwind_Action actions) {
    return (actions & _UA_SEARCH_PHASE) ? _URC_FATAL_PHASE1_ERROR : _URC_FATAL_PHASE2_ERROR;
}

bool ValidActions(_Unwind_Action actions, bool allowHandlerFrame) {
    const bool search = (actions & _UA_SEARCH_PHASE) != 0;
    const bool cleanup = (actions & _UA_CLEANUP_PHASE) != 0;
    if (search == cleanup) return false;
    if (search && (actions & (_UA_HANDLER_FRAME | _UA_FORCE_UNWIND))) return false;
    if ((actions & _UA_HANDLER_FRAME) && (!allowHandlerFrame || (actions & _UA_FORCE_UNWIND))) return false;
    return true;
}

}

extern "C" _Unwind_Reason_Code APS5_VABI __gxx_personality_v0_nid_no_patch(
    int version, _Unwind_Action actions, std::uint64_t exceptionClass,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    using namespace LibcUnwind;
    using namespace LibcException;
    if (version != 1) return _URC_FATAL_PHASE1_ERROR;
    if (!ValidActions(actions, true)) return FatalError(actions);
    if (!context) return _URC_CONTINUE_UNWIND;
    if (!exception) return FatalError(actions);
    if (!context->lsda) return _URC_CONTINUE_UNWIND;
    const Byte* p = reinterpret_cast<const Byte*>(context->lsda);
    Byte landingEncoding = *p++;
    Word landingBase = landingEncoding == 255 ? context->region : Encoded(p, landingEncoding, context->dataBase, context->region, context->textBase);
    Byte typeEncoding = *p++;
    const Byte* typeTable = nullptr;
    if (typeEncoding != 255) { Word offset = Uleb(p); typeTable = p + offset; }
    Byte callEncoding = *p++;
    Word length = Uleb(p);
    const Byte* callEnd = p + length;
    const Byte* actionsBegin = callEnd;
    Word ip = context->registers[16] - !context->signalFrame;
    Header* header = Native(exceptionClass) ? FromUnwind(exception) : nullptr;
    while (p < callEnd) {
        Word start = Encoded(p, callEncoding);
        Word size = Encoded(p, callEncoding);
        Word landing = Encoded(p, callEncoding);
        Word action = Uleb(p);
        if (ip < context->region + start || ip - context->region - start >= size) continue;
        if (!landing) return _URC_CONTINUE_UNWIND;
        bool cleanup = !action, matched = false;
        std::intptr_t selector = 0;
        void* adjusted = header ? static_cast<void*>(Primary(header) + 1) : nullptr;
        if (header && std::strcmp(Kind(Primary(header)->type), "N10__cxxabiv119__pointer_type_infoE") == 0)
            std::memcpy(&adjusted, adjusted, sizeof(adjusted));
        if (action) {
            const Byte* record = actionsBegin + action - 1;
            bool actionTerminated = false;
            for (unsigned steps = 0; steps < 4096; ++steps) {
                auto filter = Sleb(record);
                const Byte* nextField = record;
                auto next = Sleb(record);
                if (filter == 0) cleanup = true;
                else if (filter > 0 && !(actions & _UA_FORCE_UNWIND)) {
                    if (!typeTable) return FatalError(actions);
                    const Byte* entry = typeTable - filter * EncodingSize(typeEncoding);
                    auto* caught = reinterpret_cast<const std::type_info*>(Encoded(entry, typeEncoding, context->dataBase, context->region, context->textBase));
                    void* candidate = adjusted;
                    if (!caught || (header && Match(caught, Primary(header)->type, candidate))) {
                        matched = true; selector = filter; adjusted = candidate; actionTerminated = true; break;
                    }
                } else if (filter < 0 && !(actions & _UA_FORCE_UNWIND)) {
                    if (!typeTable) return FatalError(actions);
                    const Byte* spec = typeTable + static_cast<std::size_t>(-(filter + 1));
                    bool allowed = false;
                    bool terminated = false;
                    for (unsigned specSteps = 0; specSteps < 4096; ++specSteps) {
                        Word typeIndex = Uleb(spec);
                        if (!typeIndex) { terminated = true; break; }
                        const Byte* entry = typeTable - typeIndex * EncodingSize(typeEncoding);
                        auto* specType = reinterpret_cast<const std::type_info*>(Encoded(entry, typeEncoding, context->dataBase, context->region, context->textBase));
                        void* candidate = adjusted;
                        if (!specType || (header && Match(specType, Primary(header)->type, candidate))) {
                            allowed = true; break;
                        }
                    }
                    if (!allowed) {
                        if (!terminated) return FatalError(actions);
                        matched = true; selector = filter; actionTerminated = true; break;
                    }
                }
                if (!next) { actionTerminated = true; break; }
                record = nextField + next;
            }
            if (!actionTerminated) return FatalError(actions);
        }
        if (actions & _UA_SEARCH_PHASE) {
            if (!matched) return _URC_CONTINUE_UNWIND;
            if (header) { header->adjusted = adjusted; header->selector = static_cast<int>(selector); }
            return _URC_HANDLER_FOUND;
        }
        if (actions & _UA_HANDLER_FRAME) {
            if (!matched) return _URC_FATAL_PHASE2_ERROR;
            if (header) header->adjusted = adjusted;
        } else {
            if (!cleanup) return _URC_CONTINUE_UNWIND;
            selector = 0;
        }
        context->registers[0] = reinterpret_cast<Word>(exception);
        context->registers[1] = selector;
        context->registers[16] = landingBase + landing;
        return _URC_INSTALL_CONTEXT;
    }
    if (actions & _UA_FORCE_UNWIND) return _URC_CONTINUE_UNWIND;
    if (actions & _UA_SEARCH_PHASE) return _URC_HANDLER_FOUND;
    if (actions & _UA_HANDLER_FRAME) LibcException::Terminate();
    return _URC_CONTINUE_UNWIND;
}


_Unwind_Reason_Code APS5_VABI __gxx_personality_v0_nid_postfix(int version, _Unwind_Action actions, std::uint64_t exceptionClass, _Unwind_Exception* exception, _Unwind_Context* context) {
    return __gxx_personality_v0_nid_no_patch(version, actions, exceptionClass, exception, context);
}

extern "C" _Unwind_Reason_Code APS5_VABI __gcc_personality_v0_nid_postfix(
    int version, _Unwind_Action actions, std::uint64_t,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    using namespace LibcUnwind;
    if (version != 1) return _URC_FATAL_PHASE1_ERROR;
    if (!ValidActions(actions, false)) return FatalError(actions);
    if (!context) return _URC_CONTINUE_UNWIND;
    if (!exception) return FatalError(actions);
    if (!context->lsda) return _URC_CONTINUE_UNWIND;
    if (!(actions & _UA_CLEANUP_PHASE)) return _URC_CONTINUE_UNWIND;
    const Byte* p = reinterpret_cast<const Byte*>(context->lsda);
    Byte landingEncoding = *p++;
    Word landingBase = landingEncoding == 255 ? context->region : Encoded(p, landingEncoding, context->dataBase, context->region, context->textBase);
    if (*p++ != 255) Uleb(p);
    Byte callEncoding = *p++;
    Word length = Uleb(p);
    const Byte* callEnd = p + length;
    Word ip = context->registers[16] - !context->signalFrame;
    while (p < callEnd) {
        Word start = Encoded(p, callEncoding);
        Word size = Encoded(p, callEncoding);
        Word landing = Encoded(p, callEncoding);
        Uleb(p);
        if (ip < context->region + start || ip - context->region - start >= size) continue;
        if (!landing) return _URC_CONTINUE_UNWIND;
        context->registers[0] = reinterpret_cast<Word>(exception);
        context->registers[1] = 0;
        context->registers[16] = landingBase + landing;
        return _URC_INSTALL_CONTEXT;
    }
    return _URC_CONTINUE_UNWIND;
}

#if defined(__linux__)
#include <dlfcn.h>

using HostPersonality = _Unwind_Reason_Code (*)(int, _Unwind_Action, std::uint64_t, _Unwind_Exception*, _Unwind_Context*);

static _Unwind_Reason_Code CallNextPersonality(HostPersonality next, int version, _Unwind_Action actions, std::uint64_t exceptionClass, _Unwind_Exception* exception, _Unwind_Context* context) {
    if (!next) return (actions & _UA_SEARCH_PHASE) ? _URC_FATAL_PHASE1_ERROR : _URC_FATAL_PHASE2_ERROR;
    return next(version, actions, exceptionClass, exception, context);
}

extern "C" _Unwind_Reason_Code __gxx_personality_v0(
    int version, _Unwind_Action actions, std::uint64_t exceptionClass,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    static const auto next = reinterpret_cast<HostPersonality>(dlsym(RTLD_NEXT, "__gxx_personality_v0"));
    return CallNextPersonality(next, version, actions, exceptionClass, exception, context);
}

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int version, _Unwind_Action actions, std::uint64_t exceptionClass,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    static const auto next = reinterpret_cast<HostPersonality>(dlsym(RTLD_NEXT, "__gcc_personality_v0"));
    return CallNextPersonality(next, version, actions, exceptionClass, exception, context);
}
#elif !defined(__APPLE__)
extern "C" _Unwind_Reason_Code __gxx_personality_v0(
    int version, _Unwind_Action actions, std::uint64_t exceptionClass,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    return __gxx_personality_v0_nid_postfix(version, actions, exceptionClass, exception, context);
}

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int version, _Unwind_Action actions, std::uint64_t exceptionClass,
    _Unwind_Exception* exception, _Unwind_Context* context
) {
    return __gcc_personality_v0_nid_postfix(version, actions, exceptionClass, exception, context);
}
#endif
