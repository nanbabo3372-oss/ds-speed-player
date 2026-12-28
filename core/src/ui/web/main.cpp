/*
    Browser frontend: a small C API called from site/worker.js. GPLv3, like the rest of NooDS.
*/
#include <algorithm>
#include <cstring>
#include <vector>

#include "../../core/core.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define API extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define API extern "C"
#endif

static Core *core;
static int speed = 1;
static uint32_t frame[256 * 192 * 2];
static std::vector<int16_t> audio; // Interleaved output at 32768Hz
static std::vector<int16_t> pending; // Fast audio for games without a known sound driver
static int blend; // 0 = real SPU, 256 = music player
static int tail[128][2];

static int clip(int v) { return std::max(-0x8000, std::min(0x7FFF, v)); }

static void sink(void *, int left, int right, int rawLeft, int rawRight) {
    SeqPlayer &seq = core->seqPlayer;
    if (speed > 1) {
        // Fast-forwarded output is only useful when music can't be played separately
        if (!seq.detected()) {
            pending.push_back(left);
            pending.push_back(right);
        }
        return;
    }

    // At normal speed the music player follows along silently. After a fast-forward it stays
    // audible until everything it was playing has ended, so that songs never jump.
    if (seq.detected()) {
        bool use = seq.diverged();
        int l = 0, r = 0;
        seq.step(&l, &r);
        blend = std::max(0, std::min(256, blend + (use ? 1 : -1)));
        if (use && blend > 1) blend = 256;
        left = (left * (256 - blend) + (l + rawLeft) * blend) / 256;
        right = (right * (256 - blend) + (r + rawRight) * blend) / 256;
    }
    audio.push_back(clip(left));
    audio.push_back(clip(right));
}

API int emu_load(const char *path) {
    delete core;
    core = nullptr;
    audio.clear();
    pending.clear();
    blend = 0;
#ifdef __EMSCRIPTEN__
    // ROMs are mounted read-only, so everything else goes in its own folders
    Settings::basePath = "/data";
    Settings::savesFolder = Settings::statesFolder = Settings::cheatsFolder = 1;
#endif
    Settings::threaded2D = Settings::threaded3D = 0;
    Settings::fpsLimiter = 0;
    Settings::frameskip = 0;
    bool gba = strlen(path) > 4 && !strcmp(path + strlen(path) - 4, ".gba");
    try {
        core = gba ? new Core("", path) : new Core(path, "");
    }
    catch (CoreError error) {
        return error + 1;
    }
    core->spu.sink = sink;
    speed = 1;
    return 0;
}

API void emu_speed(int value) {
    if (!core || value == speed) return;
    speed = value;
    Settings::frameskip = value - 1;
    core->seqPlayer.setFast(value > 1);
    if (value > 1) blend = 256;
    pending.clear();
}

// Set how many frames go undrawn between drawn ones; changing the speed resets it
API void emu_skip(int value) { Settings::frameskip = value; }

API void emu_frame() {
    uint32_t start = core->frameCount;
    while (core->frameCount == start) core->runCore();
}

API uint32_t *emu_video() {
    bool ok = false;
    while (core->gpu.getFrame(frame, core->gbaMode)) ok = true;
    return ok ? frame : nullptr;
}

API int emu_is_gba() { return core->gbaMode; }

// In fast-forward, create audio for the given amount of real time
API void emu_fill(int count) {
    SeqPlayer &seq = core->seqPlayer;
    if (seq.detected()) {
        for (int i = 0; i < count; i++) {
            int l, r;
            seq.step(&l, &r);
            audio.push_back(clip(l));
            audio.push_back(clip(r));
        }
        return;
    }

    // Fallback: play the newest slice at normal pitch and drop the rest, fading between slices
    int have = pending.size() / 2, use = std::min(count, have - 128);
    if (use <= 0) return;
    const int16_t *in = &pending[(have - use - 128) * 2];
    for (int i = 0; i < use; i++)
        for (int c = 0; c < 2; c++)
            audio.push_back(i < 128 ? (in[i * 2 + c] * i + tail[i][c] * (128 - i)) / 128 : in[i * 2 + c]);
    for (int i = 0; i < 128; i++)
        for (int c = 0; c < 2; c++) tail[i][c] = in[(use + i) * 2 + c];
    pending.clear();
}

API int16_t *emu_audio() { return audio.data(); }
API int emu_audio_size() { return audio.size() / 2; }
API void emu_audio_clear() { audio.clear(); }

API void emu_key(int key, int down) { down ? core->input.pressKey(key) : core->input.releaseKey(key); }

API void emu_touch(int x, int y, int down) {
    if (down) {
        core->input.pressScreen();
        core->spi.setTouch(x, y);
    }
    else {
        core->input.releaseScreen();
        core->spi.clearTouch();
    }
}

// Write a changed save to the virtual file system; returns 1 if there was one
API int emu_flush_save() {
    Cartridge &cart = core->gbaMode ? (Cartridge&)core->cartridgeGba : core->cartridgeNds;
    if (!cart.isSaveDirty()) return 0;
    cart.writeSave();
    return 1;
}

API int emu_save_state() { return core->saveStates.saveState(); }

API int emu_load_state() {
    if (core->saveStates.checkState() != STATE_SUCCESS || !core->saveStates.loadState()) return 0;
    core->seqPlayer.setFast(speed > 1);
    if (core->seqPlayer.diverged()) blend = 256;
    return 1;
}

// Which sound path is in use: 0 = real SPU, 1 = music player, 2 = fallback
API int emu_sound_mode() {
    if (!core->seqPlayer.detected()) return speed > 1 ? 2 : 0;
    return speed > 1 || core->seqPlayer.diverged();
}
API int emu_has_driver() { return core->seqPlayer.detected(); }
API uint32_t emu_ticks(int player) { return core->seqPlayer.tickCount[player]; }
API uint32_t emu_notes() { return core->seqPlayer.noteCount; }

#ifndef __EMSCRIPTEN__
API Core *emu_core() { return core; }
#else
int main() { return 0; }
#endif
