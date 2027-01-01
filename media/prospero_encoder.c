/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#include "prospero_encoder.h"

#include <android/log.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
#include <libavutil/log.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>

struct ProsperoEncoder {
    AVBufferRef* device;
    AVCodecContext* codec;
    AVFrame* upload;
    AVFrame* picture;
    AVPacket* packet;
};

static void android_av_log(void* ctx, int level, const char* format, va_list args) {
    if (level < AV_LOG_PANIC || level > AV_LOG_WARNING) return;
    char message[1024];
    int prefix = 1;
    const int size =
            av_log_format_line2(ctx, level, format, args, message, sizeof(message), &prefix);
    if (size > 0) {
        __android_log_write(level <= AV_LOG_ERROR ? ANDROID_LOG_ERROR : ANDROID_LOG_WARN,
                            "ProsperoFFmpeg", message);
    }
}

/* The Codec2 service keeps this backend loaded for the process lifetime. */
static void install_av_log(void) {
    av_log_set_callback(android_av_log);
}

static pthread_once_t log_once = PTHREAD_ONCE_INIT;

static int vulkan_failure(const char* operation, int result) {
    char error[AV_ERROR_MAX_STRING_SIZE];
    av_make_error_string(error, sizeof(error), result);
    __android_log_print(ANDROID_LOG_ERROR, "ProsperoFFmpeg", "%s: %s (%d)", operation, error,
                        result);
    return result;
}

static int normalize_result(int result) {
    if (result == AVERROR(EAGAIN)) return PROSPERO_ENCODE_AGAIN;
    if (result == AVERROR_EOF) return PROSPERO_ENCODE_END;
    return result;
}

static int av_profile(ProsperoEncodeProfile profile) {
    switch (profile) {
        case PROSPERO_ENCODE_AVC_CONSTRAINED_BASELINE:
            return AV_PROFILE_H264_CONSTRAINED_BASELINE;
        case PROSPERO_ENCODE_AVC_BASELINE:
            return AV_PROFILE_H264_BASELINE;
        case PROSPERO_ENCODE_AVC_MAIN:
            return AV_PROFILE_H264_MAIN;
        case PROSPERO_ENCODE_AVC_HIGH:
            return AV_PROFILE_H264_HIGH;
        case PROSPERO_ENCODE_HEVC_MAIN:
            return AV_PROFILE_HEVC_MAIN;
    }
    return AV_PROFILE_UNKNOWN;
}

static int open_device(AVBufferRef** device, ProsperoEncodeCodec codec) {
    pthread_once(&log_once, install_av_log);
    int result = av_hwdevice_ctx_create(device, AV_HWDEVICE_TYPE_VULKAN, NULL, NULL, 0);
    if (result < 0) return vulkan_failure("av_hwdevice_ctx_create", result);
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
    if (props.properties.vendorID != 0x1002 || props.properties.deviceID != 0x13db ||
        driver.driverID != VK_DRIVER_ID_MESA_RADV) {
        return AVERROR(ENODEV);
    }
    const VkVideoCodecOperationFlagBitsKHR op =
            codec == PROSPERO_ENCODE_AVC ? VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR
                                         : VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR;
    for (int i = 0; i < vk->nb_qf; ++i) {
        if ((vk->qf[i].flags & VK_QUEUE_VIDEO_ENCODE_BIT_KHR) && (vk->qf[i].video_caps & op)) {
            return 0;
        }
    }
    return vulkan_failure("No Vulkan Video encode queue for codec", AVERROR(ENOSYS));
}

