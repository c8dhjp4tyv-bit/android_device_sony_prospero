/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "AdbAuthorizer.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>
#include <android-base/unique_fd.h>
#include <dlfcn.h>
#include <openssl/md5.h>
#include <poll.h>
#include <resolv.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

#include <chrono>
#include <thread>

using namespace std::chrono_literals;
using android::base::unique_fd;

namespace {

// adbd reads allowed keys from here. In recovery this is in RAM, so they are gone after a restart.
constexpr char kKeysPath[] = "/adb_keys";
constexpr char kNewKeysPath[] = "/adb_keys.new";

constexpr auto kAnswerTimeout = 60s;
// Someone who keeps asking must not be able to wear the user down.
constexpr int kMaxRefused = 3;

// ANDROID_PUBKEY_ENCODED_SIZE for RSA-2048, and its length in base64.
constexpr size_t kKeySize = 524;
constexpr size_t kEncodedKeySize = 700;

// b64_pton() wants room for one byte more.
using DecodedKey = uint8_t[kKeySize + 1];

bool DecodeKey(std::string_view key, DecodedKey& out) {
    if (key.size() < kEncodedKeySize) return false;
    const std::string encoded(key.substr(0, kEncodedKeySize));
    return b64_pton(encoded.c_str(), out, sizeof(out)) == static_cast<int>(kKeySize);
}

// Recovery only links this library against its own parts, but has libcrypto loaded.
decltype(&MD5) GetMd5() {
    static const auto md5 = [] {
        void* handle = dlopen("libcrypto.so", RTLD_NOW);
        return reinterpret_cast<decltype(&MD5)>(handle ? dlsym(handle, "MD5") : nullptr);
    }();
    return md5;
}

unique_fd ConnectToAdbd() {
    unique_fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    const struct sockaddr_un addr = {.sun_family = AF_UNIX, .sun_path = "/dev/socket/adbd"};
    if (connect(fd.get(), reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        fd.reset();
    }
    return fd;
}

std::string ReadAllowedKeys() {
    std::string keys;
    // Not following links: the ramdisk has one to a file on the product partition.
    android::base::ReadFileToString(kKeysPath, &keys);
    return keys;
}

bool AllowKey(const std::string& key) {
    const std::string keys = ReadAllowedKeys() + key.substr(0, kEncodedKeySize) + "\n";
    if (!android::base::WriteStringToFile(keys, kNewKeysPath, 0600, 0, 0) ||
        rename(kNewKeysPath, kKeysPath) != 0) {
        PLOG(ERROR) << "Failed to write " << kKeysPath;
        unlink(kNewKeysPath);
        return false;
    }
    return true;
}

// adbd takes everything it reads at once for one message, so wait until it has read this one.
bool Send(int fd, const std::string& message) {
    if (!android::base::WriteStringToFd(message, fd)) return false;
    for (int i = 0; i < 100; ++i) {
        int unread;
        if (ioctl(fd, TIOCOUTQ, &unread) != 0) return false;
        if (unread == 0) return true;
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

}  // namespace

AdbAuthorizer::AdbAuthorizer(std::function<void()> notify) : notify_(std::move(notify)) {
    std::thread(&AdbAuthorizer::Run, this).detach();
}

bool AdbAuthorizer::IsEnabled() {
    return android::base::GetProperty("sys.usb.config", "") == "adb";
}

void AdbAuthorizer::Enable() {
    refused_ = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        refused_keys_.clear();
    }
    android::base::SetProperty("sys.usb.config", "adb");
}

void AdbAuthorizer::Disable() {
    android::base::SetProperty("sys.usb.config", "none");
    unlink(kKeysPath);
}

std::optional<AdbAuthorizer::Request> AdbAuthorizer::GetRequest() {
    std::lock_guard<std::mutex> lock(mutex_);
    return request_;
}

bool AdbAuthorizer::Answer(uint64_t id, bool allow) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!request_ || request_->id != id) return false;
    answer_ = allow;
    answered_.notify_one();
    return true;
}

