// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
#include "metadata.h"

namespace prospero {
uint32_t Crc32(const uint8_t* data, size_t size) {
    uint32_t crc = ~0u;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
        }
    }
    return ~crc;
}

void Seal(Metadata* m) {
    uint32_t crc = Crc32(m->data(), 28);
    for (int i = 0; i < 4; ++i) (*m)[28 + i] = crc >> (8 * i);
}

bool Valid(const Metadata& m) {
    if (m[4] != 'B' || m[5] != 'C' || m[6] != 'A' || m[7] != 'B' ||
        m[8] != 1 || (m[9] & 7) != 2) return false;
    Metadata sealed = m;
    Seal(&sealed);
    return sealed == m;
}

Metadata InitialMetadata() {
    Metadata m{};
    m[0] = '_'; m[1] = 'a';
    m[4] = 'B'; m[5] = 'C'; m[6] = 'A'; m[7] = 'B';
    m[8] = 1; m[9] = 2;
    // Only A is populated by the factory super image. B becomes bootable after OTA.
    m[12] = 15 | (7 << 4);
    Seal(&m);
    return m;
}

int SelectSlot(const Metadata& m) {
    if (!Valid(m)) return -1;
    int best = -1;
    // Keep the last booted slot on equal priority, matching GetActiveBootSlot().
    const int previous = m[0] == '_' && m[1] == 'b' ? 1 : 0;
    for (int n = 0; n < 2; ++n) {
        int slot = (previous + n) % 2;
        uint8_t info = m[12 + 2 * slot];
        if (!(info & 15) || !(info & 0x70) || (m[13 + 2 * slot] & 1)) continue;
        if (best < 0 || (info & 15) > (m[12 + 2 * best] & 15)) best = slot;
    }
    return best;
}

void RecordAttempt(Metadata* m, int slot) {
    uint8_t& info = (*m)[12 + 2 * slot];
    if (!(info & 0x80) && (info & 0x70)) info -= 0x10;
    (*m)[0] = '_'; (*m)[1] = 'a' + slot; (*m)[2] = 0; (*m)[3] = 0;
    Seal(m);
}

void Invalidate(Metadata* m, int slot) {
    (*m)[12 + 2 * slot] = 0;
    Seal(m);
}
}  // namespace prospero
