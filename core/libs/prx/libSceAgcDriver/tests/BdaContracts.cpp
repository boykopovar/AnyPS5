#include "BdaShader.hpp"
#include "BindlessImageAbi.hpp"
#include "PipelineSpecialization.hpp"
#include "RuntimeAbi.hpp"
#include "Recompiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <span>
#include <ranges>
#include <vector>
#include <utility>
#include <array>
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>

namespace {

struct ScanWords {
    std::vector<std::uint32_t> words;
    void Op(spv::Op opcode, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | static_cast<std::uint32_t>(opcode));
        words.insert(words.end(), operands.begin(), operands.end());
    }
    void OpString(spv::Op opcode, std::initializer_list<std::uint32_t> operands, const char* text) {
        std::vector<std::uint32_t> packed((std::strlen(text) + 4u) / 4u, 0u);
        std::memcpy(packed.data(), text, std::strlen(text));
        words.push_back((static_cast<std::uint32_t>(operands.size() + packed.size() + 1u) << 16u) | static_cast<std::uint32_t>(opcode));
        words.insert(words.end(), operands.begin(), operands.end());
        words.insert(words.end(), packed.begin(), packed.end());
    }
};

enum ScanId : std::uint32_t {
    IdVoid = 1, IdVoidFunction, IdUint, IdUlong, IdUintPointer, IdAddress, IdOne, IdDeviceScope, IdNoSemantics, IdPointerPointer, IdPointerFunction, IdBool, IdTrue, IdFloat, IdFloatPointer, IdGlsl, IdFunctionUintPointer, IdUntypedPointer, IdFloatOne, IdMain, IdMainLabel, IdPointer, IdHelper, IdHelperParameter, IdHelperLabel, IdBody,
};

bool ScanStores(const std::function<void(ScanWords&)>& main, const std::function<void(ScanWords&)>& after = {}) {
    ScanWords module{{spv::MagicNumber, 0x00010500u, 0u, 200u, 0u}};
    module.Op(spv::OpCapability, {spv::CapabilityShader});
    module.Op(spv::OpCapability, {spv::CapabilityInt64});
    module.Op(spv::OpCapability, {spv::CapabilityPhysicalStorageBufferAddresses});
    module.OpString(spv::OpExtInstImport, {IdGlsl}, "GLSL.std.450");
    module.Op(spv::OpMemoryModel, {spv::AddressingModelPhysicalStorageBuffer64, spv::MemoryModelGLSL450});
    module.OpString(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, IdMain}, "main");
    module.Op(spv::OpTypeVoid, {IdVoid});
    module.Op(spv::OpTypeFunction, {IdVoidFunction, IdVoid});
    module.Op(spv::OpTypeInt, {IdUint, 32u, 0u});
    module.Op(spv::OpTypeInt, {IdUlong, 64u, 0u});
    module.Op(spv::OpTypeFloat, {IdFloat, 32u});
    module.Op(spv::OpTypeBool, {IdBool});
    module.Op(spv::OpTypePointer, {IdUintPointer, spv::StorageClassPhysicalStorageBuffer, IdUint});
    module.Op(spv::OpTypePointer, {IdPointerPointer, spv::StorageClassPhysicalStorageBuffer, IdUintPointer});
    module.Op(spv::OpTypePointer, {IdFloatPointer, spv::StorageClassPhysicalStorageBuffer, IdFloat});
    module.Op(spv::OpTypePointer, {IdPointerFunction, spv::StorageClassFunction, IdUint});
    module.Op(spv::OpTypeUntypedPointerKHR, {IdUntypedPointer, spv::StorageClassPhysicalStorageBuffer});
    module.Op(spv::OpTypeFunction, {IdFunctionUintPointer, IdVoid, IdUintPointer});
    module.Op(spv::OpConstant, {IdUlong, IdAddress, 0x1000u, 0u});
    module.Op(spv::OpConstant, {IdUint, IdOne, 1u});
    module.Op(spv::OpConstant, {IdUint, IdDeviceScope, spv::ScopeDevice});
    module.Op(spv::OpConstant, {IdUint, IdNoSemantics, 0u});
    module.Op(spv::OpConstant, {IdFloat, IdFloatOne, 0x3f800000u});
    module.Op(spv::OpConstantTrue, {IdBool, IdTrue});
    module.Op(spv::OpFunction, {IdVoid, IdMain, spv::FunctionControlMaskNone, IdVoidFunction});
    module.Op(spv::OpLabel, {IdMainLabel});
    module.Op(spv::OpConvertUToPtr, {IdUintPointer, IdPointer, IdAddress});
    main(module);
    module.Op(spv::OpReturn, {});
    module.Op(spv::OpFunctionEnd, {});
    if (after) after(module);
    return AgcDriver::Graphics::SpirvStoresThroughAddresses(module.words);
}

enum FaultScanId : std::uint32_t {
    FaultVoid = 1, FaultVoidFunction, FaultUint, FaultWords, FaultBlock, FaultBlockPointer, FaultWordPointer, FaultHelperFunction, FaultVariable, FaultZero, FaultReportLast, FaultOverflowWord, FaultScope, FaultSemantics, FaultMain, FaultMainLabel, FaultHelper, FaultHelperParameter, FaultHelperLabel, FaultBody,
};

bool ScanFaultReport(const std::function<void(ScanWords&)>& main, const std::function<void(ScanWords&)>& after = {}) {
    ScanWords module{{spv::MagicNumber, 0x00010300u, 0u, 100u, 0u}};
    module.Op(spv::OpCapability, {spv::CapabilityShader});
    module.Op(spv::OpMemoryModel, {spv::AddressingModelLogical, spv::MemoryModelGLSL450});
    module.OpString(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, FaultMain}, "main");
    module.Op(spv::OpDecorate, {FaultVariable, spv::DecorationDescriptorSet, 0u});
    module.Op(spv::OpDecorate, {FaultVariable, spv::DecorationBinding, 5u});
    module.Op(spv::OpTypeVoid, {FaultVoid});
    module.Op(spv::OpTypeFunction, {FaultVoidFunction, FaultVoid});
    module.Op(spv::OpTypeInt, {FaultUint, 32u, 0u});
    module.Op(spv::OpTypeRuntimeArray, {FaultWords, FaultUint});
    module.Op(spv::OpTypeStruct, {FaultBlock, FaultWords});
    module.Op(spv::OpTypePointer, {FaultBlockPointer, spv::StorageClassStorageBuffer, FaultBlock});
    module.Op(spv::OpTypePointer, {FaultWordPointer, spv::StorageClassStorageBuffer, FaultUint});
    module.Op(spv::OpTypeFunction, {FaultHelperFunction, FaultVoid, FaultBlockPointer});
    module.Op(spv::OpConstant, {FaultUint, FaultZero, 0u});
    module.Op(spv::OpConstant, {FaultUint, FaultReportLast, 7u});
    module.Op(spv::OpConstant, {FaultUint, FaultOverflowWord, ShaderRecompiler::BdaAbi::WrittenDirtyWord});
    module.Op(spv::OpConstant, {FaultUint, FaultScope, spv::ScopeDevice});
    module.Op(spv::OpConstant, {FaultUint, FaultSemantics, 0u});
    module.Op(spv::OpVariable, {FaultBlockPointer, FaultVariable, spv::StorageClassStorageBuffer});
    module.Op(spv::OpFunction, {FaultVoid, FaultMain, spv::FunctionControlMaskNone, FaultVoidFunction});
    module.Op(spv::OpLabel, {FaultMainLabel});
    main(module);
    module.Op(spv::OpReturn, {});
    module.Op(spv::OpFunctionEnd, {});
    if (after) after(module);
    return AgcDriver::Graphics::SpirvFaultReportOnly(module.words, 0, 5);
}

void RunFaultReportScanTests() {
    using AgcDriver::Graphics::Require;
    Require(ScanFaultReport([](ScanWords& m) {
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody, FaultVariable, FaultZero, FaultZero});
        m.Op(spv::OpAtomicCompareExchange, {FaultUint, FaultBody + 1u, FaultBody, FaultScope, FaultSemantics, FaultSemantics, FaultReportLast, FaultZero});
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody + 2u, FaultVariable, FaultZero, FaultReportLast});
        m.Op(spv::OpStore, {FaultBody + 2u, FaultZero});
        m.Op(spv::OpAtomicOr, {FaultUint, FaultBody + 3u, FaultBody + 2u, FaultScope, FaultSemantics, FaultReportLast});
        m.Op(spv::OpLoad, {FaultUint, FaultBody + 4u, FaultBody + 2u});
    }), "fault scan: loads, stores and atomics on the report words were taken for writes past the report");
    Require(!ScanFaultReport([](ScanWords& m) {
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody, FaultVariable, FaultZero, FaultOverflowWord});
        m.Op(spv::OpStore, {FaultBody, FaultZero});
    }), "fault scan: a store to the written-page overflow word was missed");
    Require(!ScanFaultReport([](ScanWords& m) {
        m.Op(spv::OpIAdd, {FaultUint, FaultBody, FaultZero, FaultReportLast});
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody + 1u, FaultVariable, FaultZero, FaultBody});
        m.Op(spv::OpStore, {FaultBody + 1u, FaultZero});
    }), "fault scan: a store at a computed word was taken for a report store");
    Require(!ScanFaultReport([](ScanWords& m) {
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody, FaultVariable, FaultZero, FaultZero});
        m.Op(spv::OpCopyObject, {FaultWordPointer, FaultBody + 1u, FaultBody});
        m.Op(spv::OpStore, {FaultBody + 1u, FaultZero});
    }), "fault scan: a copied pointer to a report word was not followed");
    Require(!ScanFaultReport([](ScanWords& m) { m.Op(spv::OpFunctionCall, {FaultVoid, FaultBody, FaultHelper, FaultVariable}); }, [](ScanWords& m) {
        m.Op(spv::OpFunction, {FaultVoid, FaultHelper, spv::FunctionControlMaskNone, FaultHelperFunction});
        m.Op(spv::OpFunctionParameter, {FaultBlockPointer, FaultHelperParameter});
        m.Op(spv::OpLabel, {FaultHelperLabel});
        m.Op(spv::OpAccessChain, {FaultWordPointer, FaultBody + 1u, FaultHelperParameter, FaultZero, FaultOverflowWord});
        m.Op(spv::OpStore, {FaultBody + 1u, FaultZero});
        m.Op(spv::OpReturn, {});
        m.Op(spv::OpFunctionEnd, {});
    }), "fault scan: the fault buffer handed to a function was not followed");
}

