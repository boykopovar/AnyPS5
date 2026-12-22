#include "Optimization/SsaBuilder/SsaDefTable.hpp"
#include <algorithm>
#include <stdexcept>

namespace ShaderRecompiler::Detail {

DefTable::DefTable(std::size_t blockCount) : _special(blockCount) {}

IrValue* DefTable::GetSpecial(const IrBlock& block, SpecialSlot slot) const {
    const auto id = static_cast<std::size_t>(block.Id());
    if (id >= _special.size()) {
        return nullptr;
    }
    return _special[id][static_cast<std::size_t>(slot)];
}

void DefTable::SetSpecial(const IrBlock& block, SpecialSlot slot, IrValue* value) {
    const auto id = static_cast<std::size_t>(block.Id());
    if (id >= _special.size()) {
        _special.resize(id + 1u);
    }
    _special[id][static_cast<std::size_t>(slot)] = value;
}

IrValue* DefTable::Get(IrBlock& block, ScalarReg reg) const {
    const auto index = RegIndex(reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Get scalar register index is out of range");
    }
    return block.ssaScalarValues[index];
}

void DefTable::Set(IrBlock& block, ScalarReg reg, IrValue* value) {
    const auto index = RegIndex(reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Set scalar register index is out of range");
    }
    block.ssaScalarValues[index] = value;
}

IrValue* DefTable::Get(IrBlock& block, ThreadBitScalarReg variable) const {
    const auto index = RegIndex(variable.reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Get thread bit scalar register index is out of range");
    }
    return block.ssaThreadBitScalarValues[index];
}

void DefTable::Set(IrBlock& block, ThreadBitScalarReg variable, IrValue* value) {
    const auto index = RegIndex(variable.reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Set thread bit scalar register index is out of range");
    }
    block.ssaThreadBitScalarValues[index] = value;
}

IrValue* DefTable::Get(IrBlock& block, ScalarMaskTag variable) const {
    const auto index = RegIndex(variable.reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Get scalar mask tag index is out of range");
    }
    return block.ssaScalarMaskTags[index];
}

void DefTable::Set(IrBlock& block, ScalarMaskTag variable, IrValue* value) {
    const auto index = RegIndex(variable.reg);
    if (index >= NumScalarRegs) {
        throw std::out_of_range("DefTable::Set scalar mask tag index is out of range");
    }
    block.ssaScalarMaskTags[index] = value;
}

IrValue* DefTable::Get(IrBlock& block, VectorReg reg) const {
    return block.ssaVectorValues[RegIndex(reg)];
}

void DefTable::Set(IrBlock& block, VectorReg reg, IrValue* value) {
    block.ssaVectorValues[RegIndex(reg)] = value;
}

IrValue* DefTable::Get(IrBlock& block, GotoVariable variable) const {
    const std::vector<IrValue*>* table = nullptr;
    if (variable.index < FlatGotoLimit) {
        if (variable.index < _gotoFlat.size()) {
            table = &_gotoFlat[variable.index];
        }
    } else if (const auto found = _gotoOverflow.find(variable.index); found != _gotoOverflow.end()) {
        table = &found->second;
    }
    if (table == nullptr) {
        return nullptr;
    }
    const auto id = static_cast<std::size_t>(block.Id());
    return id < table->size() ? (*table)[id] : nullptr;
}

void DefTable::Set(IrBlock& block, GotoVariable variable, IrValue* value) {
    const auto id = static_cast<std::size_t>(block.Id());
    std::vector<IrValue*>* table = nullptr;
    if (variable.index < FlatGotoLimit) {
        if (variable.index >= _gotoFlat.size()) {
            _gotoFlat.resize(static_cast<std::size_t>(variable.index) + 1u);
        }
        table = &_gotoFlat[variable.index];
    } else {
        table = &_gotoOverflow[variable.index];
    }
    if (id >= table->size()) {
        table->resize(std::max(_special.size(), id + 1u), nullptr);
    }
    (*table)[id] = value;
}

IrValue* DefTable::Get(IrBlock& block, SccTag) const {
    return GetSpecial(block, SpecialSlot::Scc);
}

void DefTable::Set(IrBlock& block, SccTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::Scc, value);
}

IrValue* DefTable::Get(IrBlock& block, ExecTag) const {
    return GetSpecial(block, SpecialSlot::Exec);
}

void DefTable::Set(IrBlock& block, ExecTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::Exec, value);
}

IrValue* DefTable::Get(IrBlock& block, ExecLoTag) const {
    return GetSpecial(block, SpecialSlot::ExecLo);
}

void DefTable::Set(IrBlock& block, ExecLoTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::ExecLo, value);
}

IrValue* DefTable::Get(IrBlock& block, ExecHiTag) const {
    return GetSpecial(block, SpecialSlot::ExecHi);
}

void DefTable::Set(IrBlock& block, ExecHiTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::ExecHi, value);
}

IrValue* DefTable::Get(IrBlock& block, VccTag) const {
    return GetSpecial(block, SpecialSlot::Vcc);
}

void DefTable::Set(IrBlock& block, VccTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::Vcc, value);
}

IrValue* DefTable::Get(IrBlock& block, VccLoTag) const {
    return GetSpecial(block, SpecialSlot::VccLo);
}

void DefTable::Set(IrBlock& block, VccLoTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::VccLo, value);
}

IrValue* DefTable::Get(IrBlock& block, VccHiTag) const {
    return GetSpecial(block, SpecialSlot::VccHi);
}

void DefTable::Set(IrBlock& block, VccHiTag, IrValue* value) {
    SetSpecial(block, SpecialSlot::VccHi, value);
}

IrValue* DefTable::Get(IrBlock& block, M0Tag) const {
    return GetSpecial(block, SpecialSlot::M0);
}

void DefTable::Set(IrBlock& block, M0Tag, IrValue* value) {
    SetSpecial(block, SpecialSlot::M0, value);
}

}
