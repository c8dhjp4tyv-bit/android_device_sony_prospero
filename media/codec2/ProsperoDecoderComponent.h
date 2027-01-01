/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PROSPERO_DECODER_COMPONENT_H
#define PROSPERO_DECODER_COMPONENT_H

#include <C2Component.h>
#include <memory>

class C2ReflectorHelper;

namespace android {

enum class ProsperoDecoder { Avc, Hevc, Vp9 };

struct ProsperoDecoderInfo {
    ProsperoDecoder codec;
    const char* name;
    const char* mediaType;
};

inline constexpr ProsperoDecoderInfo kProsperoDecoders[] = {
        {ProsperoDecoder::Avc, "c2.prospero.avc.decoder", "video/avc"},
        {ProsperoDecoder::Hevc, "c2.prospero.hevc.decoder", "video/hevc"},
        {ProsperoDecoder::Vp9, "c2.prospero.vp9.decoder", "video/x-vnd.on2.vp9"},
};

std::shared_ptr<C2Component> makeProsperoDecoderComponent(
        const ProsperoDecoderInfo& info, c2_node_id_t id,
        const std::shared_ptr<C2ReflectorHelper>& reflector);
std::shared_ptr<C2ComponentInterface> makeProsperoDecoderInterface(
        const ProsperoDecoderInfo& info, c2_node_id_t id,
        const std::shared_ptr<C2ReflectorHelper>& reflector);

}  // namespace android
#endif
