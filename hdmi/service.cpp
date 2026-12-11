// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0

#include <aidl/android/hardware/tv/hdmi/cec/BnHdmiCec.h>
#include <aidl/android/hardware/tv/hdmi/connection/BnHdmiConnection.h>
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <dirent.h>
#include <fcntl.h>
#include <linux/cec.h>
#include <poll.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

namespace {

namespace cec = aidl::android::hardware::tv::hdmi::cec;
namespace conn = aidl::android::hardware::tv::hdmi::connection;
using android::base::unique_fd;
using ndk::ScopedAStatus;

constexpr int32_t kPortId = 1;
constexpr int32_t kSonyVendorId = 0x080046;
constexpr char kDrmPath[] = "/sys/devices/pci0000:00/0000:00:08.1/0000:20:00.0/drm";
constexpr int kPollMs = 250;

ScopedAStatus invalidPort() {
    return ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
}

ScopedAStatus unsupported() {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

// The HDMI bridge is attached to the internal DP-1 link. The DRM card number
// may change, e.g. if simpledrm registered before amdgpu.
std::string findConnectorStatus() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kDrmPath), closedir);
    if (!dir) return {};
    while (dirent* entry = readdir(dir.get())) {
        const std::string name = entry->d_name;
        if (!android::base::StartsWith(name, "card") || name.size() <= 4 ||
            name.find_first_not_of("0123456789", 4) != std::string::npos) continue;
        const std::string path = std::string(kDrmPath) + "/" + name + "/" + name + "-DP-1/status";
        if (access(path.c_str(), R_OK) == 0) return path;
    }
    return {};
}

struct Adapter {
    explicit Adapter(const std::string& path)
        : rx(open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC)),
          tx(open(path.c_str(), O_RDWR | O_CLOEXEC)) {}
    unique_fd rx;
    unique_fd tx;
};

std::shared_ptr<Adapter> openAdapter() {
    for (int i = 0; i < 32; ++i) {
        auto adapter = std::make_shared<Adapter>("/dev/cec" + std::to_string(i));
        struct cec_caps caps {};
        if (!adapter->rx.ok() || !adapter->tx.ok() ||
            ioctl(adapter->rx.get(), CEC_ADAP_G_CAPS, &caps) ||
            strncmp(caps.name, "ps5-cec", sizeof(caps.name)) != 0 ||
            (caps.capabilities & (CEC_CAP_TRANSMIT | CEC_CAP_LOG_ADDRS)) !=
                (CEC_CAP_TRANSMIT | CEC_CAP_LOG_ADDRS)) continue;
        return adapter;
    }
    return {};
}

class Hdmi final {
  public:
    Hdmi() : worker_(&Hdmi::watch, this) {}
    ~Hdmi() {
        stop_ = true;
        worker_.join();
    }

    bool connected() const { return connected_; }

    uint16_t physicalAddress() const {
        std::lock_guard lock(mutex_);
        uint16_t pa = CEC_PHYS_ADDR_INVALID;
        if (connected_ && adapter_) ioctl(adapter_->rx.get(), CEC_ADAP_G_PHYS_ADDR, &pa);
        return pa;
    }

    cec::Result addAddress(cec::CecLogicalAddress addr) {
        if (addr != cec::CecLogicalAddress::PLAYBACK_1 &&
            addr != cec::CecLogicalAddress::PLAYBACK_2 &&
            addr != cec::CecLogicalAddress::PLAYBACK_3) return cec::Result::FAILURE_INVALID_ARGS;
        std::lock_guard lock(mutex_);
        if (!adapter_ || !enabled_) return cec::Result::FAILURE_INVALID_STATE;
        struct cec_log_addrs addresses {};
        if (ioctl(adapter_->rx.get(), CEC_ADAP_G_LOG_ADDRS, &addresses)) {
            return cec::Result::FAILURE_UNKNOWN;
        }
        // The bridge allocates the wire address itself. The kernel's CEC
        // adapter discovers and claims it; do not spoof an address that it
        // cannot receive on.
        auto requested = static_cast<uint8_t>(addr);
        if (!(addresses.log_addr_mask & (1 << requested))) return cec::Result::FAILURE_BUSY;
        logicalAddress_ = requested;
        return cec::Result::SUCCESS;
    }

