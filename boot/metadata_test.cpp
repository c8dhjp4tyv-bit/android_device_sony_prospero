// SPDX-FileCopyrightText: The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
#include "metadata.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>

int main() {
    using namespace prospero;
    const uint8_t vector[] = "123456789";
    assert(Crc32(vector, 9) == 0xcbf43926);
    auto m = InitialMetadata();
    assert(Valid(m) && SelectSlot(m) == 0);
    m[15] ^= 1;
    assert(!Valid(m) && SelectSlot(m) == -1);
    m = InitialMetadata();
    // libboot_control SetActiveBootSlot(B), with A already successful.
    m[12] = 14 | (1 << 4) | 0x80;
    m[14] = 15 | (6 << 4);
    Seal(&m);
    assert(SelectSlot(m) == 1);
    for (int i = 0; i < 6; ++i) {
        assert(SelectSlot(m) == 1);
        RecordAttempt(&m, 1);
        assert(Valid(m) && m[1] == 'b');
    }
    assert(SelectSlot(m) == 0);
    // MarkBootSuccessful on the final attempt restores bootability.
    m[14] |= 0x90;
    Seal(&m);
    for (int i = 0; i < 20; ++i) RecordAttempt(&m, 1);
    assert(SelectSlot(m) == 1 && (m[14] & 0x70) == 0x10);
    m[15] = 1;
    Seal(&m);
    assert(SelectSlot(m) == 0);
    Invalidate(&m, 0);
    assert(Valid(m) && SelectSlot(m) == -1);
    m = InitialMetadata();
    m[14] = m[12];
    m[1] = 'b';
    Seal(&m);
    assert(SelectSlot(m) == 1);
    m[9] = 4;
    Seal(&m);
    assert(!Valid(m));
    std::puts("prospero boot metadata: PASS");
}
