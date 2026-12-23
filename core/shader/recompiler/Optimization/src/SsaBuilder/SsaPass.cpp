#include "Optimization/SsaBuilder/SsaPass.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace ShaderRecompiler::Detail {

void Pass::Write(Variable variable, IrBlock* block, IrValue* value) {
    std::visit([&](auto tag) { _definitions.Set(*block, tag, value); }, variable);
}

IrValue* Pass::Read(Variable variable, IrBlock* root) {
    if (IrValue* cached = std::visit([&](auto tag) { return _definitions.Get(*root, tag); }, variable)) {
        return cached;
    }
    _readStack.clear();
    _readStack.push_back(ReadState{});
    _readStack.push_back(ReadState{.block = root});
    const auto preparePhi = [&]() {
        auto& state = _readStack.back();
        const auto& predecessors = state.block->Predecessors();
        if (state.pred == predecessors.size()) {
            IrValue* result = TryRemoveTrivialPhi(*state.phi, variable);
            IrBlock* block = state.block;
            _readStack.pop_back();
            _readStack.back().result = result;
            Write(variable, block, result);
            return;
        }
        state.step = ReadStep::PushPhiArgument;
        _readStack.push_back(ReadState{.block = predecessors[state.pred]});
    };
    do {
        auto& state = _readStack.back();
        IrBlock* block = state.block;
        switch (state.step) {
            case ReadStep::Start: {
                IrValue* def = std::visit([&](auto tag) { return _definitions.Get(*block, tag); }, variable);
                if (def != nullptr) {
                    _readStack.pop_back();
                    _readStack.back().result = def;
                    break;
                } else if (!block->IsSsaSealed()) {
                    IrValue& phi = _program.CreateValue(IrOpcode::Phi, VariableType(variable));
                    block->InsertInstructionBefore(nullptr, &phi);
                    const auto id = static_cast<std::size_t>(block->Id());
                    if (id >= _incompletePhis.size()) {
                        _incompletePhis.resize(id + 1u);
                    }
                    _incompletePhis[id].emplace_back(variable, &phi);
                    state.result = &phi;
                } else if (const auto& predecessors = block->Predecessors(); predecessors.size() == 1) {
                    state.step = ReadStep::SetValue;
                    _readStack.push_back(ReadState{.block = predecessors.front()});
                    break;
                } else {
                    IrValue& phi = _program.CreateValue(IrOpcode::Phi, VariableType(variable));
                    block->InsertInstructionBefore(nullptr, &phi);
                    Write(variable, block, &phi);
                    state.phi = &phi;
                    preparePhi();
                    break;
                }
                [[fallthrough]];
            }
            case ReadStep::SetValue: {
                IrValue* result = state.result;
                Write(variable, block, result);
                _readStack.pop_back();
                _readStack.back().result = result;
                break;
            }
            case ReadStep::PushPhiArgument: {
                const auto& predecessors = block->Predecessors();
                state.phi->AddPhiOperand(predecessors[state.pred], state.result);
                state.pred++;
                preparePhi();
                break;
            }
        }
    } while (_readStack.size() > 1);
    return _readStack.back().result;
}

void Pass::Seal(IrBlock* block) {
    const auto id = static_cast<std::size_t>(block->Id());
    if (id < _incompletePhis.size() && !_incompletePhis[id].empty()) {
        auto pending = std::move(_incompletePhis[id]);
        _incompletePhis[id].clear();
        if (pending.size() > 1u) {
            std::stable_sort(pending.begin(), pending.end(), [](const auto& left, const auto& right) {
                return left.first < right.first;
            });
            std::size_t write = 0u;
            for (std::size_t read = 0u; read < pending.size(); ++read) {
                if (write != 0u && pending[write - 1u].first == pending[read].first) {
                    pending[write - 1u].second = pending[read].second;
                } else {
                    pending[write++] = pending[read];
                }
            }
            pending.resize(write);
        }
        for (const auto& [variable, phi] : pending) {
            const auto& irVal = AddPhiOperands(variable, *phi, block);
            (void)irVal;
        }
    }
    block->SsaSeal();
}

IrValue* Pass::AddPhiOperands(Variable variable, IrValue& phi, IrBlock* block) {
    for (IrBlock* predecessor : block->Predecessors()) {
        phi.AddPhiOperand(predecessor, Read(variable, predecessor));
    }
    return TryRemoveTrivialPhi(phi, variable);
}

IrValue* Pass::TryRemoveTrivialPhi(IrValue& phi, Variable variable) {
    IrValue* same = nullptr;
    for (std::size_t index = 0; index < phi.ArgumentCount(); index++) {
        IrValue* operand = phi.Argument(index)->Resolve();
        if (operand == same || operand == &phi) {
            continue;
        }
        if (same != nullptr) {
            return &phi;
        }
        same = operand;
    }
    if (same == nullptr) {
        same = MakeInitialValue(variable);
    }
    std::array<IrValue*, 8> inlineUsers{};
    std::size_t inlineCount = 0;
    std::vector<IrValue*> overflowUsers;
    for (IrValue* user : phi.Uses()) {
        if (!user->IsPhi()) {
            continue;
        }
        if (inlineCount < inlineUsers.size()) {
            inlineUsers[inlineCount++] = user;
        } else {
            if (overflowUsers.empty()) {
                overflowUsers.assign(inlineUsers.begin(), inlineUsers.end());
            }
            overflowUsers.push_back(user);
        }
    }
    phi.ReplaceUsesWith(same, true);
    if (overflowUsers.empty()) {
        for (std::size_t index = 0; index < inlineCount; ++index) {
            IrValue* user = inlineUsers[index];
            if (user->IsPhi()) {
                const auto& irVal = TryRemoveTrivialPhi(*user, variable);
                (void)irVal;
            }
        }
    } else {
        for (IrValue* user : overflowUsers) {
            if (user->IsPhi()) {
                const auto& irVal = TryRemoveTrivialPhi(*user, variable);
                (void)irVal;
            }
        }
    }
    return same;
}

IrValue* Pass::MakeInitialValue(Variable variable) {
    const IrType type = VariableType(variable);
    IrValue& value = _program.CreateValue(IrOpcode::Void, type);
    if (type == IrType::Bool) {
        value.SetImmediateBool(false);
    } else {
        value.SetImmediateU32(0u);
    }
    return &value;
}

}