void HeapHeaderStore(ScanWords& m, std::uint32_t binding, bool headerHigh) {
    const auto header = IdBody + 1u;
    m.Op(spv::OpDecorate, {header, spv::DecorationDescriptorSet, ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet});
    m.Op(spv::OpDecorate, {header, spv::DecorationBinding, binding});
    m.Op(spv::OpVariable, {IdPointerFunction, header, spv::StorageClassStorageBuffer});
    m.Op(spv::OpAccessChain, {IdPointerFunction, IdBody + 2u, header, IdOne});
    m.Op(spv::OpLoad, {IdUint, IdBody + 3u, IdBody + 2u});
    m.Op(spv::OpAccessChain, {IdPointerFunction, IdBody + 4u, header, IdOne});
    m.Op(spv::OpLoad, {IdUint, IdBody + 5u, IdBody + 4u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 6u, IdBody + 3u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 7u, IdBody + 5u});
    m.Op(spv::OpShiftLeftLogical, {IdUlong, IdBody + 8u, headerHigh ? IdBody + 7u : IdAddress, IdOne});
    m.Op(spv::OpBitwiseOr, {IdUlong, IdBody + 9u, IdBody + 6u, IdBody + 8u});
    m.Op(spv::OpIAdd, {IdUlong, IdBody + 10u, IdBody + 9u, IdBody + 6u});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, IdBody + 11u, IdBody + 10u});
    m.Op(spv::OpStore, {IdBody + 11u, IdOne});
}

struct StorePagesShape {
    std::uint32_t low = ShaderRecompiler::BdaAbi::StorePagesWord;
    std::uint32_t high = ShaderRecompiler::BdaAbi::StorePagesWord + 1u;
    std::uint32_t highShift = 32u;
    std::uint32_t highShiftAbove = 0u;
    std::uint32_t highBuffer = IdBody + 1u;
};

void StorePagesStore(ScanWords& m, const StorePagesShape& shape) {
    m.Op(spv::OpVariable, {IdPointerFunction, IdBody + 1u, spv::StorageClassStorageBuffer});
    m.Op(spv::OpVariable, {IdPointerFunction, IdBody + 2u, spv::StorageClassStorageBuffer});
    m.Op(spv::OpConstant, {IdUint, IdBody + 3u, shape.low});
    m.Op(spv::OpConstant, {IdUint, IdBody + 4u, shape.high});
    m.Op(spv::OpConstant, {IdUlong, IdBody + 5u, shape.highShift, shape.highShiftAbove});
    m.Op(spv::OpAccessChain, {IdPointerFunction, IdBody + 6u, IdBody + 1u, IdNoSemantics, IdBody + 3u});
    m.Op(spv::OpLoad, {IdUint, IdBody + 7u, IdBody + 6u});
    m.Op(spv::OpAccessChain, {IdPointerFunction, IdBody + 8u, shape.highBuffer, IdNoSemantics, IdBody + 4u});
    m.Op(spv::OpLoad, {IdUint, IdBody + 9u, IdBody + 8u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 10u, IdBody + 7u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 11u, IdBody + 9u});
    m.Op(spv::OpShiftLeftLogical, {IdUlong, IdBody + 12u, IdBody + 11u, IdBody + 5u});
    m.Op(spv::OpBitwiseOr, {IdUlong, IdBody + 13u, IdBody + 10u, IdBody + 12u});
    m.Op(spv::OpIAdd, {IdUlong, IdBody + 14u, IdBody + 13u, IdAddress});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, IdBody + 15u, IdBody + 14u});
    m.Op(spv::OpAtomicOr, {IdUint, IdBody + 16u, IdBody + 15u, IdDeviceScope, IdNoSemantics, IdOne});
}

enum ClampedId : std::uint32_t {
    ClampedLookup = IdBody + 40u, ClampedLookupType, ClampedLookupAddress, ClampedLookupBytes, ClampedLookupSite, ClampedLookupLabel, ClampedPrivate, ClampedShared, ClampedBounds, ClampedShift, ClampedValue, ClampedLow, ClampedActive, ClampedBelow, ClampedMinimum, ClampedAbove, ClampedMaximum, ClampedSum, ClampedLess, ClampedMedian, ClampedHigh, ClampedWrite, ClampedMerge, ClampedWideLow, ClampedWideHigh, ClampedShifted, ClampedAddress, ClampedFound, ClampedPointer, ClampedHelper, ClampedHelperType, ClampedHelperAddress, ClampedHelperLabel, ClampedHelperIndex, ClampedHelperWide, ClampedHelperSum, ClampedHelperFound, ClampedHelperPointer, ClampedCall, ClampedOtherCall
};

struct ClampedShape {
    std::uint32_t privateHigh = 0x70000000u;
    std::uint32_t sharedHigh = 0x80000000u;
    std::uint32_t boundsError = 0u;
    std::uint32_t shift = 32u;
    std::uint32_t minimumOf = ClampedValue;
    bool minimumBelow = true;
    bool inactive = false;
    bool afterMerge = false;
    bool enteredAgain = false;
    bool bytes = false;
    bool otherCaller = false;
};

void ClampedStore(ScanWords& m, const ClampedShape& shape) {
    m.Op(spv::OpTypeFunction, {ClampedLookupType, IdUlong, IdUlong, IdUint, IdUint});
    m.Op(spv::OpTypeFunction, {ClampedHelperType, IdVoid, IdUlong});
    m.Op(spv::OpConstant, {IdUint, ClampedPrivate, shape.privateHigh});
    m.Op(spv::OpConstant, {IdUint, ClampedShared, shape.sharedHigh});
    m.Op(spv::OpConstant, {IdUint, ClampedBounds, shape.privateHigh + shape.sharedHigh + shape.boundsError});
    m.Op(spv::OpConstant, {IdUint, ClampedShift, shape.shift});
    m.Op(spv::OpLoad, {IdUint, ClampedValue, IdPointer});
    m.Op(spv::OpLoad, {IdUint, ClampedLow, IdPointer});
    m.Op(spv::OpINotEqual, {IdBool, ClampedActive, ClampedLow, IdOne});
    m.Op(shape.minimumBelow ? spv::OpULessThan : spv::OpUGreaterThan, {IdBool, ClampedBelow, ClampedPrivate, shape.minimumOf});
    m.Op(spv::OpSelect, {IdUint, ClampedMinimum, ClampedBelow, ClampedPrivate, shape.minimumOf});
    m.Op(spv::OpUGreaterThan, {IdBool, ClampedAbove, ClampedShared, ClampedValue});
    m.Op(spv::OpSelect, {IdUint, ClampedMaximum, ClampedAbove, ClampedShared, ClampedValue});
    m.Op(spv::OpIAdd, {IdUint, ClampedSum, ClampedBounds, ClampedValue});
    m.Op(spv::OpISub, {IdUint, ClampedLess, ClampedSum, ClampedMinimum});
    m.Op(spv::OpISub, {IdUint, ClampedMedian, ClampedLess, ClampedMaximum});
    m.Op(spv::OpSelect, {IdUint, ClampedHigh, ClampedActive, ClampedMedian, ClampedValue});
    if (!shape.enteredAgain) m.Op(spv::OpSelectionMerge, {ClampedMerge, spv::SelectionControlMaskNone});
    if (shape.inactive) m.Op(spv::OpBranchConditional, {ClampedActive, ClampedMerge, ClampedWrite});
    else m.Op(spv::OpBranchConditional, {ClampedActive, ClampedWrite, ClampedMerge});
    const auto store = [&] {
        m.Op(spv::OpUConvert, {IdUlong, ClampedWideLow, ClampedLow});
        m.Op(spv::OpUConvert, {IdUlong, ClampedWideHigh, ClampedHigh});
        m.Op(spv::OpShiftLeftLogical, {IdUlong, ClampedShifted, ClampedWideHigh, ClampedShift});
        m.Op(spv::OpBitwiseOr, {IdUlong, ClampedAddress, ClampedWideLow, ClampedShifted});
        if (shape.bytes) {
            m.Op(spv::OpFunctionCall, {IdVoid, ClampedCall, ClampedHelper, ClampedAddress});
            return;
        }
        m.Op(spv::OpFunctionCall, {IdUlong, ClampedFound, ClampedLookup, ClampedAddress, IdOne, IdOne});
        m.Op(spv::OpConvertUToPtr, {IdUintPointer, ClampedPointer, ClampedFound});
        m.Op(spv::OpStore, {ClampedPointer, IdOne});
    };
    m.Op(spv::OpLabel, {ClampedWrite});
    if (!shape.afterMerge) store();
    m.Op(spv::OpBranch, {ClampedMerge});
    m.Op(spv::OpLabel, {ClampedMerge});
    if (shape.afterMerge) store();
    if (shape.otherCaller) m.Op(spv::OpFunctionCall, {IdVoid, ClampedOtherCall, ClampedHelper, IdAddress});
    if (shape.enteredAgain) {
        m.Op(spv::OpBranch, {ClampedWrite});
        m.Op(spv::OpLabel, {ClampedOtherCall});
    }
}

