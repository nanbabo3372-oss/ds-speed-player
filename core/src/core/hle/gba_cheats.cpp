/*
    GBA cheat codes. Part of the DS Speed Player changes to NooDS.

    The key tables and decryption steps are adapted from mGBA (src/gba/cheats),
    Copyright (c) 2013-2016 Jeffrey Pfau, which is under the Mozilla Public License 2.0:
    https://mozilla.org/MPL/2.0/. Those parts stay available under that license, and
    this file as a whole is under the GNU General Public License version 3 or later.
*/

#include <algorithm>
#include <cstring>

#include "../core.h"

static const uint8_t v1Table1[256] = {
    0x31, 0x1C, 0x23, 0xE5, 0x89, 0x8E, 0xA1, 0x37, 0x74, 0x6D, 0x67, 0xFC, 0x1F, 0xC0, 0xB1, 0x94,
    0x3B, 0x05, 0x56, 0x86, 0x00, 0x24, 0xF0, 0x17, 0x72, 0xA2, 0x3D, 0x1B, 0xE3, 0x17, 0xC5, 0x0B,
    0xB9, 0xE2, 0xBD, 0x58, 0x71, 0x1B, 0x2C, 0xFF, 0xE4, 0xC9, 0x4C, 0x5E, 0xC9, 0x55, 0x33, 0x45,
    0x7C, 0x3F, 0xB2, 0x51, 0xFE, 0x10, 0x7E, 0x75, 0x3C, 0x90, 0x8D, 0xDA, 0x94, 0x38, 0xC3, 0xE9,
    0x95, 0xEA, 0xCE, 0xA6, 0x06, 0xE0, 0x4F, 0x3F, 0x2A, 0xE3, 0x3A, 0xE4, 0x43, 0xBD, 0x7F, 0xDA,
    0x55, 0xF0, 0xEA, 0xCB, 0x2C, 0xA8, 0x47, 0x61, 0xA0, 0xEF, 0xCB, 0x13, 0x18, 0x20, 0xAF, 0x3E,
    0x4D, 0x9E, 0x1E, 0x77, 0x51, 0xC5, 0x51, 0x20, 0xCF, 0x21, 0xF9, 0x39, 0x94, 0xDE, 0xDD, 0x79,
    0x4E, 0x80, 0xC4, 0x9D, 0x94, 0xD5, 0x95, 0x01, 0x27, 0x27, 0xBD, 0x6D, 0x78, 0xB5, 0xD1, 0x31,
    0x6A, 0x65, 0x74, 0x74, 0x58, 0xB3, 0x7C, 0xC9, 0x5A, 0xED, 0x50, 0x03, 0xC4, 0xA2, 0x94, 0x4B,
    0xF0, 0x58, 0x09, 0x6F, 0x3E, 0x7D, 0xAE, 0x7D, 0x58, 0xA0, 0x2C, 0x91, 0xBB, 0xE1, 0x70, 0xEB,
    0x73, 0xA6, 0x9A, 0x44, 0x25, 0x90, 0x16, 0x62, 0x53, 0xAE, 0x08, 0xEB, 0xDC, 0xF0, 0xEE, 0x77,
    0xC2, 0xDE, 0x81, 0xE8, 0x30, 0x89, 0xDB, 0xFE, 0xBC, 0xC2, 0xDF, 0x26, 0xE9, 0x8B, 0xD6, 0x93,
    0xF0, 0xCB, 0x56, 0x90, 0xC0, 0x46, 0x68, 0x15, 0x43, 0xCB, 0xE9, 0x98, 0xE3, 0xAF, 0x31, 0x25,
    0x4D, 0x7B, 0xF3, 0xB1, 0x74, 0xE2, 0x64, 0xAC, 0xD9, 0xF6, 0xA0, 0xD5, 0x0B, 0x9B, 0x49, 0x52,
    0x69, 0x3B, 0x71, 0x00, 0x2F, 0xBB, 0xBA, 0x08, 0xB1, 0xAE, 0xBB, 0xB3, 0xE1, 0xC9, 0xA6, 0x7F,
    0x17, 0x97, 0x28, 0x72, 0x12, 0x6E, 0x91, 0xAE, 0x3A, 0xA2, 0x35, 0x46, 0x27, 0xF8, 0x12, 0x50
};

