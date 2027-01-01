/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ProsperoVideoCodec {
    PROSPERO_CODEC_AVC,
    PROSPERO_CODEC_HEVC,
    PROSPERO_CODEC_VP9,
} ProsperoVideoCodec;

/* What the decoder and encoder functions return, besides negative FFmpeg errors. */
enum {
    PROSPERO_OK,
    PROSPERO_AGAIN,
    PROSPERO_END,
};

struct AVBufferRef;

/* Opens the GPU, if it has a video queue for |operation|, a VkVideoCodecOperationFlagBitsKHR. */
int prospero_video_open_device(struct AVBufferRef** device, int operation);
/* Turns an FFmpeg result into one of the above. */
int prospero_video_result(int result);

#ifdef __cplusplus
}
#endif