void ClampedFunctions(ScanWords& m) {
    m.Op(spv::OpFunction, {IdUlong, ClampedLookup, spv::FunctionControlMaskNone, ClampedLookupType});
    m.Op(spv::OpFunctionParameter, {IdUlong, ClampedLookupAddress});
    m.Op(spv::OpFunctionParameter, {IdUint, ClampedLookupBytes});
    m.Op(spv::OpFunctionParameter, {IdUint, ClampedLookupSite});
    m.Op(spv::OpLabel, {ClampedLookupLabel});
    m.Op(spv::OpReturnValue, {ClampedLookupAddress});
    m.Op(spv::OpFunctionEnd, {});
    m.Op(spv::OpFunction, {IdVoid, ClampedHelper, spv::FunctionControlMaskNone, ClampedHelperType});
    m.Op(spv::OpFunctionParameter, {IdUlong, ClampedHelperAddress});
    m.Op(spv::OpLabel, {ClampedHelperLabel});
    m.Op(spv::OpLoad, {IdUint, ClampedHelperIndex, IdPointer});
    m.Op(spv::OpUConvert, {IdUlong, ClampedHelperWide, ClampedHelperIndex});
    m.Op(spv::OpIAdd, {IdUlong, ClampedHelperSum, ClampedHelperAddress, ClampedHelperWide});
    m.Op(spv::OpFunctionCall, {IdUlong, ClampedHelperFound, ClampedLookup, ClampedHelperSum, IdOne, IdOne});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, ClampedHelperPointer, ClampedHelperFound});
    m.Op(spv::OpStore, {ClampedHelperPointer, IdOne});
    m.Op(spv::OpReturn, {});
    m.Op(spv::OpFunctionEnd, {});
}

void RunClampedStoreScanTests() {
    using AgcDriver::Graphics::Require;
    const auto stores = [](const ClampedShape& shape, bool guestStore = false) {
        return ScanStores([&](ScanWords& m) {
            ClampedStore(m, shape);
            if (guestStore) m.Op(spv::OpStore, {IdPointer, IdOne});
        }, shape.bytes || shape.otherCaller ? std::function<void(ScanWords&)>(ClampedFunctions) : [](ScanWords& m) {
            ScanWords both;
            ClampedFunctions(both);
            std::size_t helper = 0;
            for (std::size_t at = 0; at < both.words.size(); at += both.words[at] >> 16u) {
                if ((both.words[at] & 0xffffu) == spv::OpFunction && both.words[at + 2u] == ClampedHelper) helper = at;
            }
            m.words.insert(m.words.end(), both.words.begin(), both.words.begin() + static_cast<std::ptrdiff_t>(helper));
        });
    };
    Require(!stores({}), "store scan: a store whose high address word is clamped between the private and the shared aperture was taken for a guest store");
    Require(!stores({.bytes = true}), "store scan: a byte store through a helper whose only caller passes a clamped address was taken for a guest store");
    Require(stores({}, true), "store scan: a guest store next to a clamped one was missed");
    Require(stores({.bytes = true, .otherCaller = true}), "store scan: a guest store through a helper that a clamped store also calls was missed");
    Require(stores({.boundsError = 1u}), "store scan: a sum that is not the median of its three terms was taken for a clamped address");
    Require(stores({.minimumOf = ClampedLow}), "store scan: a minimum of another value was taken for a clamped address");
    Require(stores({.minimumBelow = false}), "store scan: two maxima were taken for a clamped address");
    Require(stores({.privateHigh = 0x80000000u, .sharedHigh = 0x70000000u}), "store scan: crossed bounds were taken for a clamped address");
    Require(stores({.privateHigh = 0xffffu}), "store scan: an address clamped to a range that begins in guest memory was taken for one outside it");
    Require(!stores({.privateHigh = 0x10000u}), "store scan: an address clamped to a range right past guest memory was taken for one inside it");
    Require(stores({.shift = 8u}), "store scan: a clamped word that is not the high address word was taken for one");
    Require(stores({.inactive = true}), "store scan: the store of the lanes whose address is not clamped was missed");
    Require(stores({.afterMerge = true}), "store scan: a store reached by lanes whose address is not clamped was missed");
    Require(stores({.enteredAgain = true}), "store scan: a block that a later block also enters was taken for one that only lanes with a clamped address reach");
}

void LockTableUpdate(ScanWords& m, std::uint32_t firstSpecId, bool maskedSlot = true) {
    m.Op(spv::OpDecorate, {IdBody, spv::DecorationSpecId, firstSpecId});
    m.Op(spv::OpDecorate, {IdBody + 1u, spv::DecorationSpecId, firstSpecId + 1u});
    m.Op(spv::OpSpecConstant, {IdUint, IdBody, 0u});
    m.Op(spv::OpSpecConstant, {IdUint, IdBody + 1u, 0u});
    m.Op(spv::OpConstant, {IdUint, IdBody + 12u, 32u});
    m.Op(spv::OpConstant, {IdUint, IdBody + 13u, 2u});
    m.Op(spv::OpConstant, {IdUint, IdBody + 14u, ShaderRecompiler::RuntimeAbi::AtomicLockCount - 1u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 2u, IdBody});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 3u, IdBody + 1u});
    m.Op(spv::OpShiftLeftLogical, {IdUlong, IdBody + 4u, IdBody + 3u, IdBody + 12u});
    m.Op(spv::OpBitwiseOr, {IdUlong, IdBody + 5u, IdBody + 2u, IdBody + 4u});
    m.Op(spv::OpLoad, {IdUint, IdBody + 16u, IdPointer});
    m.Op(spv::OpBitwiseAnd, {IdUint, IdBody + 15u, IdBody + 16u, IdBody + 14u});
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 6u, maskedSlot ? IdBody + 15u : IdBody + 16u});
    m.Op(spv::OpShiftLeftLogical, {IdUlong, IdBody + 7u, IdBody + 6u, IdBody + 13u});
    m.Op(spv::OpIAdd, {IdUlong, IdBody + 8u, IdBody + 5u, IdBody + 7u});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, IdBody + 9u, IdBody + 8u});
    m.Op(spv::OpAtomicCompareExchange, {IdUint, IdBody + 10u, IdBody + 9u, IdDeviceScope, IdNoSemantics, IdNoSemantics, IdOne, IdNoSemantics});
    m.Op(spv::OpAtomicExchange, {IdUint, IdBody + 11u, IdBody + 9u, IdDeviceScope, IdNoSemantics, IdNoSemantics});
}

void LockTableBaseStore(ScanWords& m) {
    LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase);
    m.Op(spv::OpUConvert, {IdUlong, IdBody + 17u, IdBody + 16u});
    m.Op(spv::OpIAdd, {IdUlong, IdBody + 18u, IdBody + 5u, IdBody + 17u});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, IdBody + 19u, IdBody + 18u});
    m.Op(spv::OpStore, {IdBody + 19u, IdOne});
}

void LockTablePastEndStore(ScanWords& m) {
    LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase);
    m.Op(spv::OpConstant, {IdUlong, IdBody + 17u, ShaderRecompiler::RuntimeAbi::AtomicLockCount * 4u, 0u});
    m.Op(spv::OpIAdd, {IdUlong, IdBody + 18u, IdBody + 5u, IdBody + 17u});
    m.Op(spv::OpConvertUToPtr, {IdUintPointer, IdBody + 19u, IdBody + 18u});
    m.Op(spv::OpStore, {IdBody + 19u, IdOne});
}

bool TranslatedLockedImageAtomicStores(std::span<const std::uint32_t> setup, std::uint32_t coordinateRegister) {
    using namespace ShaderRecompiler;
    constexpr std::uint32_t Format32_32UInt = 62;
    constexpr std::uint32_t Type2D = 9;
    alignas(4096) static std::array<std::uint32_t, 512> texels{};
    const auto texelAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels.data()));
    const std::array<std::uint32_t, 16> userData{
        0u, 0u, 0u, 0u,
        0u, 0u, 0u, 0u,
        static_cast<std::uint32_t>(texelAddress >> 8u), static_cast<std::uint32_t>((texelAddress >> 40u) & 0xffu) | (Format32_32UInt << 20u) | (3u << 30u), 7u | (7u << 14u), 0xfacu | (Type2D << 28u),
        0u, 0u, 0u, 0u};
    std::vector<std::uint32_t> imageAtomic(setup.begin(), setup.end());
    imageAtomic.insert(imageAtomic.end(), {0xf03c0308u, 0x00020a00u | coordinateRegister, 0xbf810000u});
    const std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    const std::array<std::uint32_t, 6> capabilities{spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityShader};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x58000u, imageAtomic, 0, {}};
    request.context.waveSize = 32;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.fragmentShaderBarycentricEnabled = false;
    request.layout.pushConstantSizeBytes = 128;
    request.useCache = false;
    const auto result = Recompile(request);
    const auto lockWords = std::ranges::count_if(result.specialization, [](const PipelineSpecializationConstant& constant) { return PipelineSpecialization::IsAtomicLockTable(constant.id); });
    AgcDriver::Graphics::Require(lockWords == PipelineSpecialization::AtomicLockTableWords, "store scan: a 64-bit image atomic on a 32_32 image without 64-bit image atomics did not take the atomic lock table");
    return AgcDriver::Graphics::SpirvStoresThroughAddresses(result.spirv.Words());
}

