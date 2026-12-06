// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace prospero {
// AOSP bootloader_control wire format at misc + 2048 (libboot_control).
using Metadata = std::array<uint8_t, 32>;
constexpr size_t kMetadataOffset = 2048;
uint32_t Crc32(const uint8_t* data, size_t size);
bool Valid(const Metadata& metadata);
void Seal(Metadata* metadata);
Metadata InitialMetadata();
int SelectSlot(const Metadata& metadata);
void RecordAttempt(Metadata* metadata, int slot);
void Invalidate(Metadata* metadata, int slot);
}  // namespace prospero