static const uint8_t v1Table2[256] = {
    0xD8, 0x65, 0x04, 0xC2, 0x65, 0xD5, 0xB0, 0x0C, 0xDF, 0x9D, 0xF0, 0xC3, 0x9A, 0x17, 0xC9, 0xA6,
    0xE1, 0xAC, 0x0D, 0x14, 0x2F, 0x3C, 0x2C, 0x87, 0xA2, 0xBF, 0x4D, 0x5F, 0xAC, 0x2D, 0x9D, 0xE1,
    0x0C, 0x9C, 0xE7, 0x7F, 0xFC, 0xA8, 0x66, 0x59, 0xAC, 0x18, 0xD7, 0x05, 0xF0, 0xBF, 0xD1, 0x8B,
    0x35, 0x9F, 0x59, 0xB4, 0xBA, 0x55, 0xB2, 0x85, 0xFD, 0xB1, 0x72, 0x06, 0x73, 0xA4, 0xDB, 0x48,
    0x7B, 0x5F, 0x67, 0xA5, 0x95, 0xB9, 0xA5, 0x4A, 0xCF, 0xD1, 0x44, 0xF3, 0x81, 0xF5, 0x6D, 0xF6,
    0x3A, 0xC3, 0x57, 0x83, 0xFA, 0x8E, 0x15, 0x2A, 0xA2, 0x04, 0xB2, 0x9D, 0xA8, 0x0D, 0x7F, 0xB8,
    0x0F, 0xF6, 0xAC, 0xBE, 0x97, 0xCE, 0x16, 0xE6, 0x31, 0x10, 0x60, 0x16, 0xB5, 0x83, 0x45, 0xEE,
    0xD7, 0x5F, 0x2C, 0x08, 0x58, 0xB1, 0xFD, 0x7E, 0x79, 0x00, 0x34, 0xAD, 0xB5, 0x31, 0x34, 0x39,
    0xAF, 0xA8, 0xDD, 0x52, 0x6A, 0xB0, 0x60, 0x35, 0xB8, 0x1D, 0x52, 0xF5, 0xF5, 0x30, 0x00, 0x7B,
    0xF4, 0xBA, 0x03, 0xCB, 0x3A, 0x84, 0x14, 0x8A, 0x6A, 0xEF, 0x21, 0xBD, 0x01, 0xD8, 0xA0, 0xD4,
    0x43, 0xBE, 0x23, 0xE7, 0x76, 0x27, 0x2C, 0x3F, 0x4D, 0x3F, 0x43, 0x18, 0xA7, 0xC3, 0x47, 0xA5,
    0x7A, 0x1D, 0x02, 0x55, 0x09, 0xD1, 0xFF, 0x55, 0x5E, 0x17, 0xA0, 0x56, 0xF4, 0xC9, 0x6B, 0x90,
    0xB4, 0x80, 0xA5, 0x07, 0x22, 0xFB, 0x22, 0x0D, 0xD9, 0xC0, 0x5B, 0x08, 0x35, 0x05, 0xC1, 0x75,
    0x4F, 0xD0, 0x51, 0x2D, 0x2E, 0x5E, 0x69, 0xE7, 0x3B, 0xC2, 0xDA, 0xFF, 0xF6, 0xCE, 0x3E, 0x76,
    0xE8, 0x36, 0x8C, 0x39, 0xD8, 0xF3, 0xE9, 0xA6, 0x42, 0xE6, 0xC1, 0x4C, 0x05, 0xBE, 0x17, 0xF2,
    0x5C, 0x1B, 0x19, 0xDB, 0x0F, 0xF3, 0xF8, 0x49, 0xEB, 0x36, 0xF6, 0x40, 0x6F, 0xAD, 0xC1, 0x8C
};

