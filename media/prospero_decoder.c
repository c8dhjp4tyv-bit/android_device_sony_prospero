/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#include "prospero_decoder.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
#include <libavutil/macros.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/mem.h>

/* H.264 pictures are coded in macroblocks (1080 visible rows use 1088 coded rows). */
#define PROSPERO_AVC_MAX_CODED_HEIGHT ((PROSPERO_AVC_MAX_HEIGHT + 15) & ~15)

typedef struct DecodeFormat {
    enum AVCodecID id;
    VkVideoCodecOperationFlagBitsKHR operation;
    const char* extension;
    int max_width;
    int max_height;
    int max_coded_height;
} DecodeFormat;

static const DecodeFormat formats_by_codec[] = {
        [PROSPERO_CODEC_AVC] =
                {
                        AV_CODEC_ID_H264,
                        VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR,
                        NULL,
                        PROSPERO_AVC_MAX_WIDTH,
                        PROSPERO_AVC_MAX_HEIGHT,
                        PROSPERO_AVC_MAX_CODED_HEIGHT,
                },
        [PROSPERO_CODEC_HEVC] =
                {
                        AV_CODEC_ID_HEVC,
                        VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR,
                        VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME,
                        PROSPERO_VIDEO_4K_MAX_WIDTH,
                        PROSPERO_VIDEO_4K_MAX_HEIGHT,
                        PROSPERO_VIDEO_4K_MAX_HEIGHT,
                },
        [PROSPERO_CODEC_VP9] =
                {
                        AV_CODEC_ID_VP9,
                        VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR,
                        VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME,
                        PROSPERO_VIDEO_4K_MAX_WIDTH,
                        PROSPERO_VIDEO_4K_MAX_HEIGHT,
                        PROSPERO_VIDEO_4K_MAX_HEIGHT,
                },
};

struct ProsperoDecoderContext {
    const DecodeFormat* format;
    AVCodecContext* codec;
    AVFrame* vulkan;
    AVFrame* held;
    AVFrame* download;
    int unsupported;
    int decoded;
    int inputs_since_frame;
};

/* Give up if nothing decodes for this many inputs. Nothing may decode until the
 * next keyframe, so allow for two intervals of 5 seconds at 60 fps. */
#define PROSPERO_VIDEO_MAX_LOST_INPUTS 600

/* These errors mean that FFmpeg has consumed the packet but could not decode it,
 * so it can go on with the next one. Streams that get_format() rejects end up
 * with them too, but after decoding began that may be just a corrupt header. */
static int skip_corrupt(const ProsperoDecoderContext* decoder, int result) {
    if (result != AVERROR_INVALIDDATA && result != AVERROR_PATCHWELCOME &&
        result != AVERROR(EINVAL))
        return 0;
    if (decoder->unsupported && !decoder->decoded) return 0;
    return decoder->inputs_since_frame < PROSPERO_VIDEO_MAX_LOST_INPUTS;
}

static int normalize_result(int result) {
    if (result == AVERROR(EAGAIN)) return PROSPERO_DECODER_AGAIN;
    if (result == AVERROR_EOF) return PROSPERO_DECODER_END;
    return result;
}

static enum AVPixelFormat choose_vulkan(AVCodecContext* context,
                                        const enum AVPixelFormat* formats) {
    ProsperoDecoderContext* decoder = context->opaque;
    decoder->unsupported = 1;
    if (context->coded_width > decoder->format->max_width ||
        context->coded_height > decoder->format->max_coded_height) {
        return AV_PIX_FMT_NONE;
    }
    const int yuv420_8bit =
            context->sw_pix_fmt == AV_PIX_FMT_YUV420P || context->sw_pix_fmt == AV_PIX_FMT_YUVJ420P;
    switch (context->codec_id) {
        case AV_CODEC_ID_H264:
            if (!yuv420_8bit) return AV_PIX_FMT_NONE;
            break;
        case AV_CODEC_ID_HEVC:
            if (!((context->profile == AV_PROFILE_HEVC_MAIN && yuv420_8bit) ||
                  (context->profile == AV_PROFILE_HEVC_MAIN_10 &&
                   (yuv420_8bit || context->sw_pix_fmt == AV_PIX_FMT_YUV420P10LE)))) {
                return AV_PIX_FMT_NONE;
            }
            break;
        case AV_CODEC_ID_VP9:
            if (!yuv420_8bit || context->profile != AV_PROFILE_VP9_0) return AV_PIX_FMT_NONE;
            break;
        default:
            return AV_PIX_FMT_NONE;
    }
    for (; *formats != AV_PIX_FMT_NONE; ++formats) {
        if (*formats == AV_PIX_FMT_VULKAN) {
            decoder->unsupported = 0;
            return *formats;
        }
    }
    return AV_PIX_FMT_NONE; /* Never substitute a software decoder. */
}