    void clearAddress() {
        std::lock_guard lock(mutex_);
        logicalAddress_ = CEC_LOG_ADDR_INVALID;
    }

    void setCecEnabled(bool enabled) {
        std::lock_guard lock(mutex_);
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (!enabled) logicalAddress_ = CEC_LOG_ADDR_INVALID;
        updateModeLocked();
        configureLocked();
    }

    void setFrameworkControl(bool enabled) {
        std::lock_guard lock(mutex_);
        frameworkControl_ = enabled;
        updateModeLocked();
    }

    void setCecCallback(const std::shared_ptr<cec::IHdmiCecCallback>& callback) {
        std::lock_guard lock(mutex_);
        cecCallback_ = callback;
    }

    void setConnectionCallback(const std::shared_ptr<conn::IHdmiConnectionCallback>& callback) {
        std::lock_guard lock(mutex_);
        connectionCallback_ = callback;
    }

    cec::SendMessageResult transmit(const cec::CecMessage& message) {
        using Result = cec::SendMessageResult;
        const int src = static_cast<int>(message.initiator);
        const int dst = static_cast<int>(message.destination);
        if (src < 0 || src > 15 || dst < 0 || dst > 15) return Result::FAIL;

        std::lock_guard sendLock(txMutex_);
        std::shared_ptr<Adapter> adapter;
        {
            std::lock_guard lock(mutex_);
            if (!enabled_ || !frameworkControl_ || !connected_) return Result::FAIL;
            adapter = adapter_;
        }
        if (!adapter) return Result::FAIL;

        struct cec_msg msg {};
        const size_t size = std::min<size_t>(message.body.size(), CEC_MAX_MSG_SIZE - 1);
        msg.len = 1 + size;
        msg.msg[0] = (src << 4) | dst;
        std::copy_n(message.body.begin(), size, msg.msg + 1);
        if (TEMP_FAILURE_RETRY(ioctl(adapter->tx.get(), CEC_TRANSMIT, &msg))) {
            return errno == EBUSY || errno == EAGAIN ? Result::BUSY : Result::FAIL;
        }
        if (msg.tx_status & CEC_TX_STATUS_OK) return Result::SUCCESS;
        if (msg.tx_status & CEC_TX_STATUS_NACK) return Result::NACK;
        if (msg.tx_status & (CEC_TX_STATUS_ARB_LOST | CEC_TX_STATUS_LOW_DRIVE)) return Result::BUSY;
        return Result::FAIL;
    }

  private:
    void updateModeLocked() {
        if (!adapter_) return;
        uint32_t mode = CEC_MODE_INITIATOR;
        if (enabled_ && frameworkControl_) mode |= CEC_MODE_EXCL_FOLLOWER_PASSTHRU;
        if (ioctl(adapter_->rx.get(), CEC_S_MODE, &mode)) PLOG(ERROR) << "CEC_S_MODE";
    }

    void configureLocked() {
        if (!adapter_) return;
        struct cec_log_addrs addresses {};
        if (enabled_) {
            if (ioctl(adapter_->rx.get(), CEC_ADAP_G_LOG_ADDRS, &addresses) == 0 &&
                addresses.num_log_addrs != 0) return;
            addresses = {};
            addresses.cec_version = CEC_OP_CEC_VERSION_1_4;
            addresses.num_log_addrs = 1;
            addresses.vendor_id = kSonyVendorId;
            memcpy(addresses.osd_name, "PS5", sizeof("PS5"));
            addresses.primary_device_type[0] = CEC_OP_PRIM_DEVTYPE_PLAYBACK;
            addresses.log_addr_type[0] = CEC_LOG_ADDR_TYPE_PLAYBACK;
        }
        if (ioctl(adapter_->rx.get(), CEC_ADAP_S_LOG_ADDRS, &addresses) && errno != EBUSY) {
            PLOG(ERROR) << "CEC_ADAP_S_LOG_ADDRS";
        }
    }

