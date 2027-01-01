/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <C2Component.h>
#include <C2Config.h>
#include <util/C2InterfaceHelper.h>

#include <atomic>
#include <memory>
#include <vector>

namespace android::prospero {

// One of the |max| components of a codec that can run at the same time. Taken in start() rather
// than at the first picture, so that the framework can reclaim one from another app.
class Session {
  public:
    Session(std::atomic<unsigned>& used, unsigned max) : used_(used), max_(max) {}
    ~Session() { release(); }

    c2_status_t acquire() {
        if (held_.exchange(true)) return C2_BAD_STATE;
        if (used_.fetch_add(1) < max_) return C2_OK;
        release();
        return C2_NO_MEMORY;
    }

    void release() {
        if (held_.exchange(false)) used_.fetch_sub(1);
    }

  private:
    std::atomic<unsigned>& used_;
    const unsigned max_;
    std::atomic_bool held_{false};
};

template <typename T>
using C2P = C2InterfaceHelper::C2P<T>;

template <typename T>
std::vector<C2ParamFieldValues> colorFields(const std::shared_ptr<T>& color) {
    return {C2F(color, range).inRange(C2Color::RANGE_UNSPECIFIED, C2Color::RANGE_OTHER),
            C2F(color, primaries).inRange(C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
            C2F(color, transfer).inRange(C2Color::TRANSFER_UNSPECIFIED, C2Color::TRANSFER_OTHER),
            C2F(color, matrix).inRange(C2Color::MATRIX_UNSPECIFIED, C2Color::MATRIX_OTHER)};
}

template <typename T>
C2R setColor(bool, C2P<T>& me) {
    return me.F(me.v.range)
            .validatePossible(me.v.range)
            .plus(me.F(me.v.primaries).validatePossible(me.v.primaries))
            .plus(me.F(me.v.transfer).validatePossible(me.v.transfer))
            .plus(me.F(me.v.matrix).validatePossible(me.v.matrix));
}

template <typename T>
C2R setPictureSize(bool, const C2P<T>& old, C2P<T>& me) {
    C2R result = C2R::Ok();
    if (!me.F(me.v.width).supportsAtAll(me.v.width)) {
        result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.width)));
        me.set().width = old.v.width;
    }
    if (!me.F(me.v.height).supportsAtAll(me.v.height)) {
        result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.height)));
        me.set().height = old.v.height;
    }
    return result;
}

}  // namespace android::prospero