static const uint8_t v3Table1[256] = {
    0xD0, 0xFF, 0xBA, 0xE5, 0xC1, 0xC7, 0xDB, 0x5B, 0x16, 0xE3, 0x6E, 0x26, 0x62, 0x31, 0x2E, 0x2A,
    0xD1, 0xBB, 0x4A, 0xE6, 0xAE, 0x2F, 0x0A, 0x90, 0x29, 0x90, 0xB6, 0x67, 0x58, 0x2A, 0xB4, 0x45,
    0x7B, 0xCB, 0xF0, 0x73, 0x84, 0x30, 0x81, 0xC2, 0xD7, 0xBE, 0x89, 0xD7, 0x4E, 0x73, 0x5C, 0xC7,
    0x80, 0x1B, 0xE5, 0xE4, 0x43, 0xC7, 0x46, 0xD6, 0x6F, 0x7B, 0xBF, 0xED, 0xE5, 0x27, 0xD1, 0xB5,
    0xD0, 0xD8, 0xA3, 0xCB, 0x2B, 0x30, 0xA4, 0xF0, 0x84, 0x14, 0x72, 0x5C, 0xFF, 0xA4, 0xFB, 0x54,
    0x9D, 0x70, 0xE2, 0xFF, 0xBE, 0xE8, 0x24, 0x76, 0xE5, 0x15, 0xFB, 0x1A, 0xBC, 0x87, 0x02, 0x2A,
    0x58, 0x8F, 0x9A, 0x95, 0xBD, 0xAE, 0x8D, 0x0C, 0xA5, 0x4C, 0xF2, 0x5C, 0x7D, 0xAD, 0x51, 0xFB,
    0xB1, 0x22, 0x07, 0xE0, 0x29, 0x7C, 0xEB, 0x98, 0x14, 0xC6, 0x31, 0x97, 0xE4, 0x34, 0x8F, 0xCC,
    0x99, 0x56, 0x9F, 0x78, 0x43, 0x91, 0x85, 0x3F, 0xC2, 0xD0, 0xD1, 0x80, 0xD1, 0x77, 0xA7, 0xE2,
    0x43, 0x99, 0x1D, 0x2F, 0x8B, 0x6A, 0xE4, 0x66, 0x82, 0xF7, 0x2B, 0x0B, 0x65, 0x14, 0xC0, 0xC2,
    0x1D, 0x96, 0x78, 0x1C, 0xC4, 0xC3, 0xD2, 0xB1, 0x64, 0x07, 0xD7, 0x6F, 0x02, 0xE9, 0x44, 0x31,
    0xDB, 0x3C, 0xEB, 0x93, 0xED, 0x9A, 0x57, 0x05, 0xB9, 0x0E, 0xAF, 0x1F, 0x48, 0x11, 0xDC, 0x35,
    0x6C, 0xB8, 0xEE, 0x2A, 0x48, 0x2B, 0xBC, 0x89, 0x12, 0x59, 0xCB, 0xD1, 0x18, 0xEA, 0x72, 0x11,
    0x01, 0x75, 0x3B, 0xB5, 0x56, 0xF4, 0x8B, 0xA0, 0x41, 0x75, 0x86, 0x7B, 0x94, 0x12, 0x2D, 0x4C,
    0x0C, 0x22, 0xC9, 0x4A, 0xD8, 0xB1, 0x8D, 0xF0, 0x55, 0x2E, 0x77, 0x50, 0x1C, 0x64, 0x77, 0xAA,
    0x3E, 0xAC, 0xD3, 0x3D, 0xCE, 0x60, 0xCA, 0x5D, 0xA0, 0x92, 0x78, 0xC6, 0x51, 0xFE, 0xF9, 0x30
};

static const uint8_t v3Table2[256] = {
    0xAA, 0xAF, 0xF0, 0x72, 0x90, 0xF7, 0x71, 0x27, 0x06, 0x11, 0xEB, 0x9C, 0x37, 0x12, 0x72, 0xAA,
    0x65, 0xBC, 0x0D, 0x4A, 0x76, 0xF6, 0x5C, 0xAA, 0xB0, 0x7A, 0x7D, 0x81, 0xC1, 0xCE, 0x2F, 0x9F,
    0x02, 0x75, 0x38, 0xC8, 0xFC, 0x66, 0x05, 0xC2, 0x2C, 0xBD, 0x91, 0xAD, 0x03, 0xB1, 0x88, 0x93,
    0x31, 0xC6, 0xAB, 0x40, 0x23, 0x43, 0x76, 0x54, 0xCA, 0xE7, 0x00, 0x96, 0x9F, 0xD8, 0x24, 0x8B,
    0xE4, 0xDC, 0xDE, 0x48, 0x2C, 0xCB, 0xF7, 0x84, 0x1D, 0x45, 0xE5, 0xF1, 0x75, 0xA0, 0xED, 0xCD,
    0x4B, 0x24, 0x8A, 0xB3, 0x98, 0x7B, 0x12, 0xB8, 0xF5, 0x63, 0x97, 0xB3, 0xA6, 0xA6, 0x0B, 0xDC,
    0xD8, 0x4C, 0xA8, 0x99, 0x27, 0x0F, 0x8F, 0x94, 0x63, 0x0F, 0xB0, 0x11, 0x94, 0xC7, 0xE9, 0x7F,
    0x3B, 0x40, 0x72, 0x4C, 0xDB, 0x84, 0x78, 0xFE, 0xB8, 0x56, 0x08, 0x80, 0xDF, 0x20, 0x2F, 0xB9,
    0x66, 0x2D, 0x60, 0x63, 0xF5, 0x18, 0x15, 0x1B, 0x86, 0x85, 0xB9, 0xB4, 0x68, 0x0E, 0xC6, 0xD1,
    0x8A, 0x81, 0x2B, 0xB3, 0xF6, 0x48, 0xF0, 0x4F, 0x9C, 0x28, 0x1C, 0xA4, 0x51, 0x2F, 0xD7, 0x4B,
    0x17, 0xE7, 0xCC, 0x50, 0x9F, 0xD0, 0xD1, 0x40, 0x0C, 0x0D, 0xCA, 0x83, 0xFA, 0x5E, 0xCA, 0xEC,
    0xBF, 0x4E, 0x7C, 0x8F, 0xF0, 0xAE, 0xC2, 0xD3, 0x28, 0x41, 0x9B, 0xC8, 0x04, 0xB9, 0x4A, 0xBA,
    0x72, 0xE2, 0xB5, 0x06, 0x2C, 0x1E, 0x0B, 0x2C, 0x7F, 0x11, 0xA9, 0x26, 0x51, 0x9D, 0x3F, 0xF8,
    0x62, 0x11, 0x2E, 0x89, 0xD2, 0x9D, 0x35, 0xB1, 0xE4, 0x0A, 0x4D, 0x93, 0x01, 0xA7, 0xD1, 0x2D,
    0x00, 0x87, 0xE2, 0x2D, 0xA4, 0xE9, 0x0A, 0x06, 0x66, 0xF8, 0x1F, 0x44, 0x75, 0xB5, 0x6B, 0x1C,
    0xFC, 0x31, 0x09, 0x48, 0xA3, 0xFF, 0x92, 0x12, 0x58, 0xE9, 0xFA, 0xAE, 0x4F, 0xE2, 0xB4, 0xCC
};

