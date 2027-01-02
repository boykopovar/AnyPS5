#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

void* APS5_VABI sceAjmBatchJobInlineBuffer_nid_disambig1(void* position, const void* data_input, size_t data_input_size, const void** batch_address);
void* APS5_VABI sceAjmBatchJobControlBufferRa_nid_disambig1(void* position, uint32_t instance, uint64_t flags, const void* sideband_input, size_t sideband_input_size, void* sideband_output, size_t sideband_output_size, void* return_address);
void* APS5_VABI sceAjmBatchJobRunSplitBufferRa_nid_disambig1(void* position, uint32_t instance, uint64_t flags, const AjmBuffer* input_buffers, size_t input_buffers_num, const AjmBuffer* output_buffers, size_t output_buffers_num, void* sideband_output, size_t sideband_output_size, void* return_address);
void* APS5_VABI sceAjmBatchJobRunBufferRa_nid_disambig1(void* position, uint32_t instance, uint64_t flags, const void* data_input, size_t data_input_size, void* data_output, size_t data_output_size, void* sideband_output, size_t sideband_output_size, void* return_address);
void* APS5_VABI sceAjmiBatchJobInlineBuffer_nid_no_patch(void* position, const void* data, std::size_t size, const void** address);
void* APS5_VABI sceAjmiBatchJobControlBufferRa_nid_no_patch(void* position, std::uint32_t instance, std::uint64_t flags, const void* sidebandInput, std::size_t sidebandInputSize, void* sidebandOutput, std::size_t sidebandOutputSize, void* returnAddress);
void* APS5_VABI sceAjmiBatchJobRunSplitBufferRa_nid_no_patch(void* position, std::uint32_t instance, std::uint64_t flags, const AjmBuffer* inputBuffers, std::size_t inputBuffersNum, const AjmBuffer* outputBuffers, std::size_t outputBuffersNum, void* sidebandOutput, std::size_t sidebandOutputSize, void* returnAddress);
void* APS5_VABI sceAjmiBatchJobRunBufferRa_nid_no_patch(void* position, std::uint32_t instance, std::uint64_t flags, const void* input, std::size_t inputSize, void* output, std::size_t outputSize, void* sideband, std::size_t sidebandSize, void* returnAddress);
int APS5_VABI sceAjmBatchCancel_nid_disambig1(uint32_t context, uint32_t batch);
int APS5_VABI sceAjmBatchErrorDump_nid_disambig1(const AjmBatchInfo* info, AjmBatchError* error);
int APS5_VABI sceAjmBatchStartBuffer_nid_disambig1(uint32_t context, const uint8_t* batch, uint32_t batch_size, int priority, AjmBatchError* error, uint32_t* batch_id);
int APS5_VABI sceAjmBatchWait_nid_disambig1(uint32_t context, uint32_t batch, uint32_t timeout, AjmBatchError* error);
int APS5_VABI sceAjmDecAt9ParseConfigData_nid_disambig1(const void* configData, AjmDecAt9ConfigDataInfo* configInfo);
int APS5_VABI sceAjmDecMp3ParseFrame_nid_disambig1(const uint8_t* stream, uint32_t streamSize, int parseOfl, AjmDecMp3ParseFrame* frame);
int APS5_VABI sceAjmFinalize_nid_disambig1(uint32_t context);
int APS5_VABI sceAjmInitialize_nid_disambig1(int64_t reserved, uint32_t* context);
int APS5_VABI sceAjmInstanceCreate_nid_disambig1(uint32_t context, uint32_t codec, uint64_t flags, uint32_t* instance);
int APS5_VABI sceAjmInstanceDestroy_nid_disambig1(uint32_t context, uint32_t instance);
int APS5_VABI sceAjmMemoryRegister_nid_disambig1(uint32_t context, void* ptr, size_t pages);
int APS5_VABI sceAjmMemoryUnregister_nid_disambig1(uint32_t context, void* ptr);
int APS5_VABI sceAjmModuleRegister_nid_disambig1(uint32_t context, uint32_t codec, int64_t reserved);
int APS5_VABI sceAjmModuleUnregister_nid_disambig1(uint32_t context, uint32_t codec);
const char* APS5_VABI sceAjmStrError_nid_disambig1(int error);

}
