/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Answers adbd's questions about unknown computers, as system_server does in Android.
class AdbAuthorizer {
  public:
    struct Request {
        uint64_t id;
        std::string fingerprint;
    };

    // |notify| makes the user interface call GetRequest(). It is repeated until there is an answer.
    explicit AdbAuthorizer(std::function<void()> notify);

    static bool IsEnabled();
    void Enable();
    // Also forgets the allowed computers.
    void Disable();

    std::optional<Request> GetRequest();
    // Returns false if the request isn't the current one anymore.
    bool Answer(uint64_t id, bool allow);

    // The public keys that adbd asks about in |data|, each with the comment that follows it.
    static std::vector<std::string> ParseRequests(std::string_view data);
    // As shown by Android: MD5 of the binary key. Empty if the key is invalid.
    static std::string GetFingerprint(std::string_view key);

  private:
    void Run();
    bool Serve(int fd);
    // No value if nobody answered.
    std::optional<bool> Ask(int fd, const std::string& fingerprint);

    const std::function<void()> notify_;
    std::mutex mutex_;
    std::condition_variable answered_;
    std::optional<Request> request_;
    std::optional<bool> answer_;
    uint64_t last_id_ = 0;
    // Not asked about again until ADB is disabled and enabled
    std::set<std::string> refused_keys_;
    std::atomic<int> refused_ = 0;
};
