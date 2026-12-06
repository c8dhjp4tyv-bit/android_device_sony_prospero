// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
#include "metadata.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/reboot.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>

namespace {
std::string ReadFile(const std::string& path) {
    std::string result;
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return result;
    char buf[4096];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) result.append(buf, n);
    close(fd);
    return result;
}

std::string Value(const std::string& text, const std::string& key) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, key.size() + 1, key + "=") == 0) return line.substr(key.size() + 1);
    }
    return {};
}

[[noreturn]] void Stop(const char* reason) {
    std::printf("PS5 A/B: STOP: %s (errno=%d: %s)\n", reason, errno, strerror(errno));
    std::fflush(stdout);
    // Do not reboot-loop, erase metadata or silently select an unverified slot.
    for (;;) pause();
}

bool Exact(int fd, void* buffer, size_t size, off_t offset, bool write_data = false) {
    auto* p = static_cast<uint8_t*>(buffer);
    while (size) {
        ssize_t n = write_data ? pwrite(fd, p, size, offset) : pread(fd, p, size, offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n; size -= n; offset += n;
    }
    return true;
}

std::string Parent(const std::string& path) {
    char* real = realpath(path.c_str(), nullptr);
    if (!real) return {};
    std::string result(real);
    free(real);
    return result.substr(0, result.rfind('/'));
}

std::map<std::string, std::string> Partitions(const std::string& uuid) {
    std::map<std::string, std::string> result;
    DIR* dir = opendir("/sys/class/block");
    if (!dir) return result;
    std::string parent;
    while (auto* entry = readdir(dir)) {
        std::string path = std::string("/sys/class/block/") + entry->d_name;
        if (Value(ReadFile(path + "/uevent"), "PARTUUID") == uuid) {
            if (!parent.empty()) Stop("duplicate boot PARTUUID");
            parent = Parent(path);
        }
    }
    rewinddir(dir);
    while (!parent.empty()) {
        auto* entry = readdir(dir);
        if (!entry) break;
        std::string path = std::string("/sys/class/block/") + entry->d_name;
        if (Parent(path) != parent) continue;
        std::string label = Value(ReadFile(path + "/uevent"), "PARTNAME");
        if (label.empty()) continue;
        if (result.count(label)) Stop("duplicate GPT label on boot disk");
        result[label] = std::string("/dev/") + entry->d_name;
    }
    closedir(dir);
    return result;
}

uint32_t Le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

int Extract(int image, const char* path, uint64_t offset, uint32_t size) {
    int out = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (out < 0) return -1;
    std::array<uint8_t, 65536> buffer;
    bool ok = true;
    while (size && ok) {
        size_t n = std::min<size_t>(size, buffer.size());
        ok = Exact(image, buffer.data(), n, offset);
        size_t done = 0;
        while (ok && done < n) {
            ssize_t written = write(out, buffer.data() + done, n - done);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { ok = false; break; }
            done += written;
        }
        size -= n; offset += n;
    }
    close(out);
    int fd = ok ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    unlink(path);
    return fd;
}

bool Load(const std::string& path, const std::string& incoming, int slot) {
    int image = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (image < 0) return false;
    std::array<uint8_t, 1648> h{};
    uint64_t capacity = 0;
    bool ok = Exact(image, h.data(), h.size(), 0) &&
              ioctl(image, BLKGETSIZE64, &capacity) == 0 &&
              memcmp(h.data(), "ANDROID!", 8) == 0 && Le32(h.data() + 40) == 1 &&
              Le32(h.data() + 1644) == h.size();
    uint32_t kernel_size = Le32(h.data() + 8), ramdisk_size = Le32(h.data() + 16);
    uint32_t page = Le32(h.data() + 36);
    ok = ok && (page == 2048 || page == 4096) && kernel_size && ramdisk_size &&
         !Le32(h.data() + 24) && !Le32(h.data() + 1632);  // no second stage or recovery DTBO
    uint64_t ramdisk_offset = uint64_t(page) + ((uint64_t(kernel_size) + page - 1) & ~(uint64_t(page) - 1));
    ok = ok && ramdisk_offset + ramdisk_size <= capacity;
    if (!ok) { close(image); errno = EINVAL; return false; }

    std::string cmd(reinterpret_cast<char*>(h.data() + 64), strnlen(reinterpret_cast<char*>(h.data() + 64), 512));
    std::string extra(reinterpret_cast<char*>(h.data() + 608), strnlen(reinterpret_cast<char*>(h.data() + 608), 1024));
    if (!extra.empty()) cmd += extra;
    // Keep loader-provided video/memory/disk arguments, never an old Android slot.
    std::istringstream in(incoming);
    std::string token;
    while (in >> token) {
        if (token.rfind("androidboot.", 0) == 0 && token.rfind("androidboot.boot_part_uuid=", 0) != 0) continue;
        if (token.rfind("rdinit=", 0) == 0 || token.rfind("init=", 0) == 0) continue;
        cmd += " " + token;
    }
    cmd += std::string(" androidboot.slot_suffix=_") + char('a' + slot);
    cmd += " rdinit=/init";
    int kernel = Extract(image, "/slot-kernel", page, kernel_size);
    int ramdisk = Extract(image, "/slot-ramdisk", ramdisk_offset, ramdisk_size);
    close(image);
    ok = kernel >= 0 && ramdisk >= 0 && cmd.size() < 4096;
    if (ok) {
        std::printf("PS5 A/B: loading slot _%c (%u-byte kernel, %u-byte ramdisk)\n", 'a' + slot, kernel_size, ramdisk_size);
        std::fflush(stdout);
        ok = syscall(SYS_kexec_file_load, kernel, ramdisk, cmd.size() + 1, cmd.c_str(), 0) == 0;
    }
    int error = errno;
    if (kernel >= 0) close(kernel);
    if (ramdisk >= 0) close(ramdisk);
    errno = error;
    return ok;
}
}  // namespace