int prospero_encoder_configure(ProsperoEncoder* s, const ProsperoEncodeConfig* c) {
    if (!s || !c || (c->codec != PROSPERO_ENCODE_AVC && c->codec != PROSPERO_ENCODE_HEVC) ||
        c->width < (c->codec == PROSPERO_ENCODE_AVC ? 128 : 144) || c->height < 128 ||
        c->width > PROSPERO_ENCODE_MAX_WIDTH || c->height > PROSPERO_ENCODE_MAX_HEIGHT ||
        ((c->width | c->height) & 1) || !isfinite(c->frame_rate) || c->frame_rate < 1.0 ||
        c->frame_rate > PROSPERO_ENCODE_MAX_FPS || c->bitrate < PROSPERO_ENCODE_MIN_BITRATE ||
        c->peak_bitrate < c->bitrate || c->peak_bitrate > PROSPERO_ENCODE_MAX_BITRATE ||
        c->gop_size < 1 || c->gop_size > PROSPERO_ENCODE_MAX_GOP ||
        ((c->codec == PROSPERO_ENCODE_HEVC) != (c->profile == PROSPERO_ENCODE_HEVC_MAIN)) ||
        av_profile(c->profile) == AV_PROFILE_UNKNOWN) {
        return AVERROR(EINVAL);
    }
    const AVCodec* encoder = avcodec_find_encoder_by_name(
            c->codec == PROSPERO_ENCODE_AVC ? "h264_vulkan" : "hevc_vulkan");
    if (!encoder || !(encoder->capabilities & AV_CODEC_CAP_HARDWARE)) {
        return AVERROR_ENCODER_NOT_FOUND;
    }

    av_packet_unref(s->packet);
    avcodec_free_context(&s->codec);
    AVCodecContext* av = s->codec = avcodec_alloc_context3(encoder);
    if (!av) return AVERROR(ENOMEM);
    av->width = c->width;
    av->height = c->height;
    av->pix_fmt = AV_PIX_FMT_VULKAN;
    av->sw_pix_fmt = AV_PIX_FMT_NV12;
    av->time_base = (AVRational){1, 1000000};
    av->framerate = av_d2q(c->frame_rate, 100000);
    av->bit_rate = c->bitrate;
    av->rc_max_rate = c->peak_bitrate;
    av->rc_buffer_size = c->peak_bitrate;
    av->gop_size = c->gop_size;
    av->max_b_frames = 0;
    av->refs = 1;
    av->profile = av_profile(c->profile);
    av->level = c->level_idc;
    av->color_primaries = c->primaries;
    av->color_trc = c->transfer;
    av->colorspace = c->matrix;
    av->color_range = c->full_range ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    av->flags |= AV_CODEC_FLAG_GLOBAL_HEADER | AV_CODEC_FLAG_COPY_OPAQUE;

    av->hw_frames_ctx = av_hwframe_ctx_alloc(s->device);
    if (!av->hw_frames_ctx) return AVERROR(ENOMEM);
    AVHWFramesContext* frames = (AVHWFramesContext*)av->hw_frames_ctx->data;
    frames->format = AV_PIX_FMT_VULKAN;
    frames->sw_format = AV_PIX_FMT_NV12;
    frames->width = prospero_encoder_coded_width(c->codec, c->width);
    frames->height = prospero_encoder_coded_height(c->height);
    AVVulkanFramesContext* vkframes = frames->hwctx;
    vkframes->format[0] = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
    vkframes->usage = VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    int result = av_hwframe_ctx_init(av->hw_frames_ctx);
    if (result < 0) return vulkan_failure("av_hwframe_ctx_init (encode input)", result);
    result = av_opt_set(av->priv_data, "rc_mode", c->cbr ? "cbr" : "vbr", 0);
    if (result < 0) return vulkan_failure("encoder rate control", result);
    result = av_opt_set_int(av->priv_data, "async_depth", 1, 0);
    if (result < 0) return vulkan_failure("encoder async depth", result);
    result = avcodec_open2(av, encoder, NULL);
    if (result < 0) return vulkan_failure(encoder->name, result);
    if (av->coded_width != frames->width || av->coded_height != frames->height || !av->extradata ||
        av->extradata_size <= 0) {
        return AVERROR_INVALIDDATA;
    }
    s->upload->format = AV_PIX_FMT_NV12;
    s->upload->width = frames->width;
    s->upload->height = frames->height;
    s->upload->linesize[0] = s->upload->linesize[1] = frames->width;
    return PROSPERO_ENCODE_OK;
}

