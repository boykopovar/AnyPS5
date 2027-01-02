#pragma once

#include <cstddef>
#include <cstring>

extern "C" {
#include <libavutil/common.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

namespace VideoFrameCrop {

inline bool Apply(AVFrame* frame) {
    if (frame->crop_left == 0) return av_frame_apply_cropping(frame, 0) >= 0;
    if (av_frame_apply_cropping(frame, AV_FRAME_CROP_UNALIGNED) < 0) return false;
    const auto format = static_cast<AVPixelFormat>(frame->format);
    const auto* descriptor = av_pix_fmt_desc_get(format);
    int rowBytes[4]{};
    if (!descriptor || av_image_fill_linesizes(rowBytes, format, frame->width) < 0) return false;

    AVFrame* aligned = av_frame_alloc();
    if (!aligned) return false;
    aligned->format = frame->format;
    aligned->width = frame->width;
    aligned->height = frame->height;
    if (av_frame_get_buffer(aligned, 0) < 0 || av_frame_copy_props(aligned, frame) < 0) {
        av_frame_free(&aligned);
        return false;
    }
    for (int plane = 0; plane < 4 && rowBytes[plane] > 0; ++plane) {
        const int rows = plane == 1 || plane == 2 ? AV_CEIL_RSHIFT(frame->height, descriptor->log2_chroma_h) : frame->height;
        for (std::ptrdiff_t row = 0; row < rows; ++row)
            std::memcpy(aligned->data[plane] + row * aligned->linesize[plane], frame->data[plane] + row * frame->linesize[plane], rowBytes[plane]);
    }
    av_frame_unref(frame);
    av_frame_move_ref(frame, aligned);
    av_frame_free(&aligned);
    return true;
}

}
