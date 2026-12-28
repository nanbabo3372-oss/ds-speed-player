/*
    Normal-speed music for GBA fast-forward (added to NooDS for this project, GPLv3).

    Most commercial GBA games mix their music in software with Nintendo's standard sound driver,
    once per frame. When the game runs at 2-4x, this class lets the driver's two per-frame
    routines run only as often as real time needs them, and plays the audio that they produce.
    The game's own code does all of the work, so everything sounds as it does at normal speed.
*/
#pragma once

#include <cstdint>
#include <deque>
#include <memory>

class Core;
class Spu;

class GbaPlayer {
public:
    enum { SWI_MAIN = 0xF5, SWI_VSYNC = 0xF6 };

    GbaPlayer(Core *core);
    ~GbaPlayer();

    void init(uint8_t *rom, uint32_t size); // Find the driver's routines in a ROM and hook them
    int hook(uint8_t comment, uint32_t **registers);
    void loaded(); // A save state replaced everything

    void setFast(bool value);
    bool detected(); // True while the game is using the driver
    bool diverged() { return apart; } // The real output isn't usable yet after a fast-forward
    bool step(int32_t *left, int32_t *right); // One 32768Hz sample; false if there's none ready
    uint32_t mainCount = 0;

    Spu *mirror() { return shadow.get(); }

private:
    Core *core;
    std::unique_ptr<Spu> shadow; // Follows the tone channels in real time
    std::deque<std::pair<int32_t, int32_t>> queue;
    uint32_t loads[2] = {}, lastMain = 0;
    bool hooked[2] = {}, seen = false, fast = false, apart = false, allow = true;
    uint32_t segment = 0, length = 0; // What the driver mixed last
    int fraction = 0;

    uint32_t info();
    void render();
    void decide();
};