static int has_decode_extension(const AVVulkanDeviceContext* vk, const char* extension) {
    if (!extension) return 1;
    for (int i = 0; i < vk->nb_enabled_dev_extensions; ++i) {
        if (!strcmp(vk->enabled_dev_extensions[i], extension)) return 1;
    }
    return 0;
}

static int open_device(AVBufferRef** device, const DecodeFormat* format) {
    // Android selects the vendor ICD. Check the reported IDs instead of matching a driver label.
    int ret = av_hwdevice_ctx_create(device, AV_HWDEVICE_TYPE_VULKAN, NULL, NULL, 0);
    if (ret < 0) return ret;
    const AVHWDeviceContext* hw = (const AVHWDeviceContext*)(*device)->data;
    const AVVulkanDeviceContext* vk = hw->hwctx;
    VkPhysicalDeviceDriverProperties driver = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
    };
    VkPhysicalDeviceProperties2 props = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &driver,
    };
    vkGetPhysicalDeviceProperties2(vk->phys_dev, &props);
    if (props.properties.vendorID == 0x1002 && props.properties.deviceID == 0x13db &&
        driver.driverID == VK_DRIVER_ID_MESA_RADV && has_decode_extension(vk, format->extension)) {
        for (int i = 0; i < vk->nb_qf; ++i) {
            if ((vk->qf[i].flags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) &&
                (vk->qf[i].video_caps & format->operation)) {
                return 0;
            }
        }
    }
    av_buffer_unref(device);
    return AVERROR(ENODEV);
}

static int valid_dimensions(int width, int height, int max_width, int max_height) {
    return width > 0 && height > 0 && width <= max_width && height <= max_height && !(width & 1) &&
           !(height & 1);
}

