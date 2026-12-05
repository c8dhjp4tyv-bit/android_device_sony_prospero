/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Power.h"

#include <android-base/properties.h>

namespace aidl::android::hardware::power::impl::prospero {

using ::android::base::SetProperty;
using ndk::ScopedAStatus;

namespace {

// init.ps5.rc shows the matching indicator for each value.
constexpr char kIndicatorProp[] = "vendor.prospero.indicator";

ScopedAStatus unsupported() {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace

ScopedAStatus Power::setMode(Mode type, bool enabled) {
    if (type != Mode::INTERACTIVE) {
        return ScopedAStatus::ok();
    }
    if (!enabled) {
        // Pulsing orange while going to sleep; the kernel keeps it steady
        // once the system is suspended.
        SetProperty(kIndicatorProp, "sleep");
        mSleepShown = true;
    } else if (mSleepShown) {
        SetProperty(kIndicatorProp, "awake");
        mSleepShown = false;
    }
    return ScopedAStatus::ok();
}

ScopedAStatus Power::isModeSupported(Mode type, bool* _aidl_return) {
    *_aidl_return = type == Mode::INTERACTIVE;
    return ScopedAStatus::ok();
}

ScopedAStatus Power::setBoost(Boost, int32_t) {
    return ScopedAStatus::ok();
}

ScopedAStatus Power::isBoostSupported(Boost, bool* _aidl_return) {
    *_aidl_return = false;
    return ScopedAStatus::ok();
}

ScopedAStatus Power::createHintSession(int32_t, int32_t, const std::vector<int32_t>&, int64_t,
                                       std::shared_ptr<IPowerHintSession>* _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

ScopedAStatus Power::createHintSessionWithConfig(int32_t, int32_t, const std::vector<int32_t>&,
                                                 int64_t, SessionTag, SessionConfig*,
                                                 std::shared_ptr<IPowerHintSession>* _aidl_return) {
    *_aidl_return = nullptr;
    return unsupported();
}

ScopedAStatus Power::getHintSessionPreferredRate(int64_t*) {
    return unsupported();
}

ScopedAStatus Power::getSessionChannel(int32_t, int32_t, ChannelConfig*) {
    return unsupported();
}

ScopedAStatus Power::closeSessionChannel(int32_t, int32_t) {
    return unsupported();
}

ScopedAStatus Power::getSupportInfo(SupportInfo* _aidl_return) {
    *_aidl_return = {
            .usesSessions = false,
            .modes = 1LL << static_cast<int32_t>(Mode::INTERACTIVE),
            .boosts = 0,
            .sessionHints = 0,
            .sessionModes = 0,
            .sessionTags = 0,
    };
    return ScopedAStatus::ok();
}

ScopedAStatus Power::getCpuHeadroom(const CpuHeadroomParams&, CpuHeadroomResult*) {
    return unsupported();
}

ScopedAStatus Power::getGpuHeadroom(const GpuHeadroomParams&, GpuHeadroomResult*) {
    return unsupported();
}

ScopedAStatus Power::sendCompositionData(const std::vector<CompositionData>&) {
    return unsupported();
}

ScopedAStatus Power::sendCompositionUpdate(const CompositionUpdate&) {
    return unsupported();
}

}  // namespace aidl::android::hardware::power::impl::prospero