static const uint32_t v1Seeds[4] = { 0x09F4FBBD, 0x9681884A, 0x352027E9, 0xF3DEE5A7 };
static const uint32_t v3Seeds[4] = { 0x7AA9648F, 0x7FAE6994, 0xC0EFAAD5, 0x42712C57 };

static void decryptTea(uint32_t &a, uint32_t &b, const uint32_t *seeds) {
    uint32_t sum = 0xC6EF3720;
    for (int i = 0; i < 32; i++) {
        b -= ((a << 4) + seeds[2]) ^ (a + sum) ^ ((a >> 5) + seeds[3]);
        a -= ((b << 4) + seeds[0]) ^ (b + sum) ^ ((b >> 5) + seeds[1]);
        sum -= 0x9E3779B9;
    }
}

static void reseedTea(uint32_t *seeds, uint16_t params, const uint8_t *t1, const uint8_t *t2) {
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++)
            seeds[y] = (seeds[y] << 8) | uint8_t(t1[((params >> 8) + x) & 0xFF] + t2[((params & 0xFF) + y) & 0xFF]);
    }
}

static uint32_t cbRand(uint32_t &state) {
    uint32_t r1 = state * 0x41C64E6D + 0x3039;
    uint32_t r2 = r1 * 0x41C64E6D + 0x3039;
    uint32_t r3 = r2 * 0x41C64E6D + 0x3039;
    state = r3;
    return ((r1 << 14) & 0xC0000000) | ((r2 >> 1) & 0x3FFF8000) | ((r3 >> 16) & 0x7FFF);
}

static void cbReseed(uint32_t a, uint16_t b, uint32_t &master, uint32_t *seeds, uint8_t *table) {
    // Shuffle the bit table
    uint32_t state = (b & 0xFF) ^ 0x1111;
    for (int i = 0; i < 0x30; i++) table[i] = i;
    for (int i = 0; i < 0x50; i++) {
        uint32_t x = cbRand(state) % 0x30;
        uint32_t y = cbRand(state) % 0x30;
        std::swap(table[x], table[y]);
    }

    // Make the seeds
    state = 0x4EFAD1C3;
    for (uint32_t i = 0; i < ((a >> 24) & 0xF); i++) state = cbRand(state);
    seeds[2] = cbRand(state);
    seeds[3] = cbRand(state);
    state = (b >> 8) ^ 0xF254;
    for (int i = 0; i < (b >> 8); i++) state = cbRand(state);
    seeds[0] = cbRand(state);
    seeds[1] = cbRand(state);
    master = a;
}