int prospero_decoder_open(ProsperoDecoderContext** decoder, ProsperoVideoCodec codec, int width,
                          int height, const uint8_t* extradata, size_t extradata_size) {
    if (!decoder) return AVERROR(EINVAL);
    *decoder = NULL;
    if ((unsigned)codec >= sizeof(formats_by_codec) / sizeof(formats_by_codec[0]))
        return AVERROR(EINVAL);
    const DecodeFormat* format = &formats_by_codec[codec];
    if (((width || height) &&
         !valid_dimensions(width, height, format->max_width, format->max_height)) ||
        (extradata_size && !extradata) || extradata_size > PROSPERO_DECODER_MAX_CSD) {
        return AVERROR(EINVAL);
    }
    const AVCodec* implementation = avcodec_find_decoder(format->id);
    if (!implementation) return AVERROR_DECODER_NOT_FOUND;
    int has_vulkan = 0;
    for (int i = 0;; ++i) {
        const AVCodecHWConfig* config = avcodec_get_hw_config(implementation, i);
        if (!config) break;
        if (config->device_type == AV_HWDEVICE_TYPE_VULKAN &&
            config->pix_fmt == AV_PIX_FMT_VULKAN &&
            (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
            has_vulkan = 1;
            break;
        }
    }
    if (!has_vulkan) return AVERROR(ENOSYS);

    ProsperoDecoderContext* s = calloc(1, sizeof(*s));
    if (!s) return AVERROR(ENOMEM);
    s->format = format;
    s->codec = avcodec_alloc_context3(implementation);
    s->vulkan = av_frame_alloc();
    s->held = av_frame_alloc();
    s->download = av_frame_alloc();
    int ret = AVERROR(ENOMEM);
    if (!s->codec || !s->vulkan || !s->held || !s->download) goto fail;

    s->codec->width = width;
    s->codec->height = height;
    s->codec->thread_count = 1;
    s->codec->opaque = s;
    // Apply the crop to the downloaded picture, not to the Vulkan frame descriptor.
    s->codec->apply_cropping = 0;
    s->codec->flags |= AV_CODEC_FLAG_COPY_OPAQUE;
    s->codec->get_format = choose_vulkan;
    if (extradata_size) {
        s->codec->extradata = av_mallocz(extradata_size + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!s->codec->extradata) goto fail;
        memcpy(s->codec->extradata, extradata, extradata_size);
        s->codec->extradata_size = (int)extradata_size;
    }
    ret = open_device(&s->codec->hw_device_ctx, format);
    if (ret < 0) goto fail;
    ret = avcodec_open2(s->codec, implementation, NULL);
    if (ret < 0) goto fail;
    *decoder = s;
    return PROSPERO_DECODER_OK;

fail:
    prospero_decoder_close(s);
    return ret;
}

void prospero_decoder_close(ProsperoDecoderContext* decoder) {
    if (!decoder) return;
    av_frame_free(&decoder->download);
    av_frame_free(&decoder->held);
    av_frame_free(&decoder->vulkan);
    avcodec_free_context(&decoder->codec);
    free(decoder);
}

int prospero_decoder_send(ProsperoDecoderContext* decoder, const uint8_t* data, size_t size,
                          uint64_t work_id, ProsperoInput** input) {
    if (input) *input = NULL;
    if (!decoder || !data || !size) return AVERROR(EINVAL);
    const size_t max_au = decoder->format->id == AV_CODEC_ID_H264 ? PROSPERO_AVC_MAX_AU
                                                                  : PROSPERO_VIDEO_4K_MAX_AU;
    if (size > max_au) return AVERROR(EINVAL);
    AVPacket* packet = av_packet_alloc();
    if (!packet) return AVERROR(ENOMEM);
    int ret = av_new_packet(packet, (int)size);
    if (ret >= 0) {
        memcpy(packet->data, data, size);
        // FFmpeg only passes the timestamp on, also for VP9 show-existing frames.
        packet->pts = (int64_t)work_id;
        if (input && (!(packet->opaque_ref = av_buffer_alloc(1)) ||
                      !(*input = av_buffer_ref(packet->opaque_ref)))) {
            ret = AVERROR(ENOMEM);
        } else {
            ret = avcodec_send_packet(decoder->codec, packet);
            if (ret != AVERROR(EAGAIN)) decoder->inputs_since_frame++;
            if (skip_corrupt(decoder, ret)) ret = 0;
        }
    }
    if (ret < 0 && input) av_buffer_unref(input);
    av_packet_free(&packet);
    return normalize_result(ret);
}

int prospero_decoder_input_done(const ProsperoInput* input) {
    return input && av_buffer_get_ref_count(input) == 1;
}

void prospero_decoder_input_free(ProsperoInput* input) {
    av_buffer_unref(&input);
}

int prospero_decoder_drain(ProsperoDecoderContext* decoder) {
    return decoder ? normalize_result(avcodec_send_packet(decoder->codec, NULL)) : AVERROR(EINVAL);
}

static void read_hdr_static(const AVFrame* hw, ProsperoHdrStaticInfo* hdr) {
    const AVFrameSideData* side =
            av_frame_get_side_data(hw, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
    if (side && side->size >= sizeof(AVMasteringDisplayMetadata)) {
        const AVMasteringDisplayMetadata* mastering = (const AVMasteringDisplayMetadata*)side->data;
        if (mastering->has_primaries) {
            for (int c = 0; c < 2; ++c) {
                for (int i = 0; i < 3; ++i)
                    hdr->chromaticity[i][c] = av_q2d(mastering->display_primaries[i][c]);
                hdr->chromaticity[3][c] = av_q2d(mastering->white_point[c]);
            }
        }
        if (mastering->has_luminance) {
            hdr->max_luminance = av_q2d(mastering->max_luminance);
            hdr->min_luminance = av_q2d(mastering->min_luminance);
        }
    }
    side = av_frame_get_side_data(hw, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
    if (side && side->size >= sizeof(AVContentLightMetadata)) {
        const AVContentLightMetadata* light = (const AVContentLightMetadata*)side->data;
        hdr->max_cll = light->MaxCLL;
        hdr->max_fall = light->MaxFALL;
    }
}

/* Downloading a picture waits until it is decoded. Hold HEVC pictures above 1080p
 * back until the next one, so that 4K can decode one while downloading another.
 * VP9 output must come with its input, and smaller pictures don't need this. */
static int hold_back(const ProsperoDecoderContext* decoder, const AVFrame* hw) {
    return decoder->format->id == AV_CODEC_ID_HEVC && hw->width * hw->height > 1920 * 1088;
}

static int receive_picture(ProsperoDecoderContext* decoder) {
    AVFrame* hw = decoder->vulkan;
    for (;;) {
        const int ret = avcodec_receive_frame(decoder->codec, hw);
        if (skip_corrupt(decoder, ret)) continue;
        if (ret == 0) {
            decoder->decoded = 1;
            decoder->inputs_since_frame = 0;
            if (!decoder->held->buf[0]) {
                if (!hold_back(decoder, hw)) return 0;
                av_frame_move_ref(decoder->held, hw);
                continue;
            }
            FFSWAP(AVFrame*, decoder->held, decoder->vulkan);
            return 0;
        }
        if (decoder->held->buf[0] && (ret == AVERROR_EOF || (ret == AVERROR(EAGAIN) &&
                                                             !hold_back(decoder, decoder->held)))) {
            av_frame_move_ref(hw, decoder->held);
            return 0;
        }
        return ret;
    }
}

int prospero_decoder_receive(ProsperoDecoderContext* decoder, ProsperoVideoFrame* frame) {
    if (!decoder || !frame) return AVERROR(EINVAL);
    *frame = (ProsperoVideoFrame){0};
    int ret = receive_picture(decoder);
    if (ret != 0) return normalize_result(ret);
    AVFrame* hw = decoder->vulkan;
    if (hw->format != AV_PIX_FMT_VULKAN || !hw->hw_frames_ctx ||
        !valid_dimensions(hw->width, hw->height, decoder->format->max_width,
                          decoder->format->max_coded_height) ||
        ((hw->crop_left | hw->crop_right | hw->crop_top | hw->crop_bottom) & 1)) {
        av_frame_unref(hw);
        return AVERROR(ENOTSUP);
    }
    const uint64_t work_id = (uint64_t)hw->pts;
    AVFrame* download = decoder->download;
    const AVHWFramesContext* frames = (const AVHWFramesContext*)hw->hw_frames_ctx->data;
    const int p010 = frames->sw_format == AV_PIX_FMT_P010LE;
    if (frames->sw_format != AV_PIX_FMT_NV12 &&
        !(p010 && decoder->format->id == AV_CODEC_ID_HEVC)) {
        ret = AVERROR(ENOTSUP);
        goto done;
    }
    const int bytes_per_sample = p010 ? 2 : 1;
    // Reuse the buffer: faulting in up to 25 MB per picture is slower than decoding.
    if (download->format != frames->sw_format || download->width != hw->width ||
        download->height != hw->height || !download->buf[0]) {
        av_frame_unref(download);
        download->format = frames->sw_format;
        download->width = hw->width;
        download->height = hw->height;
        ret = av_frame_get_buffer(download, 0);
        if (ret < 0) goto done;
    }
    ret = av_hwframe_transfer_data(download, hw, 0);
    if (ret < 0) goto done;
    if (!download->data[0] || !download->data[1] ||
        download->linesize[0] < download->width * bytes_per_sample ||
        download->linesize[1] < download->width * bytes_per_sample) {
        ret = AVERROR(EIO);
        goto done;
    }
    const int width = hw->width - (int)(hw->crop_left + hw->crop_right);
    const int height = hw->height - (int)(hw->crop_top + hw->crop_bottom);
    if (!valid_dimensions(width, height, decoder->format->max_width, decoder->format->max_height)) {
        ret = AVERROR(ENOTSUP);
        goto done;
    }
    const size_t left = hw->crop_left * bytes_per_sample;
    *frame = (ProsperoVideoFrame){
            .width = width,
            .height = height,
            .pixel_format = p010 ? PROSPERO_VIDEO_P010 : PROSPERO_VIDEO_NV12,
            .stride_y = download->linesize[0],
            .stride_uv = download->linesize[1],
            .y = download->data[0] + hw->crop_top * download->linesize[0] + left,
            .uv = download->data[1] + hw->crop_top / 2 * download->linesize[1] + left,
            .color_primaries = hw->color_primaries,
            .color_transfer = hw->color_trc,
            .color_matrix = hw->colorspace,
            .color_range = hw->color_range,
            .work_id = work_id,
    };
    if (p010 && hw->color_trc == AVCOL_TRC_SMPTE2084) read_hdr_static(hw, &frame->hdr_static);
    ret = PROSPERO_DECODER_OK;

done:
    av_frame_unref(hw);
    return ret;
}

void prospero_decoder_flush(ProsperoDecoderContext* decoder) {
    if (!decoder) return;
    av_frame_unref(decoder->held);
    av_frame_unref(decoder->vulkan);
    avcodec_flush_buffers(decoder->codec);
    decoder->inputs_since_frame = 0;
}
