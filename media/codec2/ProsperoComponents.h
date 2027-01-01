/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <C2Component.h>

#include <memory>

#include "prospero_video.h"

class C2ReflectorHelper;

namespace android {

struct ProsperoCodecInfo {
    ProsperoVideoCodec codec;
    const char* name;
    const char* mediaType;
};

inline constexpr ProsperoCodecInfo kProsperoDecoders[] = {
        {PROSPERO_CODEC_AVC, "c2.prospero.avc.decoder", "video/avc"},
        {PROSPERO_CODEC_HEVC, "c2.prospero.hevc.decoder", "video/hevc"},
        {PROSPERO_CODEC_VP9, "c2.prospero.vp9.decoder", "video/x-vnd.on2.vp9"},
};

inline constexpr ProsperoCodecInfo kProsperoEncoders[] = {
        {PROSPERO_CODEC_AVC, "c2.prospero.avc.encoder", "video/avc"},
        {PROSPERO_CODEC_HEVC, "c2.prospero.hevc.encoder", "video/hevc"},
};

template <typename T>
using ProsperoFactory = std::shared_ptr<T>(const ProsperoCodecInfo& info, c2_node_id_t id,
                                           const std::shared_ptr<C2ReflectorHelper>& reflector);

ProsperoFactory<C2Component> makeProsperoDecoderComponent, makeProsperoEncoderComponent;
ProsperoFactory<C2ComponentInterface> makeProsperoDecoderInterface, makeProsperoEncoderInterface;

}  // namespace android
