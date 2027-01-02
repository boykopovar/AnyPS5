#include "Optimization/DeadCodeEliminator.hpp"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace ShaderRecompiler {

void DeadCodeEliminator::EliminateUnobservedPhis(IrProgram& program) const {
    std::vector<IrValue*> phis;
    std::uint32_t maxPhiId = 0;
    for (IrBlock* block : program.BlockOrder()) {
        for (IrValue* value : block->Instructions()) {
            if (value->IsPhi()) {
                phis.push_back(value);
                maxPhiId = std::max(maxPhiId, value->Id());
            }
        }
    }
    if (phis.empty()) return;
    std::vector<std::uint8_t> state(static_cast<std::size_t>(maxPhiId) + 1u, 0u);
    for (IrValue* phi : phis) state[phi->Id()] = 1u;
    std::vector<IrValue*> pending;
    for (IrValue* phi : phis) {
        if (std::ranges::any_of(phi->Uses(), [&](IrValue* user) { return user == nullptr || user->Id() > maxPhiId || state[user->Id()] == 0u; })) {
            state[phi->Id()] = 2u;
            pending.push_back(phi);
        }
    }
    while (!pending.empty()) {
        IrValue* value = pending.back();
        pending.pop_back();
        for (IrValue* argument : value->Arguments()) {
            if (argument != nullptr && argument->Id() <= maxPhiId && state[argument->Id()] == 1u) {
                state[argument->Id()] = 2u;
                pending.push_back(argument);
            }
        }
    }
    std::vector<IrValue*> unobserved;
    for (IrValue* phi : phis) {
        if (state[phi->Id()] == 2u) continue;
        unobserved.push_back(phi);
        for (std::size_t index = 0; index < phi->ArgumentCount(); ++index) phi->ReplaceArgument(index, nullptr);
    }
    for (IrValue* phi : unobserved) {
        phi->Parent()->RemoveInstruction(phi);
        phi->Invalidate();
    }
}

}
