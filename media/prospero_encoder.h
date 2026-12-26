/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ProsperoEncoder ProsperoEncoder;

typedef enum {
    PROSPERO_ENCODE_AVC,
    PROSPERO_ENCODE_HEVC,
} ProsperoEncodeCodec;

typedef enum {
    PROSPERO_ENCODE_AVC_CONSTRAINED_BASELINE,
    PROSPERO_ENCODE_AVC_BASELINE,
    PROSPERO_ENCODE_AVC_MAIN,
    PROSPERO_ENCODE_AVC_HIGH,
    PROSPERO_ENCODE_HEVC_MAIN,
} ProsperoEncodeProfile;

enum {
    PROSPERO_ENCODE_OK,
    PROSPERO_ENCODE_AGAIN,
    PROSPERO_ENCODE_END,
    PROSPERO_ENCODE_MAX_WIDTH = 1920,
    PROSPERO_ENCODE_MAX_HEIGHT = 1088,
    PROSPERO_ENCODE_MAX_FPS = 30,
    PROSPERO_ENCODE_MIN_BITRATE = 16000,
    PROSPERO_ENCODE_MAX_BITRATE = 12000000,
    PROSPERO_ENCODE_MAX_GOP = 32768,
};

typedef struct ProsperoEncodeConfig {
    ProsperoEncodeCodec codec;
    ProsperoEncodeProfile profile;
    int level_idc;
    int width;
    int height;
    double frame_rate;
    int bitrate;
    int peak_bitrate;
    int cbr;
    int gop_size;
    int primaries;  /* ISO/IEC 23091-2 values */
    int transfer;
    int matrix;
    int full_range;
#ifdef __cplusplus
    bool operator==(const ProsperoEncodeConfig&) const = default;
#endif
} ProsperoEncodeConfig;

typedef struct {
    const uint8_t* data;
    size_t size;
    uint64_t work_id;
    int sync;
} ProsperoEncodedPacket;

static inline int prospero_encoder_coded_width(ProsperoEncodeCodec codec, int width) {
    const int alignment = codec == PROSPERO_ENCODE_AVC ? 16 : 64;
    return (width + alignment - 1) & -alignment;
}

static inline int prospero_encoder_coded_height(int height) {
    return (height + 15) & ~15;
}

int prospero_encoder_open(ProsperoEncoder** encoder, const ProsperoEncodeConfig* config);
/* Reuse the device after draining the old session. The new stream starts with an IDR. */
int prospero_encoder_configure(ProsperoEncoder* encoder, const ProsperoEncodeConfig* config);
void prospero_encoder_close(ProsperoEncoder* encoder);
/* Input is tightly packed, padded NV12 at the coded dimensions. NULL starts draining. */
int prospero_encoder_send(ProsperoEncoder* encoder, const uint8_t* nv12, int64_t pts_us,
                          uint64_t work_id, int sync);
/* Data is borrowed until the next receive, configure or close. */
int prospero_encoder_receive(ProsperoEncoder* encoder, ProsperoEncodedPacket* packet);
/* Annex B SPS/PPS (AVC) or VPS/SPS/PPS (HEVC). Borrowed until configure or close. */
int prospero_encoder_headers(ProsperoEncoder* encoder, const uint8_t** data, size_t* size);

#ifdef __cplusplus
}
#endif