int prospero_encoder_open(ProsperoEncoder** encoder, const ProsperoEncodeConfig* config) {
    if (!encoder || !config) return AVERROR(EINVAL);
    *encoder = NULL;
    ProsperoEncoder* s = calloc(1, sizeof(*s));
    if (!s) return AVERROR(ENOMEM);
    s->upload = av_frame_alloc();
    s->picture = av_frame_alloc();
    s->packet = av_packet_alloc();
    int result = AVERROR(ENOMEM);
    if (!s->upload || !s->picture || !s->packet) goto fail;
    result = open_device(&s->device, config->codec);
    if (result < 0) goto fail;
    result = prospero_encoder_configure(s, config);
    if (result < 0) goto fail;
    *encoder = s;
    return PROSPERO_ENCODE_OK;

fail:
    prospero_encoder_close(s);
    return result;
}

void prospero_encoder_close(ProsperoEncoder* s) {
    if (!s) return;
    av_packet_free(&s->packet);
    av_frame_free(&s->picture);
    av_frame_free(&s->upload);
    avcodec_free_context(&s->codec);
    av_buffer_unref(&s->device);
    free(s);
}

int prospero_encoder_send(ProsperoEncoder* s, const uint8_t* nv12, int64_t pts_us, uint64_t work_id,
                          int sync) {
    if (!nv12) return normalize_result(avcodec_send_frame(s->codec, NULL));

    AVFrame* picture = s->picture;
    int result = av_hwframe_get_buffer(s->codec->hw_frames_ctx, picture, 0);
    if (result < 0) return result;
    /* FFmpeg stages non-refcounted CPU frames before returning. */
    s->upload->data[0] = (uint8_t*)nv12;
    s->upload->data[1] = (uint8_t*)nv12 + (size_t)s->upload->width * s->upload->height;
    result = av_hwframe_transfer_data(picture, s->upload, 0);
    s->upload->data[0] = s->upload->data[1] = NULL;
    if (result < 0) goto done;

    picture->width = s->codec->width;
    picture->height = s->codec->height;
    picture->pts = pts_us;
    picture->pict_type = sync ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    picture->opaque_ref = av_buffer_alloc(sizeof(work_id));
    if (!picture->opaque_ref) {
        result = AVERROR(ENOMEM);
        goto done;
    }
    memcpy(picture->opaque_ref->data, &work_id, sizeof(work_id));
    result = avcodec_send_frame(s->codec, picture);

done:
    av_frame_unref(picture);
    return normalize_result(result);
}

int prospero_encoder_receive(ProsperoEncoder* s, ProsperoEncodedPacket* packet) {
    int result = avcodec_receive_packet(s->codec, s->packet);
    if (result < 0) return normalize_result(result);
    const AVPacket* av = s->packet;
    if (!av->opaque_ref || av->opaque_ref->size != sizeof(packet->work_id) || av->size <= 0) {
        return AVERROR_INVALIDDATA;
    }
    packet->data = av->data;
    packet->size = av->size;
    memcpy(&packet->work_id, av->opaque_ref->data, sizeof(packet->work_id));
    packet->sync = !!(av->flags & AV_PKT_FLAG_KEY);
    return PROSPERO_ENCODE_OK;
}

int prospero_encoder_headers(ProsperoEncoder* s, const uint8_t** data, size_t* size) {
    if (!s->codec->extradata || s->codec->extradata_size <= 0) return AVERROR_INVALIDDATA;
    *data = s->codec->extradata;
    *size = s->codec->extradata_size;
    return PROSPERO_ENCODE_OK;
}
