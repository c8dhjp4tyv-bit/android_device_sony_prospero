/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Thermal.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>

#include <dirent.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace aidl::android::hardware::thermal::impl::prospero {

using ::android::base::ParseInt;
using ::android::base::ReadFileToString;
using ::android::base::Trim;
using ndk::ScopedAStatus;

namespace {

// The EMC and GPU both measure the SoC die temperature.
constexpr char kFanHwmon[] = "/sys/devices/platform/ps5-fan/hwmon";
constexpr char kGpu[] = "/sys/devices/pci0000:00/0000:00:08.1/0000:20:00.0";

// ps5_gpufreq limits the GPU clock to maintain the target temperature.
constexpr char kTempLimit[] = "/sys/module/ps5_gpufreq/parameters/temp_limit";
constexpr auto kPollInterval = std::chrono::seconds(5);
constexpr ThrottlingSeverity kThrottled = ThrottlingSeverity::MODERATE;

std::string findHwmon(const std::string& parent) {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(parent.c_str()), closedir);
    if (!dir) return {};

    while (dirent* entry = readdir(dir.get())) {
        if (::android::base::StartsWith(entry->d_name, "hwmon")) {
            return parent + "/" + entry->d_name;
        }
    }
    return {};
}

bool readInt(const std::string& path, int* out) {
    std::string value;
    return ReadFileToString(path, &value) && ParseInt(Trim(value), out);
}

float readTempLimit() {
    int limit;
    return readInt(kTempLimit, &limit) ? limit : NAN;
}

TemperatureThreshold threshold(const std::string& name, TemperatureType type, float limit,
                               float critical) {
    TemperatureThreshold out;
    out.name = name;
    out.type = type;
    out.hotThrottlingThresholds.assign(7, NAN);
    out.coldThrottlingThresholds.assign(7, NAN);

    if (type == TemperatureType::GPU) {
        out.hotThrottlingThresholds[static_cast<int>(kThrottled)] = limit;
    } else if (type == TemperatureType::CPU) {
        out.hotThrottlingThresholds[static_cast<int>(ThrottlingSeverity::CRITICAL)] = critical;
    }

    return out;
}

ScopedAStatus illegalArgument(const char* message) {
    return ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, message);
}

template <typename R, typename C>
bool isRegistered(const std::vector<R>& registrations, const std::shared_ptr<C>& callback) {
    return std::any_of(registrations.begin(), registrations.end(),
                       [&](const R& r) { return r.callback->asBinder() == callback->asBinder(); });
}

}  // namespace

Thermal::Thermal() {
    std::string fan = findHwmon(kFanHwmon);
    std::string gpu = findHwmon(std::string(kGpu) + "/hwmon");
    CHECK(!fan.empty() && !gpu.empty()) << "SoC sensors are missing";

    sensors_ = {
            {"soc", TemperatureType::CPU, fan + "/temp1_input"},
            {"gpu", TemperatureType::GPU, gpu + "/temp1_input"},
    };

    fan_path_ = fan + "/pwm1";
    throttled_path_ = std::string(kGpu) + "/ps5-gpufreq/thermal_throttled";

    int critical;
    if (readInt(fan + "/temp1_crit", &critical)) {
        critical_ = critical / 1000.0f;
    }

    fan_value_ = readFan().value;
    poller_ = std::thread(&Thermal::poll, this);
}

Thermal::~Thermal() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }

    stop_cv_.notify_all();
    poller_.join();
}

Temperature Thermal::readTemperature(const Sensor& sensor, bool throttled) const {
    Temperature out;
    out.name = sensor.name;
    out.type = sensor.type;

    int millidegrees;
    out.value = readInt(sensor.path, &millidegrees) ? millidegrees / 1000.0f : NAN;

    if (sensor.type == TemperatureType::CPU && out.value >= critical_) {
        out.throttlingStatus = ThrottlingSeverity::CRITICAL;
    } else {
        out.throttlingStatus = sensor.type == TemperatureType::GPU && throttled
                                       ? kThrottled
                                       : ThrottlingSeverity::NONE;
    }

    return out;
}

CoolingDevice Thermal::readFan() {
    int pwm;
    CoolingDevice out;
    out.type = CoolingType::FAN;
    out.name = "fan";

    // Keep the last reading if the EMC does not respond.
    out.value = readInt(fan_path_, &pwm) ? pwm : fan_value_.load();

    return out;
}

