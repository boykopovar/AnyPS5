#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_SSABUILDER_SSADEFTABLE_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_SSABUILDER_SSADEFTABLE_HPP

#include "IntermediateRepresentation/IrBlock.hpp"
#include "IntermediateRepresentation/IrValue.hpp"
#include "Optimization/SsaBuilder/SsaVariable.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ShaderRecompiler::Detail {

class DefTable {
public:
    explicit DefTable(std::size_t blockCount = 0);

    [[nodiscard]] IrValue* Get(IrBlock& block, ScalarReg reg) const;
    void Set(IrBlock& block, ScalarReg reg, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, ThreadBitScalarReg variable) const;
    void Set(IrBlock& block, ThreadBitScalarReg variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, ScalarMaskTag variable) const;
    void Set(IrBlock& block, ScalarMaskTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, VectorReg reg) const;
    void Set(IrBlock& block, VectorReg reg, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, GotoVariable variable) const;
    void Set(IrBlock& block, GotoVariable variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, SccTag variable) const;
    void Set(IrBlock& block, SccTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, ExecTag variable) const;
    void Set(IrBlock& block, ExecTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, ExecLoTag variable) const;
    void Set(IrBlock& block, ExecLoTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, ExecHiTag variable) const;
    void Set(IrBlock& block, ExecHiTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, VccTag variable) const;
    void Set(IrBlock& block, VccTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, VccLoTag variable) const;
    void Set(IrBlock& block, VccLoTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, VccHiTag variable) const;
    void Set(IrBlock& block, VccHiTag variable, IrValue* value);
    [[nodiscard]] IrValue* Get(IrBlock& block, M0Tag variable) const;
    void Set(IrBlock& block, M0Tag variable, IrValue* value);

private:
    enum class SpecialSlot : std::size_t {
        Scc = 0,
        Exec,
        ExecLo,
        ExecHi,
        Vcc,
        VccLo,
        VccHi,
        M0,
        Count,
    };

    static constexpr std::size_t FlatGotoLimit = 256u;

    [[nodiscard]] IrValue* GetSpecial(const IrBlock& block, SpecialSlot slot) const;
    void SetSpecial(const IrBlock& block, SpecialSlot slot, IrValue* value);

    std::vector<std::array<IrValue*, static_cast<std::size_t>(SpecialSlot::Count)>> _special;
    std::vector<std::vector<IrValue*>> _gotoFlat;
    std::unordered_map<std::uint32_t, std::vector<IrValue*>> _gotoOverflow;
};

}

#endif