    void receive(int fd) {
        for (int i = 0; i < 32; ++i) {
            struct cec_msg msg {};
            if (ioctl(fd, CEC_RECEIVE, &msg)) return;
            if (!(msg.rx_status & CEC_RX_STATUS_OK) || msg.len < 2 || msg.len > CEC_MAX_MSG_SIZE) {
                continue;
            }
            const uint8_t destination = msg.msg[0] & 0xf;
            std::shared_ptr<cec::IHdmiCecCallback> callback;
            {
                std::lock_guard lock(mutex_);
                if (enabled_ && frameworkControl_ && logicalAddress_ != CEC_LOG_ADDR_INVALID &&
                    (destination == logicalAddress_ || destination == CEC_LOG_ADDR_BROADCAST)) {
                    callback = cecCallback_;
                }
            }
            if (!callback) continue;
            cec::CecMessage received;
            received.initiator = static_cast<cec::CecLogicalAddress>(msg.msg[0] >> 4);
            received.destination = static_cast<cec::CecLogicalAddress>(destination);
            received.body.assign(msg.msg + 1, msg.msg + msg.len);
            auto status = callback->onCecMessage(received);
            if (status.getStatus() == STATUS_DEAD_OBJECT) {
                std::lock_guard lock(mutex_);
                if (cecCallback_ == callback) cecCallback_.reset();
            }
        }
    }

    void watch() {
        std::shared_ptr<Adapter> adapter;
        std::string connectorStatus;
        uint16_t lastAddress = CEC_PHYS_ADDR_INVALID;
        while (!stop_) {
            if (!adapter) {
                adapter = openAdapter();
                if (adapter) {
                    std::lock_guard lock(mutex_);
                    adapter_ = adapter;
                    updateModeLocked();
                    if (!enabled_) configureLocked();
                }
            }
            if (connectorStatus.empty()) connectorStatus = findConnectorStatus();
            std::string value;
            if (!connectorStatus.empty() && !android::base::ReadFileToString(connectorStatus, &value)) {
                connectorStatus.clear();
            }
            const bool nowConnected = android::base::Trim(value) == "connected";
            const bool changed = connected_.exchange(nowConnected) != nowConnected;
            const uint16_t address = physicalAddress();
            if (changed || address != lastAddress) {
                lastAddress = address;
                std::shared_ptr<conn::IHdmiConnectionCallback> callback;
                {
                    std::lock_guard lock(mutex_);
                    if (!nowConnected) logicalAddress_ = CEC_LOG_ADDR_INVALID;
                    callback = connectionCallback_;
                }
                if (callback) {
                    auto status = callback->onHotplugEvent(nowConnected, kPortId);
                    if (status.getStatus() == STATUS_DEAD_OBJECT) {
                        std::lock_guard lock(mutex_);
                        if (connectionCallback_ == callback) connectionCallback_.reset();
                    }
                }
            }
            pollfd pfd {adapter ? adapter->rx.get() : -1, POLLIN | POLLPRI, 0};
            if (poll(&pfd, 1, kPollMs) <= 0) continue;
            if (pfd.revents & POLLPRI) {
                struct cec_event event {};
                while (ioctl(pfd.fd, CEC_DQEVENT, &event) == 0) {}
            }
            if (pfd.revents & POLLIN) receive(pfd.fd);
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                std::lock_guard lock(mutex_);
                adapter_.reset();
                adapter.reset();
                logicalAddress_ = CEC_LOG_ADDR_INVALID;
            }
        }
    }

    mutable std::mutex mutex_;
    std::mutex txMutex_;
    std::shared_ptr<Adapter> adapter_;
    std::shared_ptr<cec::IHdmiCecCallback> cecCallback_;
    std::shared_ptr<conn::IHdmiConnectionCallback> connectionCallback_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> connected_{false};
    bool enabled_ = true;
    bool frameworkControl_ = true;
    uint8_t logicalAddress_ = CEC_LOG_ADDR_INVALID;
    std::thread worker_;
};

