/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PROSPERO_DECODER_H
#define PROSPERO_DECODER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ProsperoDecoderContext ProsperoDecoderContext;
typedef struct AVBufferRef ProsperoInput;

typedef enum ProsperoVideoCodec {
    PROSPERO_CODEC_AVC,
    PROSPERO_CODEC_HEVC,
    PROSPERO_CODEC_VP9,
} ProsperoVideoCodec;

enum {
    PROSPERO_DECODER_OK = 0,
    PROSPERO_DECODER_AGAIN = 1,
    PROSPERO_DECODER_END = 2,
    PROSPERO_AVC_MAX_WIDTH = 1920,
    PROSPERO_AVC_MAX_HEIGHT = 1080,
    PROSPERO_VIDEO_4K_MAX_WIDTH = 4096,
    PROSPERO_VIDEO_4K_MAX_HEIGHT = 2176,
    PROSPERO_DECODER_MAX_CSD = 1U << 20,
    PROSPERO_AVC_MAX_AU = 4U << 20,
    PROSPERO_VIDEO_4K_MAX_AU = 8U << 20,
};

typedef enum ProsperoVideoPixelFormat {
    PROSPERO_VIDEO_NV12,
    PROSPERO_VIDEO_P010,
} ProsperoVideoPixelFormat;

typedef struct ProsperoHdrStaticInfo {
    /* Red, green, blue, white. Zero denotes unreported metadata. */
    float chromaticity[4][2];
    float max_luminance;
    float min_luminance;
    float max_cll;
    float max_fall;
} ProsperoHdrStaticInfo;

typedef struct ProsperoVideoFrame {
    int width;
    int height;
    ProsperoVideoPixelFormat pixel_format;
    int stride_y; /* in bytes */
    int stride_uv;
    const uint8_t* y;
    const uint8_t* uv;
    /* ISO 23001-8 values; range is 0 unspecified, 1 limited, 2 full. */
    int color_primaries;
    int color_transfer;
    int color_matrix;
    int color_range;
    ProsperoHdrStaticInfo hdr_static;
    uint64_t work_id; /* of the input that the picture comes from */
} ProsperoVideoFrame;

/* Functions return a PROSPERO_DECODER_ value or a negative FFmpeg error. Calls for the same
 * decoder must be serialized.
 *
 * Input is Annex B, length-prefixed with AVCC or hvcC extradata, or VP9 samples including
 * superframes. Extradata is optional otherwise. */
int prospero_decoder_open(ProsperoDecoderContext** decoder, ProsperoVideoCodec codec,
                          const uint8_t* extradata, size_t extradata_size);
void prospero_decoder_close(ProsperoDecoderContext* decoder);

/* Copies and submits one access unit. After AGAIN, receive pictures and submit it again. Corrupt
 * data is skipped, unless nothing decodes for a long time.
 *
 * |input| is optional. It returns a token that the caller has to free. Once input_done() is true,
 * no more pictures come from this access unit. */
int prospero_decoder_send(ProsperoDecoderContext* decoder, const uint8_t* data, size_t size,
                          uint64_t work_id, ProsperoInput** input);
int prospero_decoder_input_done(const ProsperoInput* input);
void prospero_decoder_input_free(ProsperoInput* input);
/* After a successful drain, receive until END. */
int prospero_decoder_drain(ProsperoDecoderContext* decoder);
/* y and uv are borrowed until the next receive, flush or close. */
int prospero_decoder_receive(ProsperoDecoderContext* decoder, ProsperoVideoFrame* frame);
/* Discards buffered frames. The next input must be a random access point. */
void prospero_decoder_flush(ProsperoDecoderContext* decoder);

#ifdef __cplusplus
}
#endif
#endif
