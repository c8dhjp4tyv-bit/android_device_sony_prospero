/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/thermal/BnThermal.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace aidl::android::hardware::thermal::impl::prospero {

class Thermal : public BnThermal {
  public:
    Thermal();
    ~Thermal() override;

    ndk::ScopedAStatus getCoolingDevices(std::vector<CoolingDevice>* out) override;
    ndk::ScopedAStatus getCoolingDevicesWithType(CoolingType type,
                                                 std::vector<CoolingDevice>* out) override;
    ndk::ScopedAStatus getTemperatures(std::vector<Temperature>* out) override;
    ndk::ScopedAStatus getTemperaturesWithType(TemperatureType type,
                                               std::vector<Temperature>* out) override;
    ndk::ScopedAStatus getTemperatureThresholds(std::vector<TemperatureThreshold>* out) override;
    ndk::ScopedAStatus getTemperatureThresholdsWithType(
            TemperatureType type, std::vector<TemperatureThreshold>* out) override;
    ndk::ScopedAStatus registerThermalChangedCallback(
            const std::shared_ptr<IThermalChangedCallback>& callback) override;
    ndk::ScopedAStatus registerThermalChangedCallbackWithType(
            const std::shared_ptr<IThermalChangedCallback>& callback,
            TemperatureType type) override;
    ndk::ScopedAStatus unregisterThermalChangedCallback(
            const std::shared_ptr<IThermalChangedCallback>& callback) override;
    ndk::ScopedAStatus registerCoolingDeviceChangedCallbackWithType(
            const std::shared_ptr<ICoolingDeviceChangedCallback>& callback,
            CoolingType type) override;
    ndk::ScopedAStatus unregisterCoolingDeviceChangedCallback(
            const std::shared_ptr<ICoolingDeviceChangedCallback>& callback) override;
    ndk::ScopedAStatus forecastSkinTemperature(int32_t forecastSeconds, float* out) override;

  private:
    struct Sensor {
        std::string name;
        TemperatureType type;
        std::string path;
    };

    template <typename T, typename Type>
    struct Registration {
        std::shared_ptr<T> callback;
        std::optional<Type> type;
    };

    using ThermalRegistration = Registration<IThermalChangedCallback, TemperatureType>;
    using CoolingRegistration = Registration<ICoolingDeviceChangedCallback, CoolingType>;

    Temperature readTemperature(const Sensor& sensor, bool throttled) const;
    CoolingDevice readFan();
    template <typename R, typename T>
    ndk::ScopedAStatus addCallback(std::vector<R>& list, const std::shared_ptr<T>& callback,
                                   decltype(R::type) type);
    template <typename R, typename T>
    ndk::ScopedAStatus removeCallback(std::vector<R>& list, const std::shared_ptr<T>& callback);
    void poll();

    std::vector<Sensor> sensors_;
    std::string fan_path_;
    float critical_ = std::numeric_limits<float>::quiet_NaN();
    std::string throttled_path_;
    std::atomic<int64_t> fan_value_ = 0;

    std::mutex mutex_;  // Protects callback lists and stop_.
    std::vector<ThermalRegistration> thermal_callbacks_;
    std::vector<CoolingRegistration> cooling_callbacks_;
    bool stop_ = false;
    std::condition_variable stop_cv_;
    std::thread poller_;
};

}  // namespace aidl::android::hardware::thermal::impl::prospero