void RunAddressStoreScanTests() {
    using AgcDriver::Graphics::Require;
    RunClampedStoreScanTests();
    Require(!ScanStores([](ScanWords& m) { StorePagesStore(m, {}); }), "store scan: marking a page of the driver's store page pool was taken for a guest store");
    Require(ScanStores([](ScanWords& m) { StorePagesStore(m, {.low = ShaderRecompiler::BdaAbi::StorePagesWord - 1u}); }), "store scan: a store whose low address word is not the store page pool's was taken for a mark in it");
    Require(ScanStores([](ScanWords& m) { StorePagesStore(m, {.high = ShaderRecompiler::BdaAbi::StorePagesWord}); }), "store scan: a store whose high address word is not the store page pool's was taken for a mark in it");
    Require(ScanStores([](ScanWords& m) { StorePagesStore(m, {.highShift = 31u}); }), "store scan: a store with a misplaced high pool word was taken for a mark in the store page pool");
    Require(ScanStores([](ScanWords& m) { StorePagesStore(m, {.highShiftAbove = 1u}); }), "store scan: a 64-bit shift of more than 32 was taken for 32");
    Require(ScanStores([](ScanWords& m) { StorePagesStore(m, {.highBuffer = IdBody + 2u}); }), "store scan: a store through words of two buffers was taken for a mark in the store page pool");
    Require(!ScanStores([](ScanWords& m) { HeapHeaderStore(m, ShaderRecompiler::BindlessImageAbi::HeaderBinding, true); }), "store scan: a store into the heap's miss ring, through the address in its header, was taken for a guest store");
    Require(ScanStores([](ScanWords& m) { HeapHeaderStore(m, ShaderRecompiler::BindlessImageAbi::HeaderBinding + 1u, true); }), "store scan: a store through an address read from another binding was taken for a heap header store");
    Require(ScanStores([](ScanWords& m) { HeapHeaderStore(m, ShaderRecompiler::BindlessImageAbi::HeaderBinding, false); }), "store scan: a store whose high address word is not from the heap header was taken for a heap header store");
    Require(ScanStores([](ScanWords& m) {
        HeapHeaderStore(m, ShaderRecompiler::BindlessImageAbi::HeaderBinding, true);
        m.Op(spv::OpStore, {IdPointer, IdOne});
    }), "store scan: a guest store next to a heap header store was missed");
    Require(!ScanStores([](ScanWords& m) { LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase); }), "store scan: taking and releasing an atomic lock table word was taken for a guest store");
    Require(ScanStores([](ScanWords& m) { LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase + ShaderRecompiler::PipelineSpecialization::AtomicLockTableWords); }), "store scan: atomics through an address from other specialization constants were taken for lock table updates");
    Require(ScanStores([](ScanWords& m) {
        LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase);
        m.Op(spv::OpStore, {IdPointer, IdOne});
    }), "store scan: a guest store under an atomic lock table lock was missed");
    Require(ScanStores([](ScanWords& m) { LockTableUpdate(m, ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase, false); }), "store scan: atomics through the lock table base plus an unmasked offset were taken for lock table updates");
    Require(ScanStores(LockTableBaseStore), "store scan: a store through the lock table base plus a guest address was taken for a lock table update");
    Require(ScanStores(LockTablePastEndStore), "store scan: a store through the lock table base plus a constant past the table's end was taken for a lock table update");
    const std::array<std::uint32_t, 2> constantTexel{0x7e100285u, 0x7e120280u};
    Require(!TranslatedLockedImageAtomicStores({}, 0u), "store scan: a translated 64-bit image atomic at a per-lane texel, done under an atomic lock table lock, was taken for a store through guest addresses");
    Require(!TranslatedLockedImageAtomicStores(constantTexel, 8u), "store scan: a translated 64-bit image atomic at a constant texel, done under an atomic lock table lock, was taken for a store through guest addresses");
    Require(!ScanStores([](ScanWords& m) { m.Op(spv::OpLoad, {IdUint, IdBody, IdPointer}); }), "store scan: a load through a physical pointer was taken for a store");
    Require(!ScanStores([](ScanWords& m) { m.Op(spv::OpAtomicLoad, {IdUint, IdBody, IdPointer, IdDeviceScope, IdNoSemantics}); }), "store scan: an atomic load was taken for a store");
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpStore, {IdPointer, IdOne}); }), "store scan: a store was missed");
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpAtomicStore, {IdPointer, IdDeviceScope, IdNoSemantics, IdOne}); }), "store scan: an atomic store was missed");
    for (const auto opcode : {spv::OpAtomicExchange, spv::OpAtomicIAdd, spv::OpAtomicISub, spv::OpAtomicSMin, spv::OpAtomicUMin, spv::OpAtomicSMax, spv::OpAtomicUMax, spv::OpAtomicAnd, spv::OpAtomicOr, spv::OpAtomicXor}) {
        Require(ScanStores([opcode](ScanWords& m) { m.Op(opcode, {IdUint, IdBody, IdPointer, IdDeviceScope, IdNoSemantics, IdOne}); }), "store scan: atomic opcode " + std::to_string(static_cast<std::uint32_t>(opcode)) + " was missed");
    }
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpAtomicIIncrement, {IdUint, IdBody, IdPointer, IdDeviceScope, IdNoSemantics}); }), "store scan: an atomic increment was missed");
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpAtomicCompareExchange, {IdUint, IdBody, IdPointer, IdDeviceScope, IdNoSemantics, IdNoSemantics, IdOne, IdOne}); }), "store scan: an atomic compare-exchange was missed");
    Require(ScanStores([](ScanWords& m) {
        m.Op(spv::OpConvertUToPtr, {IdPointerPointer, IdBody, IdAddress});
        m.Op(spv::OpLoad, {IdUintPointer, IdBody + 1u, IdBody});
        m.Op(spv::OpStore, {IdBody + 1u, IdOne});
    }), "store scan: a store through a pointer loaded from guest memory was missed");
    Require(ScanStores([](ScanWords& m) {
        m.Op(spv::OpSelect, {IdUintPointer, IdBody, IdTrue, IdPointer, IdPointer});
        m.Op(spv::OpStore, {IdBody, IdOne});
    }), "store scan: a store through a selected pointer was missed");
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpFunctionCall, {IdVoid, IdBody, IdHelper, IdPointer}); }, [](ScanWords& m) {
        m.Op(spv::OpFunction, {IdVoid, IdHelper, spv::FunctionControlMaskNone, IdFunctionUintPointer});
        m.Op(spv::OpFunctionParameter, {IdUintPointer, IdHelperParameter});
        m.Op(spv::OpLabel, {IdHelperLabel});
        m.Op(spv::OpStore, {IdHelperParameter, IdOne});
        m.Op(spv::OpReturn, {});
        m.Op(spv::OpFunctionEnd, {});
    }), "store scan: a store through a pointer parameter of a called function was missed");
    Require(!ScanStores([](ScanWords& m) {
        m.Op(spv::OpVariable, {IdPointerFunction, IdBody, spv::StorageClassFunction});
        m.Op(spv::OpCopyMemory, {IdBody, IdPointer});
    }), "store scan: a copy out of guest memory was taken for a store");
    Require(ScanStores([](ScanWords& m) {
        m.Op(spv::OpVariable, {IdPointerFunction, IdBody, spv::StorageClassFunction});
        m.Op(spv::OpCopyMemory, {IdPointer, IdBody});
    }), "store scan: a copy into guest memory was missed");
    Require(ScanStores([](ScanWords& m) {
        m.Op(spv::OpConvertUToPtr, {IdUntypedPointer, IdBody, IdAddress});
        m.Op(spv::OpStore, {IdBody, IdOne});
    }), "store scan: a store through an untyped physical pointer was missed");
    Require(ScanStores([](ScanWords& m) {
        m.Op(spv::OpConvertUToPtr, {IdFloatPointer, IdBody, IdAddress});
        m.Op(spv::OpExtInst, {IdFloat, IdBody + 1u, IdGlsl, GLSLstd450Modf, IdFloatOne, IdBody});
    }), "store scan: an extended instruction writing through a physical pointer was missed");
    Require(ScanStores([](ScanWords& m) { m.Op(spv::OpCooperativeMatrixStoreKHR, {IdPointer, IdOne, IdNoSemantics}); }), "store scan: a cooperative matrix store was missed");
}


template<typename TAction>
void reject(TAction action, const char* expected) {
    try { action(); }
    catch (const std::runtime_error& error) {
        AgcDriver::Graphics::Require(std::string(error.what()).find(expected) != std::string::npos, std::string("unexpected contract error: ") + error.what());
        return;
    }
    throw std::runtime_error(std::string("missing contract rejection: ") + expected);
}