static void cbDecrypt(uint32_t &a, uint32_t &b, uint32_t master, const uint32_t *seeds, const uint8_t *table) {
    uint8_t bytes[6];
    auto load = [&]() {
        for (int i = 0; i < 4; i++) bytes[i] = a >> (24 - i * 8);
        bytes[4] = b >> 8;
        bytes[5] = b;
    };
    auto store = [&]() {
        a = (uint32_t(bytes[0]) << 24) | (bytes[1] << 16) | (bytes[2] << 8) | bytes[3];
        b = (bytes[4] << 8) | bytes[5];
    };

    // Swap bits, and then undo the chained XORs
    load();
    for (int i = 0x2F; i >= 0; i--) {
        int j = table[i];
        bool x = bytes[i >> 3] & BIT(i & 7), y = bytes[j >> 3] & BIT(j & 7);
        bytes[i >> 3] = (bytes[i >> 3] & ~BIT(i & 7)) | (y << (i & 7));
        bytes[j >> 3] = (bytes[j >> 3] & ~BIT(j & 7)) | (x << (j & 7));
    }
    store();
    a ^= seeds[0];
    b = (b ^ seeds[1]) & 0xFFFF;
    load();
    for (int i = 0; i < 5; i++) bytes[i] ^= (master >> 8) ^ bytes[i + 1];
    bytes[5] ^= master >> 8;
    for (int i = 5; i > 0; i--) bytes[i] ^= master ^ bytes[i - 1];
    bytes[0] ^= master;
    store();
    a ^= seeds[2];
    b = (b ^ seeds[3]) & 0xFFFF;
}

// Whether a cheat may use an address; a wrongly decrypted code rarely has a real one
static bool isReal(uint32_t address) {
    uint32_t offset = address & 0xFFFFFF;
    switch (address >> 24) {
        case 0x2: return offset < 0x40000;
        case 0x3: return offset < 0x8000;
        case 0x4: return offset < 0x400;
        case 0x5: case 0x7: return offset < 0x400;
        case 0x6: return offset < 0x18000;
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD: return true;
        case 0xE: return offset < 0x10000;
    }
    return false;
}

static uint32_t maskOf(int width) { return width >= 4 ? 0xFFFFFFFF : (1 << (width * 8)) - 1; }
static uint32_t v3Address(uint32_t x) { return (x & 0xFFFFF) | ((x << 4) & 0x0F000000); }

void GbaCheats::clear() {
    // Put the ROM back the way it was, and forget keys from master codes
    for (auto &byte : original) {
        if (uint8_t *rom = core->cartridgeGba.getRom(byte.first)) *rom = byte.second;
    }
    original.clear();
    cheats.clear();
    keys = Keys();
    memcpy(keys.v1, v1Seeds, sizeof(v1Seeds));
    memcpy(keys.v3, v3Seeds, sizeof(v3Seeds));
}

// Add a cheat; returns the number of a line that can't be used, or 0. Disabled ones are
// decoded too, since the ones after them may need their keys.
int GbaCheats::add(const std::vector<std::string> &text, bool enabled) {
    std::vector<Line> lines;
    int raw = 0, first = 0;
    for (size_t n = 0; n < text.size(); n++) {
        // Split the text into groups of hex digits; a line may hold several codes, with or without spaces
        std::vector<std::string> groups(1);
        bool colon = false;
        for (char c : text[n]) {
            if (isxdigit((uint8_t)c)) groups.back() += c;
            else if (c == ' ' || c == '\t' || c == '\r' || c == '+' || c == '-') groups.emplace_back();
            else if (c == ':' && !colon) { colon = true; groups.emplace_back(); }
            else return n + 1;
        }
        groups.erase(std::remove(groups.begin(), groups.end(), ""), groups.end());
        if (groups.empty()) continue;
        if (!first) first = n + 1;

        for (size_t i = 0; i < groups.size(); i++) {
            std::string a = groups[i], b;
            if (!colon && (a.size() == 12 || a.size() == 16)) { b = a.substr(8); a.resize(8); }
            else if (i + 1 < groups.size()) b = groups[++i];
            if (a.size() != 8) return n + 1;
            if (colon ? (groups.size() != 2 || (b.size() != 2 && b.size() != 4 && b.size() != 8)) : (b.size() != 4 && b.size() != 8))
                return n + 1;
            if (!lines.empty() && !colon && !raw && lines.back().digits != (int)b.size()) return n + 1;
            if (!lines.empty() && colon != (raw != 0)) return n + 1;
            if (colon) raw++;
            lines.push_back({ (uint32_t)strtoul(a.c_str(), nullptr, 16), (uint32_t)strtoul(b.c_str(), nullptr, 16), (int)b.size(), int(n + 1) });
        }
    }
    if (lines.empty()) return 1;

    // Some formats look the same, so read the cheat as each of them and keep what makes the most sense
    std::vector<Format> formats;
    if (raw) formats = { RAW };
    else if (lines[0].digits == 4) formats = { CODEBREAKER, CODEBREAKER_KEYED };
    else formats = { V1, V3, V1_PLAIN, V3_PLAIN };
    Parsed best;
    best.error = -1;
    for (Format format : formats) {
        if (format == CODEBREAKER_KEYED && !keys.cb) continue;
        Parsed parsed = parse(lines, format);
        if (best.error == -1 || (!parsed.error && best.error) || (!parsed.error == !best.error && parsed.score > best.score))
            best = parsed;
    }
    if (best.error) return best.error;
    if (best.keys.cb || !keys.cb) keys = best.keys;
    if (enabled) cheats.push_back(best.ops);
    return 0;
}

