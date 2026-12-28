/*
    Normal-speed music for GBA fast-forward (added to NooDS for this project, GPLv3).
*/
#include <algorithm>

#include "../core.h"

// Offsets in the driver's main structure, and the size of one channel of its buffer
enum { IDENT = 0x0, DMA_COUNTER = 0x4, DMA_PERIOD = 0xB, FRAME_SAMPLES = 0x10, BUFFER = 0x350, BUFFER_SIZE = 1584 };
static const uint32_t INFO_POINTER = 0x3007FF0, MAGIC = 0x68736D53;

GbaPlayer::GbaPlayer(Core *core): core(core), shadow(new Spu(core)) {}
GbaPlayer::~GbaPlayer() {}

void GbaPlayer::init(uint8_t *rom, uint32_t size) {
    // How both routines begin; a mask of 0xFF00 leaves out offsets that depend on the game
    static const uint16_t code[2][10] = {
        { 0x4800, 0x6800, 0x4A00, 0x6803, 0x429A, 0xD000, 0x4770, 0x3301, 0x6003, 0xB5F0 },
        { 0x4800, 0x6800, 0x4A00, 0x6803, 0x1A9B, 0x2B01, 0xD800, 0x7901, 0x3901, 0x7101 }
    };
    static const uint16_t masks[10] = { 0xFF00, 0xFFFF, 0xFF00, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
    auto word = [&](uint32_t at) { return at + 4 <= size ? U8TO32(rom, at) : 0; };

    for (uint32_t at = 0; at + 20 <= size; at += 2) {
        if (rom[at + 1] != 0x48 || rom[at + 3] != 0x68) continue;
        for (int i = 0; i < 2; i++) {
            bool match = !hooked[i];
            for (int j = 0; j < 10 && match; j++) {
                uint16_t mask = (j == (i ? 6 : 5)) ? 0xFF00 : masks[j];
                match = (U8TO16(rom, at + j * 2) & mask) == code[i][j];
            }
            if (!match || word(((at + 4) & ~3) + rom[at] * 4) != INFO_POINTER ||
                word(((at + 8) & ~3) + rom[at + 4] * 4) != MAGIC) continue;

            // Replace the first instruction, "LDR R0, =INFO_POINTER", with a call to the HLE BIOS
            rom[at] = i ? SWI_VSYNC : SWI_MAIN;
            rom[at + 1] = 0xDF;
            hooked[i] = true;
        }
    }
}

uint32_t GbaPlayer::info() {
    // Get the address of the driver's main structure if it looks right
    uint32_t address = core->memory.read<uint32_t>(1, INFO_POINTER);
    if ((address >> 24) != 0x2 && (address >> 24) != 0x3) return 0;
    uint32_t ident = core->memory.read<uint32_t>(1, address + IDENT);
    return (ident == MAGIC || ident == MAGIC + 1) ? address : 0;
}

int GbaPlayer::hook(uint8_t comment, uint32_t **registers) {
    // Do what the replaced instruction did
    *registers[0] = INFO_POINTER;
    uint32_t address = info();
    if (!address) return 3;

    if (comment == SWI_VSYNC) {
        // The audio of the last frame is complete, so take it and see if more is needed
        render();
        decide();
        if (!allow) return core->interpreter[1].hookReturn();

        // Real output is in order again once the driver restarts its DMA
        if (!fast && core->memory.read<uint8_t>(1, address + DMA_COUNTER) <= 1)
            apart = false;
        return 3;
    }

    seen = true;
    lastMain = core->frameCount;
    if (!hooked[1]) {
        render();
        decide();
        if (!fast) apart = false;
    }
    if (!allow) return core->interpreter[1].hookReturn();

    // Remember which part of its buffer the driver is about to fill
    int counter = core->memory.read<uint8_t>(1, address + DMA_COUNTER);
    int period = core->memory.read<uint8_t>(1, address + DMA_PERIOD);
    length = core->memory.read<uint32_t>(1, address + FRAME_SAMPLES);
    uint32_t offset = (counter > 1) ? (period - (counter - 1)) * length : 0;
    segment = (length && offset + length <= BUFFER_SIZE) ? (address + BUFFER + offset) : 0;
    mainCount++;
    return 3;
}

void GbaPlayer::decide() {
    // Run the driver again only when less than two frames of audio are left
    allow = !fast || queue.size() < 1100;
}

void GbaPlayer::render() {
    if (!segment) return;
    uint32_t source = segment;
    segment = 0;
    if (!fast && !apart) return;

    // A frame is 280896 cycles, and there's a sample every 512
    fraction += 280896;
    int count = fraction / 512;
    fraction %= 512;
    for (int i = 0; i < count; i++) {
        uint32_t at = source + i * length / count;
        shadow->setGbaSamples(core->memory.read<uint8_t>(1, at), core->memory.read<uint8_t>(1, at + BUFFER_SIZE));
        int32_t left, right;
        shadow->mixGba(&left, &right);
        queue.emplace_back(left, right);
    }
}

bool GbaPlayer::step(int32_t *left, int32_t *right) {
    if (queue.empty()) return false;
    *left = queue.front().first;
    *right = queue.front().second;
    queue.pop_front();
    return true;
}

bool GbaPlayer::detected() {
    return seen && core->frameCount - lastMain < 30;
}

void GbaPlayer::setFast(bool value) {
    if (value && !fast && !apart) {
        // Continue from what the real channels are doing
        queue.clear();
        shadow->copyGba(core->spu);
        apart = true;
    }
    fast = value;
    if (!fast) allow = true;
}

void GbaPlayer::loaded() {
    // The state may be from the middle of a fast-forward, so play separately until the DMA restarts
    queue.clear();
    segment = 0;
    allow = true;
    apart = seen = info() && hooked[0];
    lastMain = core->frameCount;
    shadow->copyGba(core->spu);
}
