#include "libatrac9.h"
#include <stdlib.h>

enum
{
    FrameBytes = 192,
    FrameSamples = 256,
    BlockBits = 336,
    GradientStartUnit = 20,
    GradientEndUnit = 31,
    GradientBoundary = 4,
    FiveBitScaleFactors = 7,
    LoudScaleFactor = 30,
    QuietScaleFactor = 7,
    QuantizationUnits = 10,
    Coefficient = 0x4000
};

static void WriteBits(unsigned char* data, int* position, int value, int width)
{
    for (int bit = width - 1; bit >= 0; --bit)
    {
        int offset = (*position)++;
        data[offset / 8] |= (unsigned char)(((value >> bit) & 1) << (7 - offset % 8));
    }
}

static void WriteLoudBlock(unsigned char* frame, int channel, int coefficient)
{
    int position = channel * BlockBits;
    WriteBits(frame, &position, 0, 9);
    WriteBits(frame, &position, GradientStartUnit, 6);
    WriteBits(frame, &position, GradientEndUnit - 1, 6);
    WriteBits(frame, &position, 0, 10);
    WriteBits(frame, &position, GradientBoundary, 4);
    WriteBits(frame, &position, 0, 1);
    WriteBits(frame, &position, FiveBitScaleFactors, 4);
    WriteBits(frame, &position, LoudScaleFactor, 5);
    for (int unit = 1; unit < QuantizationUnits; ++unit) WriteBits(frame, &position, QuietScaleFactor, 5);
    WriteBits(frame, &position, coefficient, 16);
}

int main(void)
{
    unsigned char config[ATRAC9_CONFIG_DATA_SIZE] = {0xFE, 0x72, 0x17, 0xE0};
    unsigned char frame[FrameBytes] = {0};
    WriteLoudBlock(frame, 0, 0);
    WriteLoudBlock(frame, 1, Coefficient);

    short samples[FrameSamples * 2] = {0};
    int bytesUsed = 0;
    void* decoder = Atrac9GetHandle();
    if (decoder == NULL || Atrac9InitDecoder(decoder, config) != 0) return EXIT_FAILURE;
    int status = Atrac9Decode(decoder, frame, FrameBytes, samples, &bytesUsed, 0);
    Atrac9ReleaseHandle(decoder);
    if (status != 0 || bytesUsed != 2 * BlockBits / 8) return EXIT_FAILURE;

    int loudest[2] = {0};
    for (int sample = 0; sample < FrameSamples * 2; ++sample)
    {
        int magnitude = abs(samples[sample]);
        if (magnitude > loudest[sample % 2]) loudest[sample % 2] = magnitude;
    }
    return loudest[0] == 0 && loudest[1] != 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