GbaCheats::Parsed GbaCheats::parse(const std::vector<Line> &input, Format format) {
    Parsed out;
    out.keys = keys;
    if (format == CODEBREAKER) out.keys.cb = false;
    std::vector<Line> lines = input;
    int block = -1, other = -1;

    for (size_t i = 0; i < lines.size(); i++) {
        int number = lines[i].number;
        size_t before = out.ops.size();
        bool ok;
        if (format == RAW) {
            Op op = { SET, uint8_t(lines[i].digits / 2), lines[i].a, lines[i].b };
            out.ops.push_back(op);
            ok = true;
        }
        else if (format == CODEBREAKER || format == CODEBREAKER_KEYED) ok = parseCodeBreaker(out, lines, i);
        else if (format == V1 || format == V1_PLAIN) ok = parseV1(out, lines, i, format == V1);
        else ok = parseV3(out, lines, i, format == V3, block, other);

        // Check the addresses that this line added
        for (size_t j = before; ok && j < out.ops.size(); j++) {
            const Op &op = out.ops[j];
            if (op.type == JUMP) continue;
            ok = isReal(op.address);
            out.score += (op.address >> 24) <= 3 ? 4 : 1;
        }
        if (ok) out.score++;
        else if (!out.error) out.error = number;
    }

    // Blocks that aren't closed run to the end, and nothing goes past it
    for (Op &op : out.ops) op.target = std::min<uint32_t>(op.target, out.ops.size());
    return out;
}

bool GbaCheats::parseCodeBreaker(Parsed &out, const std::vector<Line> &lines, size_t &i) {
    Keys &k = out.keys;
    auto get = [&](size_t n) {
        Line line = lines[n];
        if (k.cb) cbDecrypt(line.a, line.b, k.cbMaster, k.cbSeeds, k.cbTable);
        return line;
    };
    Line line = get(i);
    uint32_t next = out.ops.size() + 2;
    Op op = { SET, 2, line.a & 0xFFFFFFF, line.b };

    switch (line.a >> 28) {
        case 0x0: // Game ID
            return !(line.a & 0xFFF0000);
        case 0x1: // Hook, only needed on the real device
            return isReal(0x8000000 | (line.a & 0x1FFFFFF)) && !(line.a & 0x6000000);
        case 0x2: op.type = OR; break;
        case 0x3: op.width = 1; op.value &= 0xFF; break;
        case 0x4: { // Fill
            if (++i >= lines.size()) return false;
            Line extra = get(i);
            op.count = extra.a & 0xFFFF;
            op.valueStep = extra.a >> 16;
            op.addressStep = extra.b;
            break;
        }
        case 0x5: { // Write the bytes on the next lines
            op.type = DATA;
            for (uint32_t left = line.b * 2; left;) {
                if (++i >= lines.size()) return false;
                Line extra = get(i);
                for (int j = 0; j < 6 && left; j++, left--)
                    op.data.push_back(j < 4 ? extra.a >> (24 - j * 8) : extra.b >> (40 - j * 8));
            }
            break;
        }
        case 0x6: op.type = AND; break;
        case 0x7: op.type = IF_EQ; op.target = next; break;
        case 0x8: break;
        case 0x9: // Encrypt what follows
            cbReseed(line.a, line.b, k.cbMaster, k.cbSeeds, k.cbTable);
            k.cb = true;
            return true;
        case 0xA: op.type = IF_NE; op.target = next; break;
        case 0xB: op.type = IF_UGT; op.target = next; break;
        case 0xC: op.type = IF_ULT; op.target = next; break;
        case 0xD: // Buttons
            if (op.address != 0x20) return false;
            op.type = IF_KEYS;
            op.address = 0x4000130;
            op.target = next;
            break;
        case 0xE: op.type = ADD; break;
        case 0xF: op.type = IF_AND; op.target = next; break;
    }
    out.ops.push_back(op);
    return true;
}

