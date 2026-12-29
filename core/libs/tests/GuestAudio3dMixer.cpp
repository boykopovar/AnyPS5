#include "Mixer.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

int main() {
    std::int16_t pcm[4] = {16384, -16384, 8192, -8192};
    Audio3dInternal::Source s{pcm, 2, 2, false, 1.0f, 0.0f};
    Require(Audio3dInternal::ReadSample(s, 0, 0) == 0.5f, "read sample frame 0 channel 0");
    Require(Audio3dInternal::ReadSample(s, 0, 1) == -0.5f, "read sample frame 0 channel 1");
    Require(Audio3dInternal::ReadSample(s, 1, 0) == 0.25f, "read sample frame 1 channel 0");
    Require(Audio3dInternal::ReadSample(s, 1, 1) == -0.25f, "read sample frame 1 channel 1");
    std::vector<std::int16_t> out;
    Audio3dInternal::MixFrame(&s, 1, 2, out);
    Require(out.size() == 4, "frame is granularity*2 samples");
    Require(out[0] == 16384 && out[1] == -16384, "centered stereo passes through");
    Require(out[2] == 8192 && out[3] == -8192, "centered stereo passes through the second frame");

    std::int16_t panned[2] = {10000, 20000};
    Audio3dInternal::Source hard_right{panned, 1, 2, false, 1.0f, 1.0f};
    std::vector<std::int16_t> panned_out;
    Audio3dInternal::MixFrame(&hard_right, 1, 1, panned_out);
    Require(panned_out.size() == 2 && panned_out[0] == 0 && panned_out[1] == 19999, "hard right keeps only the right channel");

    Audio3dInternal::Source half_left{panned, 1, 2, false, 1.0f, -0.5f};
    std::vector<std::int16_t> half_left_out;
    Audio3dInternal::MixFrame(&half_left, 1, 1, half_left_out);
    Require(half_left_out.size() == 2 && half_left_out[0] == 10000 && half_left_out[1] == 10000, "half left pan balances 1:2 source channels");

    Audio3dInternal::Source half_right_pan{panned, 1, 2, false, 1.0f, 0.5f};
    std::vector<std::int16_t> half_right_pan_out;
    Audio3dInternal::MixFrame(&half_right_pan, 1, 1, half_right_pan_out);
    Require(half_right_pan_out.size() == 2 && half_right_pan_out[0] == 5000 && half_right_pan_out[1] == 19999, "half right pan attenuates left channel");

    float floats[2] = {0.5f, -0.5f};
    Audio3dInternal::Source float_source{floats, 1, 2, true, 1.0f, 0.0f};
    Require(Audio3dInternal::ReadSample(float_source, 0, 0) == 0.5f, "read float sample frame 0 channel 0");
    Require(Audio3dInternal::ReadSample(float_source, 0, 1) == -0.5f, "read float sample frame 0 channel 1");
    std::vector<std::int16_t> float_out;
    Audio3dInternal::MixFrame(&float_source, 1, 1, float_out);
    Require(float_out.size() == 2 && float_out[0] == 16384 && float_out[1] == -16384, "float samples are converted");

    std::int16_t mono[1] = {10000};
    Audio3dInternal::Source mono_source{mono, 1, 1, false, 1.0f, 0.0f};
    std::vector<std::int16_t> mono_out;
    Audio3dInternal::MixFrame(&mono_source, 1, 1, mono_out);
    Require(mono_out.size() == 2 && mono_out[0] == 10000 && mono_out[1] == 10000, "centered mono is duplicated");

    std::vector<std::int16_t> short_out;
    Audio3dInternal::MixFrame(&mono_source, 1, 4, short_out);
    Require(short_out.size() == 8, "short frame keeps the full frame size");
    Require(short_out[0] == 10000 && short_out[1] == 10000, "short frame mixes the first sample");
    Require(short_out[2] == 0 && short_out[3] == 0 && short_out[4] == 0 && short_out[5] == 0 && short_out[6] == 0 && short_out[7] == 0, "short frame zero pads the tail");

    std::int16_t uneven_bed[14] = {1000, -1000, 2000, -2000, 3000, -3000, 4000, -4000,
                                   5000, -5000, 6000, -6000, 7000, -7000};
    float uneven_object[3] = {0.25f, -0.5f, 0.75f};
    Audio3dInternal::Source uneven_sources[2] = {
        {uneven_bed, 7, 2, false, 1.0f, 0.0f},
        {uneven_object, 3, 1, true, 1.0f, 0.0f},
    };
    std::vector<std::int16_t> uneven_out;
    Audio3dInternal::MixFrame(uneven_sources, 2, 7, uneven_out);
    Require(uneven_out.size() == 14, "uneven sources retain the full bed frame size");
    Require(uneven_out[6] == uneven_bed[6] && uneven_out[7] == uneven_bed[7]
            && uneven_out[8] == uneven_bed[8] && uneven_out[9] == uneven_bed[9]
            && uneven_out[10] == uneven_bed[10] && uneven_out[11] == uneven_bed[11]
            && uneven_out[12] == uneven_bed[12] && uneven_out[13] == uneven_bed[13],
            "short object leaves the remaining bed frames unchanged");
    std::vector<std::int16_t> split_out;
    const std::uint32_t split_offsets[] = {0, 2, 5};
    const std::uint32_t split_lengths[] = {2, 3, 2};
    for (std::size_t split = 0; split < 3; ++split) {
        const std::uint32_t offset = split_offsets[split];
        const std::uint32_t length = split_lengths[split];
        const std::uint32_t object_offset = std::min(offset, 3u);
        Audio3dInternal::Source split_sources[2] = {
            {uneven_bed + offset * 2, 7 - offset, 2, false, 1.0f, 0.0f},
            {uneven_object + object_offset, 3 - object_offset, 1, true, 1.0f, 0.0f},
        };
        std::vector<std::int16_t> split_frame;
        Audio3dInternal::MixFrame(split_sources, 2, length, split_frame);
        split_out.insert(split_out.end(), split_frame.begin(), split_frame.end());
    }
    Require(split_out == uneven_out, "uneven source mix matches concatenated smaller block splits");

    std::int16_t loud[1] = {32767};
    Audio3dInternal::Source loud_source{loud, 1, 1, false, 1.0f, 0.0f};
    Audio3dInternal::Source loud_sources[2] = {loud_source, loud_source};
    std::vector<std::int16_t> loud_out;
    Audio3dInternal::MixFrame(loud_sources, 2, 1, loud_out);
    Require(loud_out.size() == 2 && loud_out[0] == 32767 && loud_out[1] == 32767, "sums above full scale clamp");

    std::int16_t loud_neg[1] = {-32768};
    Audio3dInternal::Source loud_neg_source{loud_neg, 1, 1, false, 1.0f, 0.0f};
    Audio3dInternal::Source loud_neg_sources[2] = {loud_neg_source, loud_neg_source};
    std::vector<std::int16_t> loud_neg_out;
    Audio3dInternal::MixFrame(loud_neg_sources, 2, 1, loud_neg_out);
    Require(loud_neg_out.size() == 2 && loud_neg_out[0] == -32767 && loud_neg_out[1] == -32767, "sums below negative full scale clamp");

    Audio3dInternal::Source out_of_range{panned, 1, 2, false, 1.0f, 2.0f};
    std::vector<std::int16_t> out_of_range_out;
    Audio3dInternal::MixFrame(&out_of_range, 1, 1, out_of_range_out);
    Require(out_of_range_out.size() == 2 && out_of_range_out[0] == 0 && out_of_range_out[1] == 19999, "out of range pan clamps");

    std::vector<std::int16_t> empty_out;
    Audio3dInternal::MixFrame(nullptr, 0, 2, empty_out);
    Require(empty_out.size() == 4 && empty_out[0] == 0 && empty_out[1] == 0 && empty_out[2] == 0 && empty_out[3] == 0, "no sources produce silence");

    std::int16_t skipped[2] = {10000, 10000};
    Audio3dInternal::Source null_samples{nullptr, 1, 2, false, 1.0f, 0.0f};
    Audio3dInternal::Source empty_samples{skipped, 0, 2, false, 1.0f, 0.0f};
    Audio3dInternal::Source skipped_sources[2] = {null_samples, empty_samples};
    std::vector<std::int16_t> skipped_out;
    Audio3dInternal::MixFrame(skipped_sources, 2, 1, skipped_out);
    Require(skipped_out.size() == 2 && skipped_out[0] == 0 && skipped_out[1] == 0, "null and empty sources are skipped");

    std::int16_t surround6[6] = {1000, 2000, 3000, 0, 4000, 5000};
    Audio3dInternal::Source surround6_source{surround6, 1, 6, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround6_out;
    Audio3dInternal::MixFrame(&surround6_source, 1, 1, surround6_out);
    Require(surround6_out.size() == 2 && surround6_out[0] == 5950 && surround6_out[1] == 7657,
            "6 channel downmix folds center and surrounds, dropping LFE");

    std::int16_t surround8[8] = {1000, 2000, 3000, 0, 4000, 5000, 6000, 7000};
    Audio3dInternal::Source surround8_source{surround8, 1, 8, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround8_out;
    Audio3dInternal::MixFrame(&surround8_source, 1, 1, surround8_out);
    Require(surround8_out.size() == 2 && surround8_out[0] == 10192 && surround8_out[1] == 12606,
            "8 channel downmix folds rear surrounds into stereo");

    const float left_weights[8] = {1.0f, 0.0f, Audio3dInternal::kSurroundFold, 0.0f,
                                   Audio3dInternal::kSurroundFold, 0.0f, Audio3dInternal::kSurroundFold, 0.0f};
    const float right_weights[8] = {0.0f, 1.0f, Audio3dInternal::kSurroundFold, 0.0f,
                                    0.0f, Audio3dInternal::kSurroundFold, 0.0f, Audio3dInternal::kSurroundFold};
    const std::uint32_t surround_channel_counts[2] = {6, 8};
    for (std::uint32_t channels : surround_channel_counts) {
        for (std::uint32_t channel = 0; channel < channels; ++channel) {
            std::int16_t isolated[8] = {};
            isolated[channel] = 16000;
            Audio3dInternal::Source isolated_source{isolated, 1, channels, false, 1.0f, 0.0f};
            std::vector<std::int16_t> isolated_out;
            Audio3dInternal::MixFrame(&isolated_source, 1, 1, isolated_out);
            const auto expected_left = static_cast<std::int16_t>(std::lround(16000.0f / 32768.0f * left_weights[channel] * 32767.0f));
            const auto expected_right = static_cast<std::int16_t>(std::lround(16000.0f / 32768.0f * right_weights[channel] * 32767.0f));
            Require(isolated_out.size() == 2 && isolated_out[0] == expected_left && isolated_out[1] == expected_right,
                    "isolated surround impulse follows the downmix matrix");
        }
    }

    std::int16_t surround24[48];
    for (int frame = 0; frame < 2; ++frame) {
        for (int channel = 0; channel < 24; ++channel) {
            surround24[frame * 24 + channel] = channel < 8 ? surround8[channel] : 20000;
        }
    }
    Audio3dInternal::Source surround24_source{surround24, 2, 24, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround24_out;
    Audio3dInternal::MixFrame(&surround24_source, 1, 2, surround24_out);
    Require(surround24_out.size() == 4 && surround24_out[0] == 10192 && surround24_out[1] == 12606
            && surround24_out[2] == 10192 && surround24_out[3] == 12606,
            "24 channel downmix reads only the first eight channels of each frame");

    std::int16_t surround5[5] = {1000, 2000, 3000, 0, 4000};
    Audio3dInternal::Source surround5_source{surround5, 1, 5, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround5_out;
    Audio3dInternal::MixFrame(&surround5_source, 1, 1, surround5_out);
    Require(surround5_out.size() == 2 && surround5_out[0] == 5950 && surround5_out[1] == 4121,
            "5 channel downmix reads only the channels present");

    std::int16_t surround3[3] = {1000, 2000, 3000};
    Audio3dInternal::Source surround3_source{surround3, 1, 3, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround3_out;
    Audio3dInternal::MixFrame(&surround3_source, 1, 1, surround3_out);
    Require(surround3_out.size() == 2 && surround3_out[0] == 3121 && surround3_out[1] == 4121,
            "3 channel downmix folds center into both sides");

    std::int16_t surround4[4] = {1000, 2000, 3000, 0};
    Audio3dInternal::Source surround4_source{surround4, 1, 4, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround4_out;
    Audio3dInternal::MixFrame(&surround4_source, 1, 1, surround4_out);
    Require(surround4_out.size() == 2 && surround4_out[0] == 3121 && surround4_out[1] == 4121,
            "4 channel downmix drops LFE");

    std::int16_t surround6_panned[6] = {1000, 2000, 3000, 0, 4000, 5000};
    Audio3dInternal::Source surround6_panned_source{surround6_panned, 1, 6, false, 1.0f, 1.0f};
    std::vector<std::int16_t> surround6_panned_out;
    Audio3dInternal::MixFrame(&surround6_panned_source, 1, 1, surround6_panned_out);
    Require(surround6_panned_out.size() == 2 && surround6_panned_out[0] == 0 && surround6_panned_out[1] == 7657,
            "6 channel downmix is panned after folding");

    Audio3dInternal::Source hard_left{panned, 1, 2, false, 1.0f, -1.0f};
    std::vector<std::int16_t> left_out;
    Audio3dInternal::MixFrame(&hard_left, 1, 1, left_out);
    Require(left_out.size() == 2 && left_out[0] == 10000 && left_out[1] == 0,
            "hard left pan keeps only the left channel");

    Audio3dInternal::Source zero_gain{panned, 1, 2, false, 0.0f, 0.0f};
    std::vector<std::int16_t> zero_gain_out;
    Audio3dInternal::MixFrame(&zero_gain, 1, 1, zero_gain_out);
    Require(zero_gain_out.size() == 2 && zero_gain_out[0] == 0 && zero_gain_out[1] == 0,
            "zero gain produces silence");

    Audio3dInternal::Source half_gain{panned, 1, 2, false, 0.5f, 0.0f};
    std::vector<std::int16_t> half_gain_out;
    Audio3dInternal::MixFrame(&half_gain, 1, 1, half_gain_out);
    Require(half_gain_out.size() == 2 && half_gain_out[0] == 5000 && half_gain_out[1] == 10000,
            "half gain scales stereo samples by half");

    Audio3dInternal::Source s_zero{pcm, 1, 2, false, 1.0f, 0.0f};
    std::vector<std::int16_t> zero_out;
    Audio3dInternal::MixFrame(&s_zero, 0, 0, zero_out);
    Require(zero_out.empty(), "zero frame returns empty output");
    Audio3dInternal::MixFrame(&s_zero, 1, 0, zero_out);
    Require(zero_out.empty(), "zero frame with source returns empty output");

    std::vector<float> mix_scratch;
    Audio3dInternal::MixFrame(&loud_source, 1, 1, zero_out, &mix_scratch);
    const std::size_t mix_scratch_capacity = mix_scratch.capacity();
    Audio3dInternal::MixFrame(nullptr, 0, 1, zero_out, &mix_scratch);
    Require(mix_scratch.capacity() == mix_scratch_capacity, "mix scratch capacity is reused");
    Require(zero_out.size() == 2 && zero_out[0] == 0 && zero_out[1] == 0,
            "reused mix scratch is cleared before a silent frame");

    Audio3dInternal::Source neg_out_of_range{panned, 1, 2, false, 1.0f, -2.0f};
    std::vector<std::int16_t> neg_out_of_range_out;
    Audio3dInternal::MixFrame(&neg_out_of_range, 1, 1, neg_out_of_range_out);
    Require(neg_out_of_range_out.size() == 2 && neg_out_of_range_out[0] == 10000 && neg_out_of_range_out[1] == 0,
            "negative out of range pan clamps");

    std::int16_t surround7[7] = {1000, 2000, 3000, 0, 4000, 5000, 6000};
    Audio3dInternal::Source surround7_source{surround7, 1, 7, false, 1.0f, 0.0f};
    std::vector<std::int16_t> surround7_out;
    Audio3dInternal::MixFrame(&surround7_source, 1, 1, surround7_out);
    Require(surround7_out.size() == 2 && surround7_out[0] == 10192 && surround7_out[1] == 7657,
            "7 channel downmix folds center and surround channels");

    float nan_and_finite[2] = {std::numeric_limits<float>::quiet_NaN(), 0.5f};
    Audio3dInternal::Source nan_source{nan_and_finite, 1, 2, true, 1.0f, 0.0f};
    Require(Audio3dInternal::ReadSample(nan_source, 0, 0) == 0.0f, "NaN float sample reads as zero");
    Require(Audio3dInternal::ReadSample(nan_source, 0, 1) == 0.5f, "finite float sample beside NaN is preserved");
    std::vector<std::int16_t> nan_out;
    Audio3dInternal::MixFrame(&nan_source, 1, 1, nan_out);
    Require(nan_out.size() == 2 && nan_out[0] == 0 && nan_out[1] == 16384,
            "NaN float sample mixes as silence without poisoning other channels");

    float inf_samples[2] = {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    Audio3dInternal::Source inf_source{inf_samples, 1, 2, true, 1.0f, 0.0f};
    std::vector<std::int16_t> inf_out;
    Audio3dInternal::MixFrame(&inf_source, 1, 1, inf_out);
    Require(inf_out.size() == 2 && inf_out[0] == 32767 && inf_out[1] == -32767,
            "positive and negative infinity float samples clamp to full scale");

    float pos_inf[2] = {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
    float neg_inf_zero[2] = {-std::numeric_limits<float>::infinity(), 0.0f};
    Audio3dInternal::Source inf_cancel_sources[2] = {
        {pos_inf, 1, 2, true, 1.0f, 0.0f},
        {neg_inf_zero, 1, 2, true, 1.0f, 0.0f},
    };
    std::vector<std::int16_t> inf_cancel_out;
    Audio3dInternal::MixFrame(inf_cancel_sources, 2, 1, inf_cancel_out);
    Require(inf_cancel_out.size() == 2 && inf_cancel_out[0] == 0 && inf_cancel_out[1] == 32767,
            "opposing infinities across sources sanitize NaN sum while clamping remaining channel");

    float cancellation_mono[2] = {0.75f, 0.5f};
    float cancellation_stereo[4] = {0.75f, -0.25f, 0.75f, -0.25f};
    float cancellation_short[1] = {-1.0f};
    Audio3dInternal::Source cancellation_sources[3] = {
        {cancellation_mono, 2, 1, true, 1.0f, 0.0f},
        {cancellation_stereo, 2, 2, true, 1.0f, 0.0f},
        {cancellation_short, 1, 1, true, 1.0f, 0.0f},
    };
    Audio3dInternal::Source cancellation_reverse[3] = {
        cancellation_sources[2], cancellation_sources[1], cancellation_sources[0],
    };
    std::vector<std::int16_t> cancellation_out;
    Audio3dInternal::MixFrame(cancellation_sources, 3, 2, cancellation_out);
    Require(cancellation_out.size() == 4 && cancellation_out[0] == 16384 && cancellation_out[1] == -16384,
            "finite cancellation is accumulated before final clipping");
    Audio3dInternal::MixFrame(cancellation_reverse, 3, 2, cancellation_out);
    Require(cancellation_out.size() == 4 && cancellation_out[0] == 16384 && cancellation_out[1] == -16384
            && cancellation_out[2] == 32767 && cancellation_out[3] == 8192,
            "source order and short-source tail preserve final stereo clipping");

    Audio3dInternal::Source nan_pan{floats, 1, 2, true, 1.0f, std::numeric_limits<float>::quiet_NaN()};
    std::vector<std::int16_t> nan_pan_out;
    Audio3dInternal::MixFrame(&nan_pan, 1, 1, nan_pan_out);
    Require(nan_pan_out.size() == 2 && nan_pan_out[0] == 16384 && nan_pan_out[1] == -16384,
            "NaN pan mixes centered");

    Audio3dInternal::Source nan_gain{floats, 1, 2, true, std::numeric_limits<float>::quiet_NaN(), 0.0f};
    std::vector<std::int16_t> nan_gain_out;
    Audio3dInternal::MixFrame(&nan_gain, 1, 1, nan_gain_out);
    Require(nan_gain_out.size() == 2 && nan_gain_out[0] == 0 && nan_gain_out[1] == 0,
            "NaN gain produces silence");

    float inf_and_one[2] = {std::numeric_limits<float>::infinity(), 1.0f};
    Audio3dInternal::Source zero_gain_inf{inf_and_one, 1, 2, true, 0.0f, 0.0f};
    std::vector<std::int16_t> zero_gain_inf_out;
    Audio3dInternal::MixFrame(&zero_gain_inf, 1, 1, zero_gain_inf_out);
    Require(zero_gain_inf_out.size() == 2 && zero_gain_inf_out[0] == 0 && zero_gain_inf_out[1] == 0,
            "zero gain over infinity produces silence");

    std::int16_t bed_samples[2] = {16384, -8192};
    float infinite_mono[1] = {std::numeric_limits<float>::infinity()};
    Audio3dInternal::Source bed_source{bed_samples, 1, 2, false, 1.0f, 0.0f};
    Audio3dInternal::Source muted_infinite_object{infinite_mono, 1, 1, true, 0.0f, 0.0f};
    Audio3dInternal::Source muted_object_first[2] = {muted_infinite_object, bed_source};
    Audio3dInternal::Source muted_object_last[2] = {bed_source, muted_infinite_object};
    std::vector<std::int16_t> muted_first_out;
    std::vector<std::int16_t> muted_last_out;
    Audio3dInternal::MixFrame(muted_object_first, 2, 1, muted_first_out);
    Audio3dInternal::MixFrame(muted_object_last, 2, 1, muted_last_out);
    Require(muted_first_out.size() == 2 && muted_first_out[0] == 16384 && muted_first_out[1] == -8192
            && muted_last_out == muted_first_out,
            "muted nonfinite object preserves the bed in either source order");

    muted_infinite_object.gain = 1.0f;
    muted_infinite_object.pan = 1.0f;
    Audio3dInternal::Source panned_object_first[2] = {muted_infinite_object, bed_source};
    Audio3dInternal::Source panned_object_last[2] = {bed_source, muted_infinite_object};
    std::vector<std::int16_t> panned_object_first_out;
    std::vector<std::int16_t> panned_object_last_out;
    Audio3dInternal::MixFrame(panned_object_first, 2, 1, panned_object_first_out);
    Audio3dInternal::MixFrame(panned_object_last, 2, 1, panned_object_last_out);
    Require(panned_object_first_out.size() == 2 && panned_object_first_out[0] == 16384
            && panned_object_first_out[1] == 32767 && panned_object_last_out == panned_object_first_out,
            "hard-right nonfinite object preserves the zero-gain bed channel in either source order");

    float inf_and_half[2] = {std::numeric_limits<float>::infinity(), 0.5f};
    Audio3dInternal::Source panned_inf{inf_and_half, 1, 2, true, 1.0f, 1.0f};
    std::vector<std::int16_t> panned_inf_out;
    Audio3dInternal::MixFrame(&panned_inf, 1, 1, panned_inf_out);
    Require(panned_inf_out.size() == 2 && panned_inf_out[0] == 0 && panned_inf_out[1] == 16384,
            "hard right pan over left infinity sanitizes zero-multiplied NaN");

    float g = 0.0f;
    float p = 0.0f;
    Audio3dInternal::SpatializeObject(-1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, false, false, g, p);
    Require(std::fabs(g - 1.0f) < 1e-4f && std::fabs(p - (-1.0f)) < 1e-4f, "left position pans hard left");
    Audio3dInternal::SpatializeObject(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, false, false, g, p);
    Require(std::fabs(g - 1.0f) < 1e-4f && std::fabs(p - 1.0f) < 1e-4f, "right position pans hard right");
    Audio3dInternal::SpatializeObject(0.0f, 0.0f, 2.0f, 1.0f, 0.0f, 1.0f, false, false, g, p);
    Require(std::fabs(g - 0.5f) < 1e-4f && std::fabs(p) < 1e-4f, "front distance 2 attenuates by half and centers");
    Audio3dInternal::SpatializeObject(0.0f, 0.0f, -2.0f, 1.0f, 0.0f, 1.0f, false, false, g, p);
    Require(g < 0.5f && g > 0.3f && std::fabs(p) < 1e-4f, "rear position attenuates slightly more than front");
    Audio3dInternal::SpatializeObject(1.0f, 0.0f, 0.0f, 0.8f, 0.5f, 1.0f, false, false, g, p);
    Require(std::fabs(g - 0.8f) < 1e-4f && std::fabs(p - 0.5f) < 1e-4f, "spread pulls pan toward center");
    Audio3dInternal::SpatializeObject(1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false, g, p);
    Require(p > 0.6f && p < 0.8f, "height aware reduces pan with elevation");
    Audio3dInternal::SpatializeObject(5.0f, 0.0f, 0.0f, 0.6f, 0.0f, 1.0f, false, true, g, p);
    Require(std::fabs(g - 0.6f) < 1e-4f && std::fabs(p) < 1e-4f, "passthrough bypasses spatialization");

    float g_far = 0.0f;
    float p_far = 0.0f;
    Audio3dInternal::SpatializeObject(1e20f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, false, false, g_far, p_far);
    Require(std::isfinite(g_far) && g_far > 0.0f && g_far < 1e-19f && std::fabs(p_far - 1.0f) < 1e-4f,
            "large finite position attenuates monotonically and preserves pan");

    const float flt_max = std::numeric_limits<float>::max();
    float g_max_axis = 0.0f;
    float p_max_axis = 0.0f;
    Audio3dInternal::SpatializeObject(flt_max, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, false, false, g_max_axis, p_max_axis);
    Require(std::isfinite(g_max_axis) && g_max_axis >= 0.0f && g_max_axis < g_far && std::fabs(p_max_axis - 1.0f) < 1e-4f,
            "FLT_MAX axis position attenuates monotonically without overflow jump");

    float g_max_diag = 0.0f;
    float p_max_diag = 0.0f;
    Audio3dInternal::SpatializeObject(flt_max, flt_max, flt_max, 1.0f, 0.0f, 1.0f, false, false, g_max_diag, p_max_diag);
    Require(std::isfinite(g_max_diag) && g_max_diag >= 0.0f && g_max_diag <= g_max_axis && std::fabs(p_max_diag - 0.70710678f) < 1e-4f,
            "FLT_MAX diagonal position avoids intermediate norm and horiz overflow");

    float g_max_diag_height = 0.0f;
    float p_max_diag_height = 0.0f;
    Audio3dInternal::SpatializeObject(flt_max, flt_max, -flt_max, 1.0f, 0.0f, 1.0f, true, false, g_max_diag_height, p_max_diag_height);
    Require(std::isfinite(g_max_diag_height) && g_max_diag_height >= 0.0f && g_max_diag_height <= g_max_diag && std::fabs(p_max_diag_height - 0.57735027f) < 1e-4f,
            "FLT_MAX rear height-aware position attenuates cleanly without NaN");

    float g_nan = 0.0f;
    float p_nan = 1.0f;
    Audio3dInternal::SpatializeObject(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 0.75f, 0.0f, 1.0f, false, false, g_nan, p_nan);
    Require(std::fabs(g_nan - 0.75f) < 1e-4f && std::fabs(p_nan) < 1e-4f,
            "NaN coordinate safely falls back without NaN propagation");

    float g_inf = 1.0f;
    float p_inf = 1.0f;
    Audio3dInternal::SpatializeObject(std::numeric_limits<float>::infinity(), 0.0f, 0.0f, 0.75f, 0.0f, 1.0f, false, false, g_inf, p_inf);
    Require(g_inf == 0.0f && p_inf == 0.0f,
            "infinite coordinate attenuates to silence without NaN");

    float g_tiny = 0.0f;
    float p_tiny = 1.0f;
    Audio3dInternal::SpatializeObject(1e-7f, 0.0f, 0.0f, 0.75f, 0.0f, 1.0f, false, false, g_tiny, p_tiny);
    Require(std::fabs(g_tiny - 0.75f) < 1e-4f && std::fabs(p_tiny) < 1e-4f,
            "tiny distance safely falls back to full gain and center pan");

    std::int16_t bed_samples[2] = {4000, 4000};
    std::int16_t obj_samples[1] = {8000};
    Audio3dInternal::SpatializeObject(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, false, false, g, p);
    Audio3dInternal::Source combined[2] = {
        {bed_samples, 1, 2, false, 1.0f, 0.0f},
        {obj_samples, 1, 1, false, g, p},
    };
    std::vector<std::int16_t> combined_out;
    Audio3dInternal::MixFrame(combined, 2, 1, combined_out);
    Require(combined_out.size() == 2 && combined_out[0] == 4000 && combined_out[1] == 12000,
            "bed and hard-right object mix simultaneously");

    std::int16_t mirrored_sample[1] = {6000};
    const bool height_modes[] = {false, true};
    const float spreads[] = {0.0f, 0.5f, 1.0f};
    for (bool height_aware : height_modes) {
        for (float spread : spreads) {
            float left_gain = 0.0f;
            float left_pan = 0.0f;
            float right_gain = 0.0f;
            float right_pan = 0.0f;
            Audio3dInternal::SpatializeObject(-3.0f, 4.0f, -2.0f, 0.8f, spread, 1.0f,
                                              height_aware, false, left_gain, left_pan);
            Audio3dInternal::SpatializeObject(3.0f, 4.0f, -2.0f, 0.8f, spread, 1.0f,
                                              height_aware, false, right_gain, right_pan);
            Require(std::fabs(left_gain - right_gain) < 1e-4f && std::fabs(left_pan + right_pan) < 1e-4f,
                    "mirrored positions preserve gain and negate pan");
            Audio3dInternal::Source left_source{mirrored_sample, 1, 1, false, left_gain, left_pan};
            Audio3dInternal::Source right_source{mirrored_sample, 1, 1, false, right_gain, right_pan};
            std::vector<std::int16_t> left_mix;
            std::vector<std::int16_t> right_mix;
            Audio3dInternal::MixFrame(&left_source, 1, 1, left_mix);
            Audio3dInternal::MixFrame(&right_source, 1, 1, right_mix);
            Require(left_mix.size() == 2 && right_mix.size() == 2
                    && std::abs(left_mix[0] - right_mix[1]) <= 1
                    && std::abs(left_mix[1] - right_mix[0]) <= 1,
                    "mirrored positions exchange stereo output within one quantization unit");
            if (spread == 1.0f) {
                Require(std::abs(left_mix[0] - left_mix[1]) <= 1
                        && std::abs(right_mix[0] - right_mix[1]) <= 1,
                        "full spread centers mirrored objects");
            }
            if (height_aware && spread == 0.0f) {
                float flat_gain = 0.0f;
                float flat_pan = 0.0f;
                Audio3dInternal::SpatializeObject(3.0f, 4.0f, -2.0f, 0.8f, spread, 1.0f,
                                                  false, false, flat_gain, flat_pan);
                Require(std::fabs(flat_gain - right_gain) < 1e-4f && std::fabs(flat_pan) > std::fabs(right_pan),
                        "height awareness narrows pan without changing attenuation");
            }
        }
    }

    return 0;
}
