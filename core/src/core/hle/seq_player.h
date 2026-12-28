/*
    Real-time music player for fast-forward (added to NooDS for this project, GPLv3).

    Most commercial DS games drive sound through the same ARM7 driver: the ARM9 sends it
    lists of sound commands over the IPC FIFO. This class watches those commands and keeps a
    second, independent copy of the sequencer. Because the copy is clocked by audio output and
    not by emulated time, music keeps its normal tempo while the game runs at 2-4x.
*/
#pragma once

#include <cstdint>
#include <cstdio>
#include <vector>

class Core;

class SeqPlayer {
public:
    SeqPlayer(Core *core);
    void reset();
    void saveState(FILE *file);
    void loadState(FILE *file);

    void ipcFifo(uint32_t value);
    void step(int32_t *left, int32_t *right); // One 32768Hz sample, 16-bit scale

    void setFast(bool value);
    bool detected() { return sharedWork != 0; }
    bool diverged(); // True while something audible is not in step with the real driver
    uint16_t rawRealMask() { return rawMask & ~rawFast; } // Direct channels the real SPU should play
    int activePlayers();
    uint32_t noteCount = 0, tickCount[16] = {};

private:
    struct Lfo { uint8_t target, speed, depth, range; uint16_t delay; };

    // The first 0x20 bytes match the driver's track layout, since games write to it by offset
    struct Track {
        uint8_t flags, panRange; uint16_t program;
        uint8_t volume, expression; int8_t pitchBend; uint8_t bendRange;
        int8_t pan, extPan; int16_t extFader, extPitch;
        uint8_t attack, decay, sustain, release, priority; int8_t transpose;
        uint8_t portaKey, portaTime; int16_t sweepPitch;
        Lfo mod; uint16_t channelMask;
        bool used; int32_t wait; uint32_t base, cur, stack[3]; uint8_t loops[3], depth;
    };

    // Likewise for the first 0x1E bytes of the player layout
    struct Player {
        uint8_t flags, id, unk[2], prio, volume; int16_t extFader;
        uint8_t trackIdx[16]; uint16_t tempo, tempoRatio; int16_t unused, unused2;
        int32_t counter; uint32_t bank;
        bool active, prepared, paused, resumeWait, diverged;
        uint32_t startOrder, pauseOrder; int16_t vars[16];
    };

    struct Channel {
        bool active, start, autoSweep, raw, diverged; uint8_t type, env;
        int8_t track; // Owning track, or -1 when released from it
        uint32_t order; // Position in the owner's list; higher is newer
        uint8_t key, rootKey, velocity, attack, sustain, priority, panRange, duty;
        int8_t initPan, userPan; int16_t fader, volumeDb, userPitch, sweepPitch;
        uint16_t decay, release; int32_t atten, sweepCounter, sweepLength, length;
        Lfo lfo; uint16_t lfoDelay, lfoCounter;
        // Emulated hardware side
        bool on, loop, toggle, loopToggle; uint8_t format, vol, div, pan;
        int32_t buf; uint32_t pos, begin, loopPos, end; uint16_t baseTimer, timer; int32_t count;
        int32_t adpcm, adpcmLoop; int8_t index, indexLoop; uint8_t dutyPos; uint16_t noise;
    };

    struct Buffer { uint32_t addr; std::vector<uint8_t> data; bool mark; };

    Core *core;
    Track tracks[32];
    Player players[16];
    Channel channels[16];
    std::vector<Buffer> buffers; // Copies of sound data, so games can free theirs early
    std::vector<int32_t> owned[16]; // Buffers used by each player

    uint32_t sharedWork, order, random;
    uint16_t lockMask, weakMask, rawMask, rawFast, rawReady;
    int16_t globals[16];
    int32_t masterPan, surround, tickTimer;
    bool fast;

    bool inRam(uint32_t addr) { return (addr >> 24) == 2; }
    uint8_t *ram(uint32_t addr);
    uint32_t live32(uint32_t addr);
    int grab(uint32_t addr, uint32_t size);
    void collect();
    void capture(int player, uint32_t seq, uint32_t bank);
    const uint8_t *find(int player, uint32_t addr, uint32_t size, int32_t *buf = nullptr);
    uint8_t rd8(int p, uint32_t a) { auto d = find(p, a, 1); return d ? *d : 0; }
    uint16_t rd16(int p, uint32_t a) { return rd8(p, a) | (rd8(p, a + 1) << 8); }
    uint32_t rd32(int p, uint32_t a) { return rd16(p, a) | (rd16(p, a + 2) << 16); }

    void command(uint32_t id, const uint32_t *arg);
    bool realActive(int player);
    void prepare(int player, uint32_t base, uint32_t offset, uint32_t bank);
    void stopPlayer(int player);
    void stopTrack(int player, int index);
    void pausePlayer(int player, bool pause);
    void releaseTrack(int player, int track, int release);
    void freeTrack(int track);
    void muteTrack(int player, int track, int mode);
    void updateTrack(int player, int track, bool release);
    bool stepPlayer(int player, bool notes);
    bool stepTrack(int player, int track, bool notes);
    int32_t value(int player, Track &t, int type);
    int16_t *variable(int player, int index);
    void note(int player, int track, int key, int velocity, int length);
    int allocate(uint32_t mask, int priority, bool ignoreWeak);
    void dropChannel(int channel);
    void tick();
    void updateChannel(int channel);
    void startHardware(Channel &c, int index);
    int32_t sample(Channel &c, int index);
    uint16_t nextRandom();
};