bool GbaCheats::parseV1(Parsed &out, const std::vector<Line> &lines, size_t &i, bool encrypted) {
    auto get = [&](size_t n) {
        Line line = lines[n];
        if (encrypted) decryptTea(line.a, line.b, out.keys.v1);
        return line;
    };
    Line line = get(i);
    if (line.b == 0x001DC0DE) { // Game ID
        out.score += 20;
        return true;
    }
    if (line.a == 0xDEADFACE) { // New keys
        reseedTea(out.keys.v1, line.b, v1Table1, v1Table2);
        out.score += 20;
        return !(line.b >> 16);
    }

    uint32_t next = out.ops.size() + 2;
    Op op = { SET, 4, line.a & 0xFFFFFFF, line.b };
    switch (line.a >> 28) {
        case 0x0: op.width = 1; break;
        case 0x1: op.width = 2; break;
        case 0x2: break;
        case 0x3: { // Write one value to the addresses on the next lines
            if (line.a & 0xFFF0000) return false;
            uint32_t left = line.a & 0xFFFF;
            while (left) {
                if (++i >= lines.size()) return false;
                Line extra = get(i);
                op.address = extra.a;
                out.ops.push_back(op);
                if (!--left) break;
                op.address = extra.b;
                out.ops.push_back(op);
                left--;
            }
            return true;
        }
        case 0x6: // ROM patch
            op.width = 2;
            op.address = 0x8000000 | ((line.a & 0xFFFFFF) << 1);
            op.value &= 0xFFFF;
            break;
        case 0xD: op.type = IF_EQ; op.width = 2; op.target = next; break;
        case 0xE: // Condition for a number of codes
            op.type = IF_EQ;
            op.width = 2;
            op.address = line.b & 0xFFFFFFF;
            op.value = line.a & 0xFFFF;
            op.target = next - 1 + ((line.a >> 16) & 0xFF);
            break;
        case 0xF: // Hook, only needed on the real device
            return isReal(0x8000000 | (line.a & 0x1FFFFFF)) && !(line.a & 0x6000000);
        default: // Including the ones for the real device's own button
            return false;
    }
    if (op.value & ~maskOf(op.width)) out.score -= 2;
    op.value &= maskOf(op.width);
    out.ops.push_back(op);
    return true;
}

bool GbaCheats::parseV3(Parsed &out, const std::vector<Line> &lines, size_t &i, bool encrypted, int &block, int &other) {
    auto get = [&](size_t n) {
        Line line = lines[n];
        if (encrypted) decryptTea(line.a, line.b, out.keys.v3);
        return line;
    };
    auto close = [&]() {
        if (other >= 0) out.ops[other].target = out.ops.size();
        else if (block >= 0) out.ops[block].target = out.ops.size();
        block = other = -1;
    };

    Line line = get(i);
    if (line.b == 0x001DC0DE) { // Game ID
        out.score += 20;
        return true;
    }
    if (line.a == 0xDEADFACE) { // New keys
        reseedTea(out.keys.v3, line.b, v3Table1, v3Table2);
        out.score += 20;
        return !(line.b >> 16);
    }

    int width = 1 << ((line.a >> 25) & 3);
    Op op = { SET, uint8_t(width), v3Address(line.a), line.b & maskOf(width) };

    if (!line.a) { // Special codes, whose parameters are on the next line
        uint8_t kind = line.b >> 24;
        switch (kind) {
            case 0x00: case 0x08: // End, slowdown
                return !(line.b & 0xFFFFFF) || kind == 0x08;
            case 0x40: // End of block
                if (block < 0) return false;
                close();
                return true;
            case 0x60: // Else
                if (block < 0 || other >= 0) return false;
                op.type = JUMP;
                op.target = 0xFFFFFFFF;
                other = out.ops.size();
                out.ops.push_back(op);
                out.ops[block].target = out.ops.size();
                return true;
            case 0x18: case 0x1A: case 0x1C: case 0x1E: // ROM patch
                if (++i >= lines.size()) return false;
                op.width = 2;
                op.address = 0x8000000 | ((line.b & 0xFFFFFF) << 1);
                op.value = get(i).a & 0xFFFF;
                out.ops.push_back(op);
                return true;
            case 0x80: case 0x82: case 0x84: { // Fill
                if (++i >= lines.size()) return false;
                Line extra = get(i);
                op.width = 1 << ((kind >> 1) & 3);
                op.address = v3Address(line.b);
                op.value = extra.a & maskOf(op.width);
                op.valueStep = extra.b >> 24;
                op.count = (extra.b >> 16) & 0xFF;
                op.addressStep = (extra.b & 0xFFFF) * op.width;
                out.ops.push_back(op);
                return true;
            }
        }
        return false; // Including the ones for the real device's own button
    }

    if ((line.a >> 24) == 0xC4) // Hook, only needed on the real device
        return true;

    if (line.a & 0x38000000) { // Conditions
        static const OpType types[8] = { SET, IF_EQ, IF_NE, IF_LT, IF_GT, IF_ULT, IF_UGT, IF_AND };
        if (width > 4 || (line.a & 0x01000000)) return false;
        op.type = types[(line.a >> 27) & 7];
        if (line.b & ~maskOf(width)) out.score -= 2;
        switch (line.a >> 30) {
            case 0: op.target = out.ops.size() + 2; break; // Next code
            case 1: op.target = out.ops.size() + 3; break; // Next two codes
            case 2: // Until the end of the block
                close();
                block = out.ops.size();
                op.target = 0xFFFFFFFF;
                break;
            case 3: op.target = 0xFFFFFFFF; break; // Everything that follows
        }
        out.ops.push_back(op);
        return true;
    }

    if ((line.a >> 30) == 3) { // I/O registers
        if ((line.a >> 25) != 0x63) return false;
        op.width = (line.a & 0x01000000) ? 4 : 2;
        op.address = 0x4000000 | (line.a & 0xFFFFFF);
        op.value = line.b & maskOf(op.width);
        out.ops.push_back(op);
        return true;
    }
    if (width > 4 || (line.a & 0x01000000)) return false;

    switch (line.a >> 30) {
        case 0: // Write, and repeat for the smaller sizes
            op.addressStep = width;
            if (width < 4) op.count = (line.b >> (width * 8)) + 1;
            if (op.count > 0x40000) return false;
            break;
        case 1: // Write through a pointer
            op.type = SET_POINTER;
            if (width < 4) op.addressStep = (line.b >> (width * 8)) * width;
            break;
        case 2:
            op.type = ADD;
            if (line.b & ~maskOf(width)) out.score -= 2;
            break;
    }
    out.ops.push_back(op);
    return true;
}