std::uint32_t CallSites(const std::vector<std::uint32_t>& spirv, const char* name) {
    std::uint32_t function = 0;
    std::uint32_t calls = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        if (opcode == spv::OpName && std::strcmp(reinterpret_cast<const char*>(&spirv[at + 2u]), name) == 0) function = spirv[at + 1u];
        if (opcode == spv::OpFunctionCall && function != 0u && spirv[at + 3u] == function) ++calls;
    }
    return calls;
}

std::pair<std::uint32_t, std::uint32_t> LoopsKeptRolled(const std::vector<std::uint32_t>& spirv, const char* name) {
    std::uint32_t target = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        if ((spirv[at] & 0xffffu) == spv::OpName && std::strcmp(reinterpret_cast<const char*>(&spirv[at + 2u]), name) == 0) target = spirv[at + 1u];
    }
    std::uint32_t function = 0;
    std::uint32_t loops = 0;
    std::uint32_t kept = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        if (opcode == spv::OpFunction) function = spirv[at + 2u];
        if (opcode == spv::OpLoopMerge && target != 0u && function == target) {
            ++loops;
            if ((spirv[at + 3u] & spv::LoopControlDontUnrollMask) != 0u) ++kept;
        }
    }
    return {loops, kept};
}

std::optional<std::size_t> CallNesting(const std::vector<std::uint32_t>& spirv, const char* caller, const char* callee) {
    std::uint32_t callerId = 0;
    std::uint32_t calleeId = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        if ((spirv[at] & 0xffffu) != spv::OpName) continue;
        const auto* name = reinterpret_cast<const char*>(&spirv[at + 2u]);
        if (std::strcmp(name, caller) == 0) callerId = spirv[at + 1u];
        if (std::strcmp(name, callee) == 0) calleeId = spirv[at + 1u];
    }
    if (callerId == 0u || calleeId == 0u) return std::nullopt;
    std::optional<std::size_t> deepest;
    std::vector<std::uint32_t> merges;
    bool inside = false;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        if (opcode == spv::OpFunction) {
            inside = spirv[at + 2u] == callerId;
            merges.clear();
        }
        if (!inside) continue;
        if (opcode == spv::OpSelectionMerge || opcode == spv::OpLoopMerge) merges.push_back(spirv[at + 1u]);
        if (opcode == spv::OpLabel) {
            while (!merges.empty() && merges.back() == spirv[at + 1u]) merges.pop_back();
        }
        if (opcode == spv::OpFunctionCall && spirv[at + 3u] == calleeId) deepest = std::max(deepest.value_or(0u), merges.size());
    }
    return deepest;
}

std::optional<std::size_t> EntryCallNesting(const std::vector<std::uint32_t>& spirv, const char* callee) {
    std::uint32_t entry = 0;
    std::uint32_t calleeId = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        if (opcode == spv::OpEntryPoint) entry = spirv[at + 2u];
        if (opcode == spv::OpName && std::strcmp(reinterpret_cast<const char*>(&spirv[at + 2u]), callee) == 0) calleeId = spirv[at + 1u];
    }
    if (entry == 0u || calleeId == 0u) return std::nullopt;
    std::optional<std::size_t> deepest;
    std::vector<std::uint32_t> merges;
    bool inside = false;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        if (opcode == spv::OpFunction) {
            inside = spirv[at + 2u] == entry;
            merges.clear();
        }
        if (!inside) continue;
        if (opcode == spv::OpSelectionMerge || opcode == spv::OpLoopMerge) merges.push_back(spirv[at + 1u]);
        if (opcode == spv::OpLabel) {
            while (!merges.empty() && merges.back() == spirv[at + 1u]) merges.pop_back();
        }
        if (opcode == spv::OpFunctionCall && spirv[at + 3u] == calleeId) deepest = std::max(deepest.value_or(0u), merges.size());
    }
    return deepest;
}

bool ReturnsBeforeCall(const std::vector<std::uint32_t>& spirv, const char* caller, const char* callee) {
    std::uint32_t callerId = 0;
    std::uint32_t calleeId = 0;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::unordered_set<std::uint32_t> structs;
    std::unordered_map<std::uint32_t, std::uint32_t> lastConstituents;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        const auto words = spirv[at] >> 16u;
        if (opcode == spv::OpName) {
            const auto* name = reinterpret_cast<const char*>(&spirv[at + 2u]);
            if (std::strcmp(name, caller) == 0) callerId = spirv[at + 1u];
            if (std::strcmp(name, callee) == 0) calleeId = spirv[at + 1u];
        }
        if (opcode == spv::OpConstant && words == 4u) constants[spirv[at + 2u]] = spirv[at + 3u];
        if (opcode == spv::OpTypeStruct) structs.insert(spirv[at + 1u]);
        if (opcode == spv::OpConstantComposite && words > 3u && structs.contains(spirv[at + 1u])) lastConstituents[spirv[at + 2u]] = spirv[at + words - 1u];
    }
    const auto stopsInvocation = [&](std::uint32_t value) {
        const auto last = lastConstituents.find(value);
        if (last == lastConstituents.end()) return false;
        const auto flag = constants.find(last->second);
        return flag != constants.end() && flag->second != 0u;
    };
    struct Block {
        std::vector<std::uint32_t> successors;
        bool calls = false;
        bool returns = false;
    };
    std::unordered_map<std::uint32_t, Block> blocks;
    std::uint32_t entry = 0;
    std::uint32_t label = 0;
    bool inside = false;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) {
        const auto opcode = spirv[at] & 0xffffu;
        const auto words = spirv[at] >> 16u;
        if (opcode == spv::OpFunction) inside = spirv[at + 2u] == callerId;
        if (!inside) continue;
        if (opcode == spv::OpLabel) {
            label = spirv[at + 1u];
            if (entry == 0u) entry = label;
        }
        auto& block = blocks[label];
        if (opcode == spv::OpFunctionCall && spirv[at + 3u] == calleeId) block.calls = true;
        if (opcode == spv::OpBranch) block.successors.push_back(spirv[at + 1u]);
        if (opcode == spv::OpBranchConditional) block.successors.insert(block.successors.end(), {spirv[at + 2u], spirv[at + 3u]});
        if (opcode == spv::OpSwitch) {
            block.successors.push_back(spirv[at + 2u]);
            for (std::size_t target = 4; target < words; target += 2u) block.successors.push_back(spirv[at + target]);
        }
        if (opcode == spv::OpReturn || opcode == spv::OpKill || opcode == spv::OpTerminateInvocation || opcode == spv::OpUnreachable) block.returns = true;
        if (opcode == spv::OpReturnValue) block.returns = !stopsInvocation(spirv[at + 1u]);
    }
    if (entry == 0u || calleeId == 0u) return true;
    std::vector<std::uint32_t> pending{entry};
    std::unordered_set<std::uint32_t> seen{entry};
    while (!pending.empty()) {
        const auto& block = blocks[pending.back()];
        pending.pop_back();
        if (block.calls) continue;
        if (block.returns) return true;
        for (const auto next : block.successors) {
            if (seen.insert(next).second) pending.push_back(next);
        }
    }
    return false;
}

}