void Thermal::poll() {
    std::vector<ThrottlingSeverity> last(sensors_.size(), ThrottlingSeverity::NONE);
    float limit = readTempLimit();
    std::unique_lock<std::mutex> lock(mutex_);

    while (!stop_cv_.wait_for(lock, kPollInterval, [this] { return stop_; })) {
        auto thermal = thermal_callbacks_;
        auto cooling = cooling_callbacks_;
        lock.unlock();

        int value;
        bool now_throttled = readInt(throttled_path_, &value) && value;
        float now_limit = readTempLimit();
        bool limit_changed = !(now_limit == limit || (std::isnan(now_limit) && std::isnan(limit)));

        CoolingDevice fan = readFan();
        std::vector<std::shared_ptr<ndk::ICInterface>> dead;

        for (size_t i = 0; i < sensors_.size(); ++i) {
            const Sensor& sensor = sensors_[i];
            Temperature temperature = readTemperature(sensor, now_throttled);

            for (const auto& r : thermal) {
                if (r.type && *r.type != sensor.type) continue;

                ScopedAStatus status = ScopedAStatus::ok();

                if (temperature.throttlingStatus != last[i]) {
                    status = r.callback->notifyThrottling(temperature);
                }

                if (status.isOk() && limit_changed && sensor.type == TemperatureType::GPU) {
                    status = r.callback->notifyThresholdChanged(
                            threshold(sensor.name, sensor.type, now_limit, critical_));
                }

                if (status.getStatus() == STATUS_DEAD_OBJECT) {
                    dead.push_back(r.callback);
                }
            }

            last[i] = temperature.throttlingStatus;
        }

        for (const auto& r : cooling) {
            if (fan.value == fan_value_ || (r.type && *r.type != fan.type)) continue;

            if (r.callback->notifyCoolingDeviceChanged(fan).getStatus() == STATUS_DEAD_OBJECT) {
                dead.push_back(r.callback);
            }
        }

        limit = now_limit;
        fan_value_ = fan.value;

        lock.lock();

        auto isDead = [&](const auto& r) {
            return std::find(dead.begin(), dead.end(), r.callback) != dead.end();
        };

        std::erase_if(thermal_callbacks_, isDead);
        std::erase_if(cooling_callbacks_, isDead);
    }
}

ScopedAStatus Thermal::getCoolingDevices(std::vector<CoolingDevice>* out) {
    *out = {readFan()};
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::getCoolingDevicesWithType(CoolingType type,
                                                 std::vector<CoolingDevice>* out) {
    out->clear();
    if (type == CoolingType::FAN) out->push_back(readFan());
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::getTemperatures(std::vector<Temperature>* out) {
    int value;
    bool throttled = readInt(throttled_path_, &value) && value;

    out->clear();
    for (const Sensor& sensor : sensors_) {
        out->push_back(readTemperature(sensor, throttled));
    }

    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::getTemperaturesWithType(TemperatureType type,
                                               std::vector<Temperature>* out) {
    getTemperatures(out);
    std::erase_if(*out, [type](const Temperature& t) { return t.type != type; });
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::getTemperatureThresholds(std::vector<TemperatureThreshold>* out) {
    float limit = readTempLimit();

    out->clear();
    for (const Sensor& sensor : sensors_) {
        out->push_back(threshold(sensor.name, sensor.type, limit, critical_));
    }

    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::getTemperatureThresholdsWithType(TemperatureType type,
                                                        std::vector<TemperatureThreshold>* out) {
    getTemperatureThresholds(out);
    std::erase_if(*out, [type](const TemperatureThreshold& t) { return t.type != type; });
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::addThermalCallback(const std::shared_ptr<IThermalChangedCallback>& callback,
                                          std::optional<TemperatureType> type) {
    if (!callback) return illegalArgument("Invalid nullptr callback");

    std::lock_guard<std::mutex> lock(mutex_);

    if (isRegistered(thermal_callbacks_, callback)) {
        return illegalArgument("Callback already registered");
    }

    thermal_callbacks_.push_back({callback, type});
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::registerThermalChangedCallback(
        const std::shared_ptr<IThermalChangedCallback>& callback) {
    return addThermalCallback(callback, std::nullopt);
}

ScopedAStatus Thermal::registerThermalChangedCallbackWithType(
        const std::shared_ptr<IThermalChangedCallback>& callback, TemperatureType type) {
    return addThermalCallback(callback, type);
}

ScopedAStatus Thermal::unregisterThermalChangedCallback(
        const std::shared_ptr<IThermalChangedCallback>& callback) {
    if (!callback) return illegalArgument("Invalid nullptr callback");

    std::lock_guard<std::mutex> lock(mutex_);

    if (!isRegistered(thermal_callbacks_, callback)) {
        return illegalArgument("Callback wasn't registered");
    }

    std::erase_if(thermal_callbacks_, [&](const ThermalRegistration& r) {
        return r.callback->asBinder() == callback->asBinder();
    });

    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::registerCoolingDeviceChangedCallbackWithType(
        const std::shared_ptr<ICoolingDeviceChangedCallback>& callback, CoolingType type) {
    if (!callback) return illegalArgument("Invalid nullptr callback");

    std::lock_guard<std::mutex> lock(mutex_);

    if (isRegistered(cooling_callbacks_, callback)) {
        return illegalArgument("Callback already registered");
    }

    cooling_callbacks_.push_back({callback, type});
    return ScopedAStatus::ok();
}

ScopedAStatus Thermal::unregisterCoolingDeviceChangedCallback(
        const std::shared_ptr<ICoolingDeviceChangedCallback>& callback) {
    if (!callback) return illegalArgument("Invalid nullptr callback");

    std::lock_guard<std::mutex> lock(mutex_);

    if (!isRegistered(cooling_callbacks_, callback)) {
        return illegalArgument("Callback wasn't registered");
    }

    std::erase_if(cooling_callbacks_, [&](const CoolingRegistration& r) {
        return r.callback->asBinder() == callback->asBinder();
    });

    return ScopedAStatus::ok();
}

// The PS5 has no skin temperature sensor or forecasting model.
ScopedAStatus Thermal::forecastSkinTemperature(int32_t, float*) {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace aidl::android::hardware::thermal::impl::prospero