int main() {
    if (getpid() != 1) { std::fprintf(stderr, "Only run as bootstrap PID 1\n"); return 1; }
    mkdir("/dev", 0755); mkdir("/proc", 0555); mkdir("/sys", 0555);
    if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, nullptr) ||
        mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) ||
        mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr)) Stop("mount bootstrap filesystems");
    int console = open("/dev/console", O_RDWR);
    if (console >= 0) {
        dup2(console, STDIN_FILENO); dup2(console, STDOUT_FILENO); dup2(console, STDERR_FILENO);
        if (console > STDERR_FILENO) close(console);
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::puts("PS5 A/B: bootstrap AB1");
    std::string cmdline = ReadFile("/proc/cmdline");
    std::istringstream in(cmdline);
    std::string token, uuid;
    while (in >> token) {
        constexpr char key[] = "androidboot.boot_part_uuid=";
        if (token.rfind(key, 0) == 0) uuid = token.substr(sizeof(key) - 1);
    }
    if (uuid.empty()) Stop("missing boot PARTUUID");
    std::map<std::string, std::string> parts;
    for (int tries = 0; tries < 60; ++tries) {
        parts = Partitions(uuid);
        if (parts.count("misc") && parts.count("boot_a") && parts.count("boot_b")) break;
        sleep(1);
    }
    if (!parts.count("misc") || !parts.count("boot_a") || !parts.count("boot_b")) Stop("boot disk partitions not found after 60 seconds");
    int misc = open(parts.at("misc").c_str(), O_RDWR | O_SYNC | O_CLOEXEC);
    prospero::Metadata metadata;
    if (misc < 0 || !Exact(misc, metadata.data(), metadata.size(), prospero::kMetadataOffset) ||
        !prospero::Valid(metadata)) Stop("invalid boot control metadata; repair offline");
    char command[32]{};
    if (!Exact(misc, command, sizeof(command), 0)) Stop("cannot read BCB");
    if (command[0]) Stop("BCB recovery/bootloader commands are not implemented; request preserved");

    // A source slot is no longer a rollback target once snapshot merging starts.
    std::array<uint8_t, 64> virtual_ab{};
    if (!Exact(misc, virtual_ab.data(), virtual_ab.size(), 32768)) Stop("cannot read Virtual A/B state");
    int merging_slot = -1;
    if (std::any_of(virtual_ab.begin(), virtual_ab.end(), [](uint8_t b) { return b != 0; })) {
        if (virtual_ab[0] != 2 || Le32(virtual_ab.data() + 1) != 0x56740ab0 ||
            virtual_ab[5] > 4 || virtual_ab[6] > 1) Stop("invalid Virtual A/B state");
        if (virtual_ab[5] == 3) merging_slot = virtual_ab[6];
    }
    auto candidates = metadata;
    for (int attempt = 0; attempt < 2; ++attempt) {
        int slot = prospero::SelectSlot(candidates);
        if (slot < 0) Stop("no bootable slot");
        if (merging_slot >= 0 && slot != merging_slot) Stop("refusing rollback during snapshot merge");
        if (Load(parts.at(slot ? "boot_b" : "boot_a"), cmdline, slot)) {
            prospero::RecordAttempt(&metadata, slot);
            if (!Exact(misc, metadata.data(), metadata.size(), prospero::kMetadataOffset, true) || fsync(misc)) Stop("cannot persist boot attempt");
            close(misc);
            sync();
            std::printf("PS5 A/B: starting slot _%c via kexec\n", 'a' + slot);
            reboot(LINUX_REBOOT_CMD_KEXEC);
            Stop("kexec reboot returned");
        }
        std::printf("PS5 A/B: slot _%c load failed: %s\n", 'a' + slot, strerror(errno));
        // Loading can fail for environmental reasons too; do not persist an invalidation.
        prospero::Invalidate(&candidates, slot);
    }
    Stop("both slots failed to load; on-disk metadata unchanged");
}