void RunBdaContractTests() {
    using namespace ShaderRecompiler;
    using AgcDriver::Graphics::SpirvStoresThroughAddresses;
    RunAddressStoreScanTests();
    RunFaultReportScanTests();
    AgcDriver::Graphics::Require(!SpirvStoresThroughAddresses(MakeBdaTestShader(0x1000, 32)), "a BDA read was taken for a store through an address");
    AgcDriver::Graphics::Require(!SpirvStoresThroughAddresses(MakeBdaDwordReadTestShader(0x1000, 4, false, false)), "BDA dword reads were taken for a store through an address");
    AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(MakeBdaStoreTestShader(0x1000, 7, 32, false)), "a BDA store was not seen");
    AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(MakeBdaWriteTestShader(0x1000, 7, 32, false)), "a BDA write was not seen");
    const std::array<std::uint32_t, 2> stored{7u, 9u};
    AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(MakeBdaDwordWriteTestShader(0x1000, static_cast<std::uint32_t>(stored.size()), stored.data())), "BDA dword writes were not seen");
    const std::array<std::uint32_t, 5> headerOnly{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u};
    AgcDriver::Graphics::Require(!SpirvStoresThroughAddresses(headerOnly), "a module without physical pointers was taken for one storing through addresses");
    const std::array<std::uint32_t, 2> truncated{spv::MagicNumber, 0u};
    AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(truncated), "an unreadable module was taken for one without stores");
    auto unparsed = MakeBdaStoreTestShader(0x1000, 7, 32, false);
    unparsed[5] |= 0xffff0000u;
    AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(unparsed), "a module with an instruction past its end was taken for one without stores");
    using AgcDriver::Graphics::SpirvFaultReportOnly;
    AgcDriver::Graphics::Require(SpirvFaultReportOnly(MakeBdaTestShader(0x1000, 32), 0, 1) && SpirvFaultReportOnly(MakeBdaDwordReadTestShader(0x1000, 4, false, false), 0, 1) && SpirvFaultReportOnly(MakeBdaFaultSequenceTestShader({BdaAbi::FaultReason::Unmapped, BdaAbi::FaultReason::Unaligned}), 0, 1), "a BDA read program, which writes only the fault report, was given a full fault buffer");
    AgcDriver::Graphics::Require(!SpirvFaultReportOnly(MakeBdaStoreTestShader(0x1000, 7, 32, false), 0, 1) && !SpirvFaultReportOnly(MakeBdaWriteTestShader(0x1000, 7, 32, false), 0, 1), "a BDA store program, which records written pages, was given a report-only fault buffer");
    AgcDriver::Graphics::Require(!SpirvFaultReportOnly(MakeBdaTestShader(0x1000, 32), 0, 3) && !SpirvFaultReportOnly(headerOnly, 0, 1) && !SpirvFaultReportOnly(truncated, 0, 1) && !SpirvFaultReportOnly(unparsed, 0, 1), "a module without the fault buffer, or one that cannot be read, was taken for a report-only one");
    const auto countOpArrayLength = [](std::span<const std::uint32_t> module) {
        std::uint32_t count = 0u;
        for (std::size_t at = 5u; at < module.size();) {
            const auto words = module[at] >> 16u;
            AgcDriver::Graphics::Require(words != 0u && at + words <= module.size(), "malformed shader while counting page-table length queries");
            if ((module[at] & 0xffffu) == spv::OpArrayLength) ++count;
            at += words;
        }
        return count;
    };
    AgcDriver::Graphics::Require(countOpArrayLength(MakeBdaTestShader(0x1000, 32)) == 1u, "every BDA lookup function validated the page-table header again");
    const std::array<std::uint32_t, 3> capabilities{spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess};
    const std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    SpirvTargetOptions target{0x00401000u, 0x00010300u, 32, BdaAbi::Version, capabilities, extensions};
    IrProgram program;
    program.Resources().stage = IrShaderStage::Compute;
    program.Info().usesDma = true;
    ValidateBdaTarget(program, target);
    const std::array<std::uint32_t, 2> wordCapabilities{spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses};
    const std::array<std::string_view, 1> wordExtensions{"SPV_KHR_physical_storage_buffer"};
    ValidateBdaTarget(program, SpirvTargetOptions{0x00401000u, 0x00010300u, 32, BdaAbi::Version, wordCapabilities, wordExtensions});
    const auto declaresBytes = [](const std::vector<std::uint32_t>& words) {
        for (std::size_t offset = 5; offset < words.size() && (words[offset] >> 16u) != 0u; offset += words[offset] >> 16u) {
            const auto opcode = words[offset] & 0xffffu;
            if (opcode == spv::OpCapability && words[offset + 1] == spv::CapabilityStorageBuffer8BitAccess) return true;
            if (opcode == spv::OpTypeInt && words[offset + 2] == 8u) return true;
        }
        return false;
    };
    for (const bool bytePointers : {true, false}) {
        SetBdaTestBytePointers(bytePointers);
        const std::array<std::pair<std::vector<std::uint32_t>, bool>, 4> shaders{{{MakeBdaTestShader(0x1001, 8), false}, {MakeBdaTestShader(0x1001, 16), false}, {MakeBdaStoreTestShader(0x1001, 7, 8, false), true}, {MakeBdaWriteTestShader(0x1001, 7, 32, true), true}}};
        for (const auto& [shader, stores] : shaders) {
            AgcDriver::Graphics::Require(declaresBytes(shader) == bytePointers, bytePointers ? "a BDA byte access did not use 8-bit pointers on a target with StorageBuffer8BitAccess" : "a BDA byte access declared 8-bit storage on a target without StorageBuffer8BitAccess");
            AgcDriver::Graphics::Require(SpirvStoresThroughAddresses(shader) == stores, "a BDA byte access was misread by the address store scan");
        }
    }
    const auto loadsAtomically = [](const std::vector<std::uint32_t>& words) {
        for (std::size_t offset = 5; offset < words.size() && (words[offset] >> 16u) != 0u; offset += words[offset] >> 16u) {
            if ((words[offset] & 0xffffu) == spv::OpAtomicLoad) return true;
        }
        return false;
    };
    for (const bool bytePointers : {true, false}) {
        SetBdaTestBytePointers(bytePointers);
        AgcDriver::Graphics::Require(loadsAtomically(MakeBdaTestShader(0x1001, 8)) == !bytePointers, bytePointers ? "a BDA read through an 8-bit pointer became atomic" : "a BDA byte read of a shared 32-bit word is not atomic");
    }
    SetBdaTestBytePointers(true);
    target.bdaAbiVersion = 0;
    reject([&] { ValidateBdaTarget(program, target); }, "ABI version");
    target.bdaAbiVersion = BdaAbi::Version;
    target.supportedCapabilities = {};
    reject([&] { ValidateBdaTarget(program, target); }, "capability");
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = {};
    reject([&] { ValidateBdaTarget(program, target); }, "extension");
    target.supportedExtensions = extensions;
    auto& block = program.CreateBlock();
    block.AppendInstruction(&program.CreateValue(IrOpcode::Barrier, IrType::Void));
    program.BlockOrder().push_back(&block);
    ValidateBdaTarget(program, target);
    AgcDriver::Graphics::Require(!BdaInvocationsMayStop(program), "a BDA program with barriers must keep its invocations running");
    for (const auto opcode : {IrOpcode::ReadLane, IrOpcode::WriteLane}) {
        IrProgram lanes;
        lanes.Resources().stage = IrShaderStage::Pixel;
        auto& laneBlock = lanes.CreateBlock();
        laneBlock.AppendInstruction(&lanes.CreateValue(opcode, IrType::U32));
        lanes.BlockOrder().push_back(&laneBlock);
        AgcDriver::Graphics::Require(!BdaInvocationsMayStop(lanes), std::string("a pixel program with ") + (opcode == IrOpcode::ReadLane ? "v_readlane" : "v_writelane") + " must keep its invocations running: a waterfall over a mask that holds a stopped lane never clears its bit");
    }
    IrProgram plain;
    plain.Resources().stage = IrShaderStage::Pixel;
    auto& plainBlock = plain.CreateBlock();
    plainBlock.AppendInstruction(&plain.CreateValue(IrOpcode::ReadFirstLane, IrType::U32));
    plain.BlockOrder().push_back(&plainBlock);
    AgcDriver::Graphics::Require(BdaInvocationsMayStop(plain), "a BDA program with only v_readfirstlane must still stop a faulting invocation");
    IrProgram computeLanes;
    computeLanes.Resources().stage = IrShaderStage::Compute;
    auto& computeBlock = computeLanes.CreateBlock();
    computeBlock.AppendInstruction(&computeLanes.CreateValue(IrOpcode::ReadLane, IrType::U32));
    computeLanes.BlockOrder().push_back(&computeBlock);
    AgcDriver::Graphics::Require(BdaInvocationsMayStop(computeLanes), "a compute program with v_readlane and no barrier must still stop a faulting invocation");
    program.Resources().stage = IrShaderStage::TessellationControl;
    ValidateBdaTarget(program, target);
    program.Resources().stage = IrShaderStage::Compute;
    RecompileRequest request{};
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.fragmentShaderBarycentricEnabled = false;
    const RequestSerializer serializer;
    const auto encoded = serializer.Serialize(request);
    const auto decoded = serializer.Deserialize(encoded);
    AgcDriver::Graphics::Require(decoded.request.target.bdaAbiVersion == BdaAbi::Version && decoded.request.target.supportedCapabilities.size() == capabilities.size() && decoded.request.target.supportedExtensions[1] == extensions[1], "BDA request serialization changed target contract");
    auto invalid = encoded;
    invalid[0] = invalid[0] == 'A' ? 'B' : 'A';
    reject([&] { static_cast<void>(serializer.Deserialize(invalid)); }, "request signature");
    reject([&] { static_cast<void>(serializer.Deserialize("NVNQQf////8=")); }, "serialization version");
    const auto ordered = [](std::initializer_list<BdaAbi::Range> ranges) { return BdaAbi::RangesOrdered(ranges.begin(), ranges.size()); };
    AgcDriver::Graphics::Require(ordered({}) && ordered({{0x1000, 0x2000, 1, 1, 0}, {0x2000, 0x2000, 1, 1, 0}, {0x2000, 0x3000, 1, 1, 0}, {0x4000, 0x5000, 1, 1, 0}}), "ascending BDA ranges were refused");
    AgcDriver::Graphics::Require(ordered({{0x1000, 0x3000, 1, 1, 0}, {0x2f00, 0x3100, 1, 1, 0}}), "BDA ranges ascending by begin and overlapping were refused");
    AgcDriver::Graphics::Require(!ordered({{0x4000, 0x5000, 1, 1, 0}, {0x1000, 0x2000, 1, 1, 0}}), "unsorted BDA ranges were accepted");
    for (const std::uint32_t bits : {8u, 16u, 32u}) {
        const auto shader = MakeBdaWriteTestShader(0x7fff1235fffdULL, 0xa1b2c3d4u, bits, false);
        const auto lookups = CallSites(shader, "get_bda_write_pointer");
        const auto loops = CallSites(shader, "write_bda_bytes");
        AgcDriver::Graphics::Require(loops == 1u && lookups == (bits == 32u ? 2u : 1u), "a runtime V# write of " + std::to_string(bits) + " bits has " + std::to_string(lookups) + " write lookups and " + std::to_string(loops) + " byte-loop calls, not its byte path through write_bda_bytes");
        const auto [byteLoops, rolled] = LoopsKeptRolled(shader, "write_bda_bytes");
        AgcDriver::Graphics::Require(byteLoops == 1u && rolled == 1u, "the byte loop of write_bda_bytes may be unrolled, which copies its write lookup once per byte");
    }
    for (const bool stops : {false, true}) {
        for (const bool coherent : {false, true}) {
            const auto shader = MakeBdaDwordReadTestShader(0x1000, 4, coherent, stops);
            const std::string span = std::string("read_bda_span") + (stops ? "_stop" : "") + (coherent ? "_coherent" : "");
            const std::string loader = coherent ? "load_bda_span_coherent" : "load_bda_span";
            const auto nesting = CallNesting(shader, span.c_str(), loader.c_str());
            AgcDriver::Graphics::Require(nesting.has_value(), "a four-dword BDA read has no call from " + span + " to " + loader);
            AgcDriver::Graphics::Require(*nesting == 0u, span + " calls " + loader + " inside a selection or loop; NVIDIA's Blackwell driver then gives the lanes that take the dword path the results of other lanes");
            AgcDriver::Graphics::Require(!ReturnsBeforeCall(shader, span.c_str(), loader.c_str()), span + " can return before it calls " + loader + " without stopping the invocation; every lane that enters it must reach that call, the only shape verified on NVIDIA's Blackwell driver");
        }
    }
    {
        std::uint32_t lookupFunctions = 0;
        for (const auto& shader : {MakeBdaDwordReadTestShader(0x1000, 4, false, false), MakeBdaWriteTestShader(0x7fff1235fffdULL, 0xa1b2c3d4u, 32u, false)}) {
            for (const char* lookup : {"get_bda_pointer", "probe_bda_pointer", "get_bda_write_pointer"}) {
                const auto [lookupLoops, rolled] = LoopsKeptRolled(shader, lookup);
                if (lookupLoops == 0u) continue;
                ++lookupFunctions;
                AgcDriver::Graphics::Require(lookupLoops == 2u && rolled == 1u, std::string(lookup) + " has " + std::to_string(lookupLoops) + " loops with " + std::to_string(rolled) + " kept rolled, not its single-pass exit loop kept rolled; unrolling it at every inlined call rematerializes the caller's derefs per call");
            }
        }
        AgcDriver::Graphics::Require(lookupFunctions >= 2u, "the BDA read and write test shaders define fewer than two lookup functions");
    }
    const std::array<std::uint32_t, 4> dwordValues{0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u};
    for (const std::uint32_t dwords : {2u, 3u, 4u}) {
        const auto shader = MakeBdaDwordWriteTestShader(0x7fff12340f82ULL, dwords, dwordValues.data());
        const auto lookups = CallSites(shader, "get_bda_write_pointer");
        const auto loops = CallSites(shader, "write_bda_bytes");
        AgcDriver::Graphics::Require(lookups == 2u && loops == 1u, "the dword-by-dword fallback of a " + std::to_string(dwords) + "-dword write has " + std::to_string(lookups) + " write lookups and " + std::to_string(loops) + " byte-loop calls, not one dword store looped over its dwords");
    }
    struct NarrowUsage {
        bool capability = false;
        bool extension = false;
        bool byteCapability = false;
        bool byteExtension = false;
        std::uint32_t types = 0;
        std::uint32_t loads = 0;
        std::uint32_t stores = 0;
        std::uint32_t byteStores = 0;
    };
    const auto narrowUsage = [](std::span<const std::uint32_t> module) {
        NarrowUsage usage;
        std::unordered_set<std::uint32_t> halfTypes;
        std::unordered_set<std::uint32_t> halfPointers;
        std::unordered_set<std::uint32_t> halfPointerValues;
        std::unordered_set<std::uint32_t> byteTypes;
        std::unordered_set<std::uint32_t> bytePointers;
        std::unordered_set<std::uint32_t> bytePointerValues;
        for (std::size_t at = 5u; at < module.size();) {
            const auto count = module[at] >> 16u;
            AgcDriver::Graphics::Require(count != 0u && at + count <= module.size(), "malformed shader while counting 16-bit storage access");
            const auto words = std::span(module).subspan(at, count);
            const auto op = static_cast<spv::Op>(words[0] & 0xffffu);
            if (op == spv::OpCapability && count == 2u && words[1] == spv::CapabilityStorageBuffer16BitAccess) usage.capability = true;
            if (op == spv::OpCapability && count == 2u && words[1] == spv::CapabilityStorageBuffer8BitAccess) usage.byteCapability = true;
            if (op == spv::OpExtension) {
                const auto bytes = std::as_bytes(words.subspan(1));
                const auto* text = reinterpret_cast<const char*>(bytes.data());
                const auto end = std::find(text, text + bytes.size(), '\0');
                if (end != text + bytes.size()) {
                    const std::string_view name(text, static_cast<std::size_t>(end - text));
                    if (name == "SPV_KHR_16bit_storage") usage.extension = true;
                    if (name == "SPV_KHR_8bit_storage") usage.byteExtension = true;
                }
            }
            if (op == spv::OpTypeInt && count == 4u && words[2] == 16u) {
                ++usage.types;
                halfTypes.insert(words[1]);
            }
            if (op == spv::OpTypeInt && count == 4u && words[2] == 8u) byteTypes.insert(words[1]);
            if (op == spv::OpTypePointer && count == 4u && words[2] == spv::StorageClassPhysicalStorageBuffer && halfTypes.contains(words[3])) halfPointers.insert(words[1]);
            if (op == spv::OpTypePointer && count == 4u && words[2] == spv::StorageClassPhysicalStorageBuffer && byteTypes.contains(words[3])) bytePointers.insert(words[1]);
            if (op == spv::OpConvertUToPtr && count >= 4u && halfPointers.contains(words[1])) halfPointerValues.insert(words[2]);
            if (op == spv::OpConvertUToPtr && count >= 4u && bytePointers.contains(words[1])) bytePointerValues.insert(words[2]);
            if (op == spv::OpLoad && count >= 4u && halfTypes.contains(words[1])) ++usage.loads;
            if (op == spv::OpStore && count >= 3u && halfPointerValues.contains(words[1])) ++usage.stores;
            if (op == spv::OpStore && count >= 3u && bytePointerValues.contains(words[1])) ++usage.byteStores;
            at += count;
        }
        return usage;
    };
    const auto baseline16 = narrowUsage(MakeBdaTestShader(0x7fff12340000ULL, 16));
    AgcDriver::Graphics::Require(!baseline16.capability && !baseline16.extension && baseline16.types == 0u && baseline16.loads == 0u && baseline16.stores == 0u, "a BDA shader without the 16-bit storage capability declared 16-bit storage accesses");
    const auto halfStore = MakeBdaStoreTestShader(0x7fff12340000ULL, 0xa1b2c3d4u, 16, false, true);
    const auto halfStoreUsage = narrowUsage(halfStore);
    const auto storeUsageText = [](const NarrowUsage& usage, const std::vector<std::uint32_t>& shader) {
        return std::string("cap=") + std::to_string(usage.capability) + " ext=" + std::to_string(usage.extension) + " byteCap=" + std::to_string(usage.byteCapability) + " byteExt=" + std::to_string(usage.byteExtension) + " types=" + std::to_string(usage.types) + " loads=" + std::to_string(usage.loads) + " stores=" + std::to_string(usage.stores) + " byteStores=" + std::to_string(usage.byteStores) + " probes=" + std::to_string(CallSites(shader, "probe_bda_write_pointer"));
    };
    AgcDriver::Graphics::Require(halfStoreUsage.capability && halfStoreUsage.extension && halfStoreUsage.types != 0u && halfStoreUsage.stores != 0u && CallSites(halfStore, "probe_bda_write_pointer") != 0u, "a 16-bit BDA store on a 16-bit storage target did not use a probed halfword store: " + storeUsageText(halfStoreUsage, halfStore));
    const auto twoAlignedStore = MakeBdaWriteTestShader(0x7fff12340002ULL, 0xa1b2c3d4u, 32, false, true);
    const auto twoAlignedUsage = narrowUsage(twoAlignedStore);
    AgcDriver::Graphics::Require(twoAlignedUsage.capability && twoAlignedUsage.extension && twoAlignedUsage.types != 0u && twoAlignedUsage.stores >= 2u && CallSites(twoAlignedStore, "probe_bda_write_pointer") != 0u, "a 2-byte-aligned 32-bit BDA store on a 16-bit storage target did not use probed halfword stores: " + storeUsageText(twoAlignedUsage, twoAlignedStore));
    const auto oddStore = MakeBdaWriteTestShader(0x7fff12340001ULL, 0xa1b2c3d4u, 32, false, true);
    const auto oddUsage = narrowUsage(oddStore);
    AgcDriver::Graphics::Require(oddUsage.capability && oddUsage.extension && oddUsage.types != 0u && oddUsage.stores >= 3u && oddUsage.byteStores >= 2u && oddUsage.byteCapability && oddUsage.byteExtension && CallSites(oddStore, "probe_bda_write_pointer") == 1u, "an odd 32-bit BDA store on a 16-bit storage target did not use one probed byte-halfword-byte sequence: " + storeUsageText(oddUsage, oddStore));
    const auto oddHalfStore = MakeBdaWriteTestShader(0x7fff12340001ULL, 0xa1b2c3d4u, 16, false, true);
    const auto oddHalfUsage = narrowUsage(oddHalfStore);
    AgcDriver::Graphics::Require(oddHalfUsage.capability && oddHalfUsage.extension && oddHalfUsage.types != 0u && oddHalfUsage.stores >= 1u && oddHalfUsage.byteStores >= 2u && oddHalfUsage.byteCapability && oddHalfUsage.byteExtension && CallSites(oddHalfStore, "probe_bda_write_pointer") == 1u, "an odd 16-bit BDA store on a 16-bit storage target did not use two probed byte stores: " + storeUsageText(oddHalfUsage, oddHalfStore));
    const auto halfRead = MakeBdaTestShader(0x7fff12340000ULL, 16, 0, true);
    const auto halfReadUsage = narrowUsage(halfRead);
    AgcDriver::Graphics::Require(halfReadUsage.capability && halfReadUsage.extension && halfReadUsage.types != 0u && halfReadUsage.loads != 0u && CallSites(halfRead, "probe_bda_pointer") != 0u, "a 16-bit BDA read on a 16-bit storage target did not use a probed halfword load");
    BdaAnchoredReadProgram anchoredHalf{};
    anchoredHalf.reads = {{0, 16, 1, 1}};
    anchoredHalf.storage16 = true;
    const auto anchoredHalfUsage = narrowUsage(MakeBdaAnchoredReadTestShader(anchoredHalf, true));
    AgcDriver::Graphics::Require(anchoredHalfUsage.capability && anchoredHalfUsage.extension && anchoredHalfUsage.types != 0u && anchoredHalfUsage.loads != 0u, "an anchored 16-bit BDA read on a 16-bit storage target did not use a halfword load");
    const auto oddHalfRead = MakeBdaTestShader(0x7fff12340001ULL, 16, 0, true);
    const auto oddHalfProbe = EntryCallNesting(oddHalfRead, "probe_bda_pointer");
    AgcDriver::Graphics::Require(oddHalfProbe.has_value() && *oddHalfProbe >= 1u, "an odd 16-bit BDA read probes the address before checking its parity");
    const auto bindlessHalfRead = MakeBdaTestShader(0x7fff12340000ULL, 16, 0, true, true);
    const auto halfUsage = narrowUsage(bindlessHalfRead);
    AgcDriver::Graphics::Require(halfUsage.loads != 0u, "a bindless 16-bit BDA read on a 16-bit storage target did not use a halfword load");
    std::uint32_t headerVariable = 0u;
    std::unordered_set<std::uint32_t> halfTypes;
    std::unordered_set<std::uint32_t> halfPointers;
    std::unordered_set<std::uint32_t> selects;
    std::unordered_set<std::uint32_t> headerAccess;
    std::uint32_t headerLoads = 0u;
    std::uint32_t selectedHalfAddresses = 0u;
    for (std::size_t at = 5u; at < bindlessHalfRead.size();) {
        const auto count = bindlessHalfRead[at] >> 16u;
        AgcDriver::Graphics::Require(count != 0u && at + count <= bindlessHalfRead.size(), "malformed shader while scanning bindless halfword reads");
        const auto words = std::span(bindlessHalfRead).subspan(at, count);
        const auto op = static_cast<spv::Op>(words[0] & 0xffffu);
        if (op == spv::OpDecorate && count == 4u && words[2] == spv::DecorationBinding && words[3] == BindlessImageAbi::HeaderBinding) headerVariable = words[1];
        if (op == spv::OpTypeInt && count == 4u && words[2] == 16u) halfTypes.insert(words[1]);
        if (op == spv::OpTypePointer && count == 4u && words[2] == spv::StorageClassPhysicalStorageBuffer && halfTypes.contains(words[3])) halfPointers.insert(words[1]);
        if (op == spv::OpSelect && count == 6u && headerVariable != 0u) selects.insert(words[2]);
        if (op == spv::OpAccessChain && count >= 4u && headerVariable != 0u && words[3] == headerVariable) headerAccess.insert(words[2]);
        if (op == spv::OpLoad && count >= 4u && headerAccess.contains(words[3])) ++headerLoads;
        if (op == spv::OpConvertUToPtr && count >= 4u && halfPointers.contains(words[1]) && selects.contains(words[3])) ++selectedHalfAddresses;
        at += count;
    }
    AgcDriver::Graphics::Require(headerLoads >= 2u && selectedHalfAddresses != 0u, "a bindless 16-bit BDA read did not load through the header fallback address");
    SetBdaTestBytePointers(false);
    const auto noByteHalfStore = MakeBdaStoreTestShader(0x7fff12340000ULL, 0xa1b2c3d4u, 16, false, true);
    const auto noByteHalfUsage = narrowUsage(noByteHalfStore);
    AgcDriver::Graphics::Require(!noByteHalfUsage.capability && !noByteHalfUsage.extension && noByteHalfUsage.types == 0u && noByteHalfUsage.stores == 0u && !noByteHalfUsage.byteStores && !noByteHalfUsage.byteCapability && !noByteHalfUsage.byteExtension && CallSites(noByteHalfStore, "write_bda_bytes") != 0u, "a 16-bit BDA store on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteHalfUsage, noByteHalfStore));
    const auto noByteTwoAlignedStore = MakeBdaWriteTestShader(0x7fff12340002ULL, 0xa1b2c3d4u, 32, false, true);
    const auto noByteTwoAlignedUsage = narrowUsage(noByteTwoAlignedStore);
    AgcDriver::Graphics::Require(!noByteTwoAlignedUsage.capability && !noByteTwoAlignedUsage.extension && noByteTwoAlignedUsage.types == 0u && noByteTwoAlignedUsage.stores == 0u && !noByteTwoAlignedUsage.byteStores && !noByteTwoAlignedUsage.byteCapability && !noByteTwoAlignedUsage.byteExtension && CallSites(noByteTwoAlignedStore, "write_bda_bytes") != 0u, "a 2-byte-aligned 32-bit BDA store on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteTwoAlignedUsage, noByteTwoAlignedStore));
    const auto noByteOddStore = MakeBdaWriteTestShader(0x7fff12340001ULL, 0xa1b2c3d4u, 32, false, true);
    const auto noByteOddUsage = narrowUsage(noByteOddStore);
    AgcDriver::Graphics::Require(!noByteOddUsage.capability && !noByteOddUsage.extension && noByteOddUsage.types == 0u && noByteOddUsage.stores == 0u && !noByteOddUsage.byteStores && !noByteOddUsage.byteCapability && !noByteOddUsage.byteExtension && CallSites(noByteOddStore, "write_bda_bytes") != 0u, "an odd 32-bit BDA store on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteOddUsage, noByteOddStore));
    const auto noByteOddHalfStore = MakeBdaWriteTestShader(0x7fff12340001ULL, 0xa1b2c3d4u, 16, false, true);
    const auto noByteOddHalfUsage = narrowUsage(noByteOddHalfStore);
    AgcDriver::Graphics::Require(!noByteOddHalfUsage.capability && !noByteOddHalfUsage.extension && noByteOddHalfUsage.types == 0u && noByteOddHalfUsage.stores == 0u && !noByteOddHalfUsage.byteStores && !noByteOddHalfUsage.byteCapability && !noByteOddHalfUsage.byteExtension && CallSites(noByteOddHalfStore, "write_bda_bytes") != 0u, "an odd 16-bit BDA store on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteOddHalfUsage, noByteOddHalfStore));
    const auto noByteHalfRead = MakeBdaTestShader(0x7fff12340000ULL, 16, 0, true);
    const auto noByteHalfReadUsage = narrowUsage(noByteHalfRead);
    AgcDriver::Graphics::Require(!noByteHalfReadUsage.capability && !noByteHalfReadUsage.extension && noByteHalfReadUsage.types == 0u && noByteHalfReadUsage.loads == 0u && !noByteHalfReadUsage.byteCapability && !noByteHalfReadUsage.byteExtension && loadsAtomically(noByteHalfRead), "a 16-bit BDA read on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteHalfReadUsage, noByteHalfRead));
    const auto noByteOddRead = MakeBdaTestShader(0x7fff12340001ULL, 16, 0, true);
    const auto noByteOddReadUsage = narrowUsage(noByteOddRead);
    AgcDriver::Graphics::Require(!noByteOddReadUsage.capability && !noByteOddReadUsage.extension && noByteOddReadUsage.types == 0u && noByteOddReadUsage.loads == 0u && !noByteOddReadUsage.byteCapability && !noByteOddReadUsage.byteExtension && loadsAtomically(noByteOddRead), "an odd 16-bit BDA read on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteOddReadUsage, noByteOddRead));
    const auto noByteAnchored = MakeBdaAnchoredReadTestShader(anchoredHalf, true);
    const auto noByteAnchoredUsage = narrowUsage(noByteAnchored);
    AgcDriver::Graphics::Require(!noByteAnchoredUsage.capability && !noByteAnchoredUsage.extension && noByteAnchoredUsage.types == 0u && noByteAnchoredUsage.loads == 0u && !noByteAnchoredUsage.byteCapability && !noByteAnchoredUsage.byteExtension && loadsAtomically(noByteAnchored), "an anchored 16-bit BDA read on a target with 16-bit storage and without 8-bit storage left the word-atomic byte path: " + storeUsageText(noByteAnchoredUsage, noByteAnchored));
    SetBdaTestBytePointers(true);
}