std::vector<std::string> AdbAuthorizer::ParseRequests(std::string_view data) {
    std::vector<std::string> requests;
    DecodedKey decoded;
    bool in_request = false;
    // Messages have no length. Several can arrive at once, so look for a type followed by a key.
    for (size_t i = 0; i < data.size();) {
        const std::string_view type = data.substr(i, 2);
        if ((type == "PK" || type == "CK" || type == "DC") &&
            DecodeKey(data.substr(i + 2), decoded)) {
            in_request = type == "PK";
            if (in_request) requests.emplace_back(data.substr(i + 2, kEncodedKeySize));
            i += 2 + kEncodedKeySize;
        } else {
            if (in_request) requests.back() += data[i];
            ++i;
        }
    }
    return requests;
}

std::string AdbAuthorizer::GetFingerprint(std::string_view key) {
    DecodedKey decoded;
    if (!DecodeKey(key, decoded) || !GetMd5()) return "";
    uint8_t digest[MD5_DIGEST_LENGTH];
    GetMd5()(decoded, kKeySize, digest);
    std::string fingerprint;
    for (uint8_t byte : digest) {
        android::base::StringAppendF(&fingerprint, "%s%02X", fingerprint.empty() ? "" : ":", byte);
    }
    return fingerprint;
}

void AdbAuthorizer::Run() {
    while (true) {
        std::this_thread::sleep_for(200ms);
        if (!IsEnabled()) continue;
        const unique_fd fd = ConnectToAdbd();
        if (fd < 0) continue;
        while (Serve(fd.get())) {
        }
    }
}

// Returns false when the connection to adbd is lost or not usable anymore.
bool AdbAuthorizer::Serve(int fd) {
    char buffer[16384];
    ssize_t size = TEMP_FAILURE_RETRY(read(fd, buffer, sizeof(buffer)));
    if (size <= 0) return false;

    for (const auto& key : ParseRequests(std::string_view(buffer, size))) {
        const std::string fingerprint = GetFingerprint(key);
        const std::string bare_key = key.substr(0, kEncodedKeySize);
        // A computer that connects twice before there is an answer makes two requests.
        const bool known = ReadAllowedKeys().find(bare_key) != std::string::npos;
        bool refused_before;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            refused_before = refused_keys_.count(bare_key) != 0;
        }
        std::optional<bool> answer;
        if (known || refused_before || fingerprint.empty()) {
            answer = known;
        } else {
            answer = Ask(fd, fingerprint);
            LOG(INFO) << (answer.value_or(false) ? "Allowed" : "Refused") << " ADB for "
                      << fingerprint;
            if (answer && !*answer) {
                std::lock_guard<std::mutex> lock(mutex_);
                refused_keys_.insert(bare_key);
            }
        }
        if (answer.value_or(false)) {
            refused_ = 0;
            // adbd would accept "OK" without a proof that the computer owns the key it sent. Store
            // the key and drop the connection instead: the computer connects again and signs.
            if ((!known && !AllowKey(key)) || !Send(fd, "DD" + key)) return false;
        } else if (!refused_before && ++refused_ >= kMaxRefused) {
            LOG(ERROR) << "Too many refused requests, disabled ADB";
            Disable();
            return false;
        }
        // Lets adbd ask for the next computer.
        if (!Send(fd, "NO")) return false;
    }
    return true;
}

std::optional<bool> AdbAuthorizer::Ask(int fd, const std::string& fingerprint) {
    std::unique_lock<std::mutex> lock(mutex_);
    request_ = Request{++last_id_, fingerprint};
    answer_.reset();

    const auto deadline = std::chrono::steady_clock::now() + kAnswerTimeout;
    while (!answer_ && std::chrono::steady_clock::now() < deadline) {
        lock.unlock();
        notify_();
        // adbd was stopped
        struct pollfd pfd = {.fd = fd, .events = POLLRDHUP};
        const bool lost = poll(&pfd, 1, 0) > 0;
        lock.lock();
        if (lost) break;
        answered_.wait_for(lock, 1s, [this] { return answer_.has_value(); });
    }

    const auto answer = answer_;
    request_.reset();
    answer_.reset();
    lock.unlock();
    notify_();
    return answer;
}