uint32_t GbaCheats::read(uint32_t address, int width) {
    switch (width) {
        case 1: return core->memory.read<uint8_t>(1, address);
        case 2: return core->memory.read<uint16_t>(1, address & ~1);
        default: return core->memory.read<uint32_t>(1, address & ~3);
    }
}

void GbaCheats::write(uint32_t address, int width, uint32_t value) {
    address &= ~(width - 1);
    if (address < 0x2000000 || address >= 0xF000000) return; // From a pointer that isn't set up yet, or a long fill

    // Change the ROM itself, but remember what was there
    if (address >= 0x8000000 && address < 0xE000000) {
        for (int i = 0; i < width; i++) {
            uint8_t *rom = core->cartridgeGba.getRom(address + i);
            if (!rom) return;
            uint8_t byte = value >> (i * 8);
            if (*rom == byte) continue;
            original.emplace((address + i) & 0x1FFFFFF, *rom); // Keeps the first one
            *rom = byte;
        }
        return;
    }

    switch (width) {
        case 1: return core->memory.write<uint8_t>(1, address, value);
        case 2: return core->memory.write<uint16_t>(1, address, value);
        default: return core->memory.write<uint32_t>(1, address, value);
    }
}

void GbaCheats::apply() {
    for (const auto &ops : cheats) {
        for (uint32_t i = 0; i < ops.size();) {
            const Op &op = ops[i++];
            uint32_t address = op.address, value = op.value;
            if (op.type <= ADD) {
                for (uint32_t n = 0; n < op.count; n++) {
                    switch (op.type) {
                        case SET_POINTER: write(read(address, 4) + op.addressStep, op.width, value); break;
                        case OR: write(address, op.width, read(address, op.width) | value); break;
                        case AND: write(address, op.width, read(address, op.width) & value); break;
                        case ADD: write(address, op.width, read(address, op.width) + value); break;
                        default: write(address, op.width, value); break;
                    }
                    address += op.addressStep;
                    value += op.valueStep;
                }
                continue;
            }
            if (op.type == DATA) {
                for (uint8_t byte : op.data) write(address++, 1, byte);
                continue;
            }
            if (op.type == JUMP) {
                i = op.target;
                continue;
            }

            // Compare, with a sign for the plain less than and greater than
            uint32_t have = read(address, op.width);
            int shift = 32 - op.width * 8;
            int32_t sHave = int32_t(have << shift) >> shift, sValue = int32_t(value << shift) >> shift;
            bool match = false;
            switch (op.type) {
                case IF_EQ: match = have == value; break;
                case IF_NE: match = have != value; break;
                case IF_LT: match = sHave < sValue; break;
                case IF_GT: match = sHave > sValue; break;
                case IF_ULT: match = have < value; break;
                case IF_UGT: match = have > value; break;
                case IF_AND: match = have & value; break;
                case IF_KEYS: match = !(have & value); break;
                default: break;
            }
            if (!match) i = op.target;
        }
    }
}
