/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PROSPERO_AVC_H
#define PROSPERO_AVC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ProsperoAvc ProsperoAvc;
typedef struct AVBufferRef ProsperoInput;

typedef enum ProsperoVideoCodec {
    PROSPERO_CODEC_AVC,
    PROSPERO_CODEC_HEVC,
    PROSPERO_CODEC_VP9,
} ProsperoVideoCodec;

enum {
    PROSPERO_AVC_OK = 0,
    PROSPERO_AVC_AGAIN = 1,
    PROSPERO_AVC_END = 2,
    PROSPERO_AVC_MAX_WIDTH = 1920,
    PROSPERO_AVC_MAX_HEIGHT = 1080,
    PROSPERO_VIDEO_4K_MAX_WIDTH = 4096,
    PROSPERO_VIDEO_4K_MAX_HEIGHT = 2176,
    PROSPERO_AVC_MAX_CSD = 1U << 20,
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

/* Nonnegative return values are above; negative values are FFmpeg errors.
 * Calls for the same decoder must be serialized. Strides are in bytes. */
typedef struct ProsperoAvcFrame {
    int width;
    int height;
    ProsperoVideoPixelFormat pixel_format;
    int stride_y;
    int stride_uv;
    const uint8_t *y;
    const uint8_t *uv;
    /* ISO 23001-8 values; range is 0 unspecified, 1 limited, 2 full. */
    int color_primaries;
    int color_transfer;
    int color_matrix;
    int color_range;
    ProsperoHdrStaticInfo hdr_static;
    /* Microseconds, or INT64_MIN if unavailable. */
    int64_t pts_us;
    /* Caller-supplied packet identity, preserved across frame reordering. */
    uint64_t work_id;
} ProsperoAvcFrame;

/* width/height and codec configuration may be omitted (0/0 and NULL/0) for
 * Annex B streams with in-band parameter sets. AVCC extradata is optional
 * for Annex B and required when submitting length-prefixed access units. */
int prospero_avc_open(ProsperoAvc **decoder, int width, int height,
                      const uint8_t *extradata, size_t extradata_size);
/* HEVC accepts Annex B or hvcC configuration. VP9 accepts complete samples,
 * including superframes, and does not require configuration out of band. */
int prospero_video_open(ProsperoAvc **decoder, ProsperoVideoCodec codec, int width, int height,
                        const uint8_t *extradata, size_t extradata_size);
void prospero_avc_close(ProsperoAvc *decoder);

/* Submits one complete access unit, copying its bytes. If it returns AGAIN,
 * receive available frames before resubmitting the same packet. Corrupt data
 * is skipped: it is not an error unless nothing decodes for a long time. */
int prospero_avc_send(ProsperoAvc *decoder, const uint8_t *data, size_t size,
                      int64_t pts_us, int64_t dts_us, uint64_t work_id);
/* When requested, a successful submission returns a caller-owned packet token.
 * Once only the caller retains it, no picture can still be emitted for it. */
int prospero_video_send(ProsperoAvc *decoder, const uint8_t *data, size_t size,
                        int64_t pts_us, int64_t dts_us, uint64_t work_id, ProsperoInput **input);
int prospero_video_input_done(const ProsperoInput *input);
void prospero_video_input_free(ProsperoInput *input);
/* After a successful drain, receive until END. */
int prospero_avc_drain(ProsperoAvc *decoder);
/* y and uv are borrowed until the next receive, flush or close. */
int prospero_avc_receive(ProsperoAvc *decoder, ProsperoAvcFrame *frame);
/* Discards buffered frames. The next input must be a random access point. */
void prospero_avc_flush(ProsperoAvc *decoder);

#ifdef __cplusplus
}
#endif
#endif