class CecService final : public cec::BnHdmiCec {
  public:
    explicit CecService(std::shared_ptr<Hdmi> hdmi) : hdmi_(std::move(hdmi)) {}
    ScopedAStatus addLogicalAddress(cec::CecLogicalAddress addr, cec::Result* result) override {
        *result = hdmi_->addAddress(addr);
        return ScopedAStatus::ok();
    }
    ScopedAStatus clearLogicalAddress() override {
        hdmi_->clearAddress();
        return ScopedAStatus::ok();
    }
    ScopedAStatus enableAudioReturnChannel(int32_t port, bool enabled) override {
        if (port != kPortId) return invalidPort();
        return enabled ? unsupported() : ScopedAStatus::ok();
    }
    ScopedAStatus getCecVersion(int32_t* version) override {
        *version = CEC_OP_CEC_VERSION_1_4;
        return ScopedAStatus::ok();
    }
    ScopedAStatus getPhysicalAddress(int32_t* address) override {
        *address = hdmi_->physicalAddress();
        return ScopedAStatus::ok();
    }
    ScopedAStatus getVendorId(int32_t* id) override {
        *id = kSonyVendorId;
        return ScopedAStatus::ok();
    }
    ScopedAStatus sendMessage(const cec::CecMessage& message, cec::SendMessageResult* result) override {
        *result = hdmi_->transmit(message);
        return ScopedAStatus::ok();
    }
    ScopedAStatus setCallback(const std::shared_ptr<cec::IHdmiCecCallback>& callback) override {
        hdmi_->setCecCallback(callback);
        return ScopedAStatus::ok();
    }
    // Menu language and wake by one-touch play are TV sink features.
    ScopedAStatus setLanguage(const std::string&) override { return ScopedAStatus::ok(); }
    ScopedAStatus enableWakeupByOtp(bool) override { return ScopedAStatus::ok(); }
    ScopedAStatus enableCec(bool enabled) override {
        hdmi_->setCecEnabled(enabled);
        return ScopedAStatus::ok();
    }
    ScopedAStatus enableSystemCecControl(bool enabled) override {
        hdmi_->setFrameworkControl(enabled);
        return ScopedAStatus::ok();
    }
  private:
    const std::shared_ptr<Hdmi> hdmi_;
};

class ConnectionService final : public conn::BnHdmiConnection {
  public:
    explicit ConnectionService(std::shared_ptr<Hdmi> hdmi) : hdmi_(std::move(hdmi)) {}
    ScopedAStatus getPortInfo(std::vector<conn::HdmiPortInfo>* ports) override {
        *ports = {{.type = conn::HdmiPortType::OUTPUT, .portId = kPortId, .cecSupported = true,
                   .arcSupported = false, .eArcSupported = false,
                   .physicalAddress = hdmi_->physicalAddress()}};
        return ScopedAStatus::ok();
    }
    ScopedAStatus isConnected(int32_t port, bool* connected) override {
        if (port != kPortId) return invalidPort();
        *connected = hdmi_->connected();
        return ScopedAStatus::ok();
    }
    ScopedAStatus setCallback(const std::shared_ptr<conn::IHdmiConnectionCallback>& callback) override {
        hdmi_->setConnectionCallback(callback);
        return ScopedAStatus::ok();
    }
    ScopedAStatus setHpdSignal(conn::HpdSignal signal, int32_t port) override {
        if (port != kPortId) return invalidPort();
        return signal == conn::HpdSignal::HDMI_HPD_PHYSICAL ? ScopedAStatus::ok() : unsupported();
    }
    ScopedAStatus getHpdSignal(int32_t port, conn::HpdSignal* signal) override {
        if (port != kPortId) return invalidPort();
        *signal = conn::HpdSignal::HDMI_HPD_PHYSICAL;
        return ScopedAStatus::ok();
    }
  private:
    const std::shared_ptr<Hdmi> hdmi_;
};

template <class T>
void registerService(const std::shared_ptr<T>& service) {
    const std::string name = std::string(T::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(service->asBinder().get(), name.c_str()), STATUS_OK);
}

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(2);
    auto hdmi = std::make_shared<Hdmi>();
    auto cec = ndk::SharedRefBase::make<CecService>(hdmi);
    auto connection = ndk::SharedRefBase::make<ConnectionService>(hdmi);
    registerService(cec);
    registerService(connection);
    ABinderProcess_joinThreadPool();
    return 1;
}
