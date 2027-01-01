/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <linux/input.h>
#include <recovery_ui/ethernet_device.h>
#include <recovery_ui/ethernet_ui.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <thread>

#include "AdbAuthorizer.h"

using namespace std::chrono_literals;

namespace {

constexpr char kInterface[] = "eth0";

// Not a real key. Wakes up the menu, so that it can be replaced by a question.
constexpr int kAdbRequestKey = KEY_MAX + 1;

}  // namespace

class ProsperoRecoveryUI : public EthernetRecoveryUI {
  public:
    // Recovery would restart after a while without input.
    bool IsUsbConnected() override { return true; }

    void SetTitle(const std::vector<std::string>& lines) override {
        std::lock_guard<std::mutex> lock(updateMutex);
        base_title_ = lines;
        EthernetRecoveryUI::SetTitle(lines);
    }

    // The link and DHCP usually need longer than recovery needs to show its menu.
    void UpdateAddresses(const std::vector<std::string>& ipv4, const std::string& ipv6) {
        std::lock_guard<std::mutex> lock(updateMutex);
        if (base_title_.empty() || (ipv4 == ipv4_ && ipv6 == ipv6_)) return;
        ipv4_ = ipv4;
        ipv6_ = ipv6;
        ClearIPAddresses();
        for (const auto& address : ipv4) AddIPv4Address(address);
        SetIPv6LinkLocalAddress(ipv6);
        EthernetRecoveryUI::SetTitle(base_title_);
        update_screen_locked();
    }

    void WakeMenu() { EnqueueKey(kAdbRequestKey); }

    // Asks a question while another menu is waiting for input. The first answer is preselected.
    size_t AskOverMenu(const std::vector<std::string>& headers,
                       const std::vector<std::string>& items,
                       const std::function<int(int, bool)>& key_handler) {
        std::unique_ptr<Menu> menu;
        {
            // UpdateAddresses() may be drawing it.
            std::lock_guard<std::mutex> lock(updateMutex);
            menu = std::move(menu_);
        }
        const size_t chosen = ShowMenu(headers, items, 0, true, key_handler, false);
        // Keys that were meant for the question must not reach the menu.
        FlushKeys();
        {
            std::lock_guard<std::mutex> lock(updateMutex);
            menu_ = std::move(menu);
        }
        Redraw();
        return chosen;
    }

  private:
    std::vector<std::string> base_title_;
    std::vector<std::string> ipv4_;
    std::string ipv6_;
};

class ProsperoDevice : public EthernetDevice {
  public:
    explicit ProsperoDevice(ProsperoRecoveryUI* ui) : EthernetDevice(ui, kInterface), ui_(ui) {}

    void ResetUI(RecoveryUI* ui) override {
        ui_ = nullptr;
        EthernetDevice::ResetUI(ui);
    }

    void PreRecovery() override {
        if (!ui_) return;
        EthernetDevice::PreRecovery();
        Start();
    }

    void PreFastboot() override {
        if (!ui_) return;
        EthernetDevice::PreFastboot();
        Start();
    }

    // Enabling ADB is handled here. Recovery would turn off authentication, which is fine for a
    // cable but not for a network.
    BuiltinAction InvokeMenuItem(size_t menu_position) override {
        const BuiltinAction action = EthernetDevice::InvokeMenuItem(menu_position);
        if (action != ENABLE_ADB) return action;
        if (!adb_) return NO_ACTION;
        if (AdbAuthorizer::IsEnabled()) {
            adb_->Disable();
            ui_->Print("Disabled ADB.\n");
        } else {
            adb_->Enable();
            ui_->Print("Enabled ADB. New computers have to be allowed here.\n");
        }
        GoHome();
        return NO_ACTION;
    }

    const std::vector<std::string>& GetMenuItems() override {
        menu_items_ = EthernetDevice::GetMenuItems();
        if (AdbAuthorizer::IsEnabled()) {
            std::replace(menu_items_.begin(), menu_items_.end(), std::string("Enable ADB"),
                         std::string("Disable ADB"));
        }
        return menu_items_;
    }

    int HandleMenuKey(int key, bool visible) override {
        if (asking_) {
            const auto request = adb_->GetRequest();
            // Timed out, or adbd was stopped
            if (!request || request->id != asking_) return kGoBack;
        } else if (key == kAdbRequestKey && visible) {
            AskForAdb();
        }
        if (key == kAdbRequestKey) return kNoAction;
        return EthernetDevice::HandleMenuKey(key, visible);
    }

  private:
    void Start() {
        if (adb_) return;
        adb_ = std::make_unique<AdbAuthorizer>([this] { ui_->WakeMenu(); });
        std::thread([this] {
            while (true) {
                UpdateAddresses();
                // Lets the question notice that it timed out.
                if (asking_) ui_->WakeMenu();
                std::this_thread::sleep_for(1s);
            }
        }).detach();
    }

    void AskForAdb() {
        const auto request = adb_->GetRequest();
        if (!request) return;
        asking_ = request->id;
        const size_t chosen = ui_->AskOverMenu(
                {"Allow ADB from this computer? It gets full access to this device.",
                 "RSA key fingerprint: " + request->fingerprint},
                {"No", "Yes"},
                [this](int key, bool visible) { return HandleMenuKey(key, visible); });
        asking_ = 0;
        const bool allowed = adb_->Answer(request->id, chosen == 1) && chosen == 1;
        ui_->Print("%s ADB for %s.\n", allowed ? "Allowed" : "Refused",
                   request->fingerprint.c_str());
    }

    void UpdateAddresses() {
        struct ifaddrs* list;
        if (getifaddrs(&list) != 0) return;
        std::vector<std::string> ipv4;
        std::string ipv6;
        for (auto* it = list; it; it = it->ifa_next) {
            if (!it->ifa_addr || std::string(kInterface) != it->ifa_name) continue;
            char address[INET6_ADDRSTRLEN];
            if (it->ifa_addr->sa_family == AF_INET) {
                const auto* in = reinterpret_cast<struct sockaddr_in*>(it->ifa_addr);
                ipv4.push_back(inet_ntop(AF_INET, &in->sin_addr, address, sizeof(address)));
            } else if (it->ifa_addr->sa_family == AF_INET6) {
                const auto* in6 = reinterpret_cast<struct sockaddr_in6*>(it->ifa_addr);
                if (!IN6_IS_ADDR_LINKLOCAL(&in6->sin6_addr)) continue;
                ipv6 = inet_ntop(AF_INET6, &in6->sin6_addr, address, sizeof(address));
            }
        }
        freeifaddrs(list);
        ui_->UpdateAddresses(ipv4, ipv6);
    }

    ProsperoRecoveryUI* ui_;
    std::unique_ptr<AdbAuthorizer> adb_;
    // The request that is on the screen, 0 for none
    std::atomic<uint64_t> asking_ = 0;
    std::vector<std::string> menu_items_;
};

Device* make_device() {
    return new ProsperoDevice(new ProsperoRecoveryUI);
}
