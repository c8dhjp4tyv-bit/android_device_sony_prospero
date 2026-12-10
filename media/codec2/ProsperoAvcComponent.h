/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PROSPERO_AVC_COMPONENT_H
#define PROSPERO_AVC_COMPONENT_H

#include <C2Component.h>
#include <memory>

class C2ReflectorHelper;

namespace android {

inline constexpr char kProsperoAvcName[] = "c2.prospero.avc.decoder";

std::shared_ptr<C2Component> makeProsperoAvcComponent(
        c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector);
std::shared_ptr<C2ComponentInterface> makeProsperoAvcInterface(
        c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector);

}  // namespace android
#endif
