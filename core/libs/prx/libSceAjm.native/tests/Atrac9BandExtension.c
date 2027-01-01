#include "libatrac9.h"
#include <stdlib.h>
#include <string.h>

enum
{
    FrameBytes = 192,
    FrameSamples = 256,
    MinBandCount = 3,
    ScaleFactor = 20,
    SpectrumBits = 600
};

static void WriteBits(unsigned char* data, int* position, int value, int width)
{
    for (int bit = width - 1; bit >= 0; --bit)
    {
        int offset = (*position)++;
        data[offset / 8] |= (unsigned char)(((value >> bit) & 1) << (7 - offset % 8));
    }
}

static void WriteBandParams(unsigned char* frame, int* position, int bandCount)
{
    WriteBits(frame, position, 0, 2);
    WriteBits(frame, position, bandCount - MinBandCount, 4);
    WriteBits(frame, position, 1, 1);
    WriteBits(frame, position, bandCount - MinBandCount, 4);
    WriteBits(frame, position, 0, 8);
    WriteBits(frame, position, 30, 6);
    WriteBits(frame, position, 31, 5);
    WriteBits(frame, position, 31, 5);
    WriteBits(frame, position, 0, 5);
}

static void WriteSpectrum(unsigned char* frame, int* position, int quantUnits)
{
    WriteBits(frame, position, 1, 2);
    WriteBits(frame, position, 3, 2);
    for (int unit = 0; unit < quantUnits; ++unit) WriteBits(frame, position, ScaleFactor, 5);
    for (int bit = 0; bit < SpectrumBits; ++bit) WriteBits(frame, position, bit % 3 == 0, 1);
}

static int DecodeStatus(int bandCount, int quantUnits, int extensionData)
{
    unsigned char config[ATRAC9_CONFIG_DATA_SIZE] = {0xFE, 0x70, 0x17, 0xE0};
    unsigned char frame[FrameBytes] = {0};
    int position = 0;
    WriteBandParams(frame, &position, bandCount);
    WriteBits(frame, &position, extensionData, 1);
    if (extensionData)
    {
        WriteBits(frame, &position, 0, 2);
        WriteBits(frame, &position, 0, 5);
    }
    WriteSpectrum(frame, &position, quantUnits);

    short samples[FrameSamples] = {0};
    int bytesUsed = 0;
    void* decoder = Atrac9GetHandle();
    if (decoder == NULL || Atrac9InitDecoder(decoder, config) != 0) exit(EXIT_FAILURE);
    int status = Atrac9Decode(decoder, frame, FrameBytes, samples, &bytesUsed, 0);
    Atrac9ReleaseHandle(decoder);
    return status;
}

static void DecodeAfterBandsOfMode0(int explicitValues, short* samples)
{
    unsigned char config[ATRAC9_CONFIG_DATA_SIZE] = {0xFE, 0x70, 0x17, 0xE0};
    unsigned char first[FrameBytes] = {0};
    int position = 0;
    WriteBandParams(first, &position, 8);
    WriteBits(first, &position, 1, 1);
    WriteBits(first, &position, 0, 2);
    WriteBits(first, &position, 15, 5);
    WriteBits(first, &position, 31, 5);
    WriteBits(first, &position, 15, 4);
    WriteBits(first, &position, 7, 3);
    WriteBits(first, &position, 7, 3);
    WriteSpectrum(first, &position, 16);

    unsigned char second[FrameBytes] = {0};
    position = 0;
    WriteBandParams(second, &position, 8);
    WriteBits(second, &position, 1, 1);
    WriteBits(second, &position, 3, 2);
    WriteBits(second, &position, explicitValues ? 8 : 0, 5);
    if (explicitValues)
    {
        WriteBits(second, &position, 15, 4);
        WriteBits(second, &position, 15, 4);
    }
    WriteSpectrum(second, &position, 16);

    int bytesUsed = 0;
    void* decoder = Atrac9GetHandle();
    if (decoder == NULL || Atrac9InitDecoder(decoder, config) != 0) exit(EXIT_FAILURE);
    if (Atrac9Decode(decoder, first, FrameBytes, samples, &bytesUsed, 0) != 0) exit(EXIT_FAILURE);
    if (Atrac9Decode(decoder, second, FrameBytes, samples, &bytesUsed, 0) != 0) exit(EXIT_FAILURE);
    Atrac9ReleaseHandle(decoder);
}

int main(void)
{
    if (DecodeStatus(5, 13, 0) != 0 || DecodeStatus(10, 20, 0) != 0) return EXIT_FAILURE;
    if (DecodeStatus(4, 12, 0) != 0 || DecodeStatus(11, 21, 0) != 0) return EXIT_FAILURE;
    if (DecodeStatus(4, 12, 1) == 0 || DecodeStatus(11, 21, 1) == 0) return EXIT_FAILURE;

    short carried[FrameSamples] = {0};
    short clipped[FrameSamples] = {0};
    DecodeAfterBandsOfMode0(0, carried);
    DecodeAfterBandsOfMode0(1, clipped);
    if (memcmp(carried, clipped, sizeof(carried)) != 0) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
