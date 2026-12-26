/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <C2Component.h>
#include <memory>

class C2ReflectorHelper;

namespace android {

inline constexpr char kProsperoAvcEncoderName[] = "c2.prospero.avc.encoder";
inline constexpr char kProsperoHevcEncoderName[] = "c2.prospero.hevc.encoder";

std::shared_ptr<C2Component> makeProsperoEncoderComponent(
        bool hevc, c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector);
std::shared_ptr<C2ComponentInterface> makeProsperoEncoderInterface(
        bool hevc, c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector);

}  // namespace android
