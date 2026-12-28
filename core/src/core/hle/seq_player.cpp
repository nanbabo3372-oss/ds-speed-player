/*
    Real-time music player for fast-forward. See seq_player.h. GPLv3, like the rest of the core.
*/
#include <algorithm>
#include <cmath>
#include <cstring>

#include "../core.h"

enum { PREP = BIT(1), NOTE_WAIT = BIT(1), MUTED = BIT(2), TIE = BIT(3), FINISH = BIT(4), PORTA = BIT(5), CMP = BIT(6), CHMASK = BIT(7) };
enum { ATTACK, DECAY, SUSTAIN, RELEASE };
enum { VAL_U8, VAL_U16, VAL_VLV, VAL_VAR, VAL_RAN };

static int16_t decibel[128];
static uint8_t volumes[724];
static uint32_t pitches[768];
static int8_t sine[33];

static int decayRate(int v) {
    return v == 127 ? 0xFFFF : v == 126 ? 0x3C00 : v < 50 ? (v & 0xFF) * 2 + 1 : 0x1E00 / std::max(1, 126 - v);
}

static int attackRate(int v) {
    static const uint8_t table[] = { 0, 1, 5, 14, 26, 38, 51, 63, 73, 84, 92, 100, 109, 116, 123, 127, 132, 137, 143 };
    return v < 109 ? 255 - v : table[std::max(0, 127 - v)];
}

static int clampTo(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

SeqPlayer::SeqPlayer(Core *core): core(core) {
    // Attenuation in 0.1dB steps; velocity and volume are squared, as in the driver
    decibel[0] = -32768;
    for (int i = 1; i < 128; i++) decibel[i] = std::max(-722.0, std::floor(400 * std::log10(i / 127.0) + 0.5));
    for (int i = 0; i < 724; i++) {
        // Channel volume with its divider factored in (-6dB, -12dB, -24dB steps)
        int shift = i < 723 - 240 ? 4 : i < 723 - 120 ? 2 : i < 723 - 60 ? 1 : 0;
        volumes[i] = clampTo(std::pow(10.0, (i - 723) / 200.0) * 127 * (1 << shift) + 0.5, 0, 127);
    }
    for (int i = 0; i < 768; i++) pitches[i] = 65536 * (std::pow(2.0, i / 768.0) - 1) + 0.5;
    for (int i = 0; i < 33; i++) sine[i] = std::floor(127 * std::sin(i * M_PI / 64) + 0.5);
    reset();
}

void SeqPlayer::reset() {
    memset(tracks, 0, sizeof(tracks));
    memset(players, 0, sizeof(players));
    memset(channels, 0, sizeof(channels));
    memset(globals, 0xFF, sizeof(globals));
    for (auto &o : owned) o.clear();
    buffers.clear();
    sharedWork = order = 0;
    random = 0x12345678;
    lockMask = weakMask = rawMask = rawFast = rawReady = 0;
    masterPan = -1;
    surround = tickTimer = 0;
    fast = false;
}

void SeqPlayer::saveState(FILE *file) {
    fwrite(tracks, sizeof(tracks), 1, file);
    fwrite(players, sizeof(players), 1, file);
    fwrite(channels, sizeof(channels), 1, file);
    fwrite(globals, sizeof(globals), 1, file);
    uint32_t head[] = { sharedWork, order, random, lockMask, weakMask, rawMask, rawFast, rawReady,
        (uint32_t)masterPan, (uint32_t)surround, (uint32_t)tickTimer, (uint32_t)buffers.size() };
    fwrite(head, sizeof(head), 1, file);
    for (auto &b : buffers) {
        uint32_t info[] = { b.addr, (uint32_t)b.data.size() };
        fwrite(info, sizeof(info), 1, file);
        if (info[1]) fwrite(b.data.data(), info[1], 1, file);
    }
    for (auto &o : owned) {
        uint32_t n = o.size();
        fwrite(&n, 4, 1, file);
        if (n) fwrite(o.data(), 4, n, file);
    }
}

void SeqPlayer::loadState(FILE *file) {
    bool wasFast = fast;
    reset();
    uint32_t head[12];
    fread(tracks, sizeof(tracks), 1, file);
    fread(players, sizeof(players), 1, file);
    fread(channels, sizeof(channels), 1, file);
    fread(globals, sizeof(globals), 1, file);
    if (fread(head, sizeof(head), 1, file) != 1 || head[11] > 0x10000) return reset();
    sharedWork = head[0]; order = head[1]; random = head[2]; lockMask = head[3]; weakMask = head[4];
    rawMask = head[5]; rawFast = head[6]; rawReady = head[7]; masterPan = head[8]; surround = head[9]; tickTimer = head[10];
    for (uint32_t i = 0; i < head[11]; i++) {
        uint32_t info[2];
        if (fread(info, sizeof(info), 1, file) != 1 || info[1] > 0x400000) return reset();
        buffers.push_back({ info[0], std::vector<uint8_t>(info[1]), false });
        if (info[1]) fread(buffers.back().data.data(), info[1], 1, file);
    }
    for (auto &o : owned) {
        uint32_t n = 0;
        if (fread(&n, 4, 1, file) != 1 || n > 0x10000) return reset();
        o.resize(n);
        if (n) fread(o.data(), 4, n, file);
        for (int32_t id : o) if (id < 0 || id >= (int)buffers.size()) return reset();
    }
    setFast(wasFast);
}

// ---- Sound data ----------------------------------------------------------------------------

uint8_t *SeqPlayer::ram(uint32_t addr) { return core->memory.getRam() + (addr & 0x3FFFFF); }
uint32_t SeqPlayer::live32(uint32_t addr) { return inRam(addr) ? U8TO32(ram(addr & ~3), 0) : 0; }

int SeqPlayer::grab(uint32_t addr, uint32_t size) {
    // Copy a block of RAM, reusing an earlier copy if nothing changed
    if (!inRam(addr)) return -1;
    size = std::min(size, 0x400000 - (addr & 0x3FFFFF));
    int slot = -1;
    for (int i = 0; i < (int)buffers.size(); i++) {
        Buffer &b = buffers[i];
        if (b.data.empty()) slot = i;
        else if (b.addr == addr && b.data.size() == size && !memcmp(b.data.data(), ram(addr), size)) return i;
    }
    if (slot < 0) { slot = buffers.size(); buffers.push_back({}); }
    buffers[slot].addr = addr;
    buffers[slot].data.assign(ram(addr), ram(addr) + size);
    return slot;
}

void SeqPlayer::collect() {
    // Free copies that no player or sounding channel refers to
    for (auto &b : buffers) b.mark = false;
    for (int i = 0; i < 16; i++) {
        if (!players[i].active) owned[i].clear();
        for (int32_t id : owned[i]) buffers[id].mark = true;
        if (channels[i].on && channels[i].buf >= 0) buffers[channels[i].buf].mark = true;
    }
    for (auto &b : buffers) if (!b.mark) std::vector<uint8_t>().swap(b.data);
}

void SeqPlayer::capture(int p, uint32_t seq, uint32_t bank) {
    auto add = [&](uint32_t addr, uint32_t size) { int id = grab(addr, size); if (id >= 0) owned[p].push_back(id); };
    auto fileSize = [&](uint32_t addr, const char *magic, uint32_t fallback) {
        uint32_t size = live32(addr + 8);
        return (inRam(addr) && !memcmp(ram(addr), magic, 4) && size < 0x400000) ? size : fallback;
    };

    // The pointer is to the event data; a standalone sequence has its header right before it
    uint32_t size = fileSize(seq - 0x1C, "SSEQ", 0);
    add(seq, size > 0x1C ? size - 0x1C : 0x10000);
    if (!inRam(bank)) return;
    add(bank, fileSize(bank, "SBNK", 0x10000));
    for (int i = 0; i < 4; i++) {
        uint32_t arc = live32(bank + 0x18 + i * 8);
        if (!inRam(arc)) continue;
        uint32_t count = std::min(live32(arc + 0x38), 0x4000U);

        // Archives loaded wave by wave hold absolute pointers to waves elsewhere in RAM
        bool split = false;
        for (uint32_t j = 0; j < count; j++) {
            uint32_t wave = live32(arc + 0x3C + j * 4);
            if (!inRam(wave)) continue;
            split = true;
            add(wave, 12 + ((live32(wave + 4) >> 16) + (live32(wave + 8) & 0x3FFFFF)) * 4);
        }
        uint32_t table = 0x3C + count * 4;
        add(arc, split ? table : std::max(table, fileSize(arc, "SWAR", 0x40000)));
    }
}

const uint8_t *SeqPlayer::find(int p, uint32_t addr, uint32_t size, int32_t *buf) {
    for (int32_t id : owned[p]) {
        Buffer &b = buffers[id];
        if (addr < b.addr || addr + size > b.addr + b.data.size()) continue;
        if (buf) *buf = id;
        return &b.data[addr - b.addr];
    }
    return nullptr;
}

// ---- Commands from the game ----------------------------------------------------------------

void SeqPlayer::ipcFifo(uint32_t value) {
    // Tag 7 is the sound driver; its payload is a pointer to a linked list of commands
    uint32_t addr = value >> 6;
    if ((value & 0x1F) != 7 || !inRam(addr)) return;
    for (int i = 0; i < 256 && inRam(addr) && !(addr & 3); i++) {
        uint32_t cmd[6];
        for (int j = 0; j < 6; j++) cmd[j] = live32(addr + j * 4);
        if (cmd[1] > 0x21) return;
        command(cmd[1], &cmd[2]);
        addr = cmd[0];
    }
}

bool SeqPlayer::realActive(int p) { return live32(sharedWork + 4) & BIT(p); }

void SeqPlayer::command(uint32_t id, const uint32_t *arg) {
    int p = arg[0] & 0xF;
    Player &pl = players[p];
    auto eachTrack = [&](uint32_t mask, auto func) {
        for (int i = 0; i < 16; i++)
            if ((mask & BIT(i)) && pl.active && pl.trackIdx[i] != 0xFF) func(pl.trackIdx[i]);
    };

    switch (id) {
    case 0x00: prepare(p, arg[1], arg[2], arg[3]); pl.prepared = true; break;
    case 0x01: stopPlayer(p); break;
    case 0x02: prepare(p, arg[1], arg[2], arg[3]); break;
    case 0x03: pl.prepared = true; break;
    case 0x04: pausePlayer(p, arg[1]); break;
    case 0x05: // Skip ahead
        eachTrack(0xFFFF, [&](int t) { releaseTrack(p, t, 127); freeTrack(t); });
        for (uint32_t i = 0; i < std::min(arg[1], 0x40000U) && pl.active; i++)
            if (!stepPlayer(p, false)) stopPlayer(p);
        break;
    case 0x06: { // Player parameter
        uint32_t off = arg[1], size = arg[3];
        if (size <= 4 && ((off >= 4 && off + size <= 8) || (off >= 0x18 && off + size <= 0x1C)))
            memcpy((uint8_t*)&pl + off, &arg[2], size);
        break;
    }
    case 0x07: { // Track parameter
        uint32_t off = arg[2], size = arg[0] >> 24;
        if (size <= 4 && off >= 1 && off + size <= 0x20)
            eachTrack(arg[1], [&](int t) { memcpy((uint8_t*)&tracks[t] + off, &arg[3], size); });
        break;
    }
    case 0x08: eachTrack(arg[1], [&](int t) { muteTrack(p, t, arg[2]); }); break;
    case 0x09: eachTrack(arg[1], [&](int t) { tracks[t].channelMask = arg[2]; tracks[t].flags |= CHMASK; }); break;
    case 0x0A: pl.vars[arg[1] & 0xF] = arg[2]; break;
    case 0x0B: globals[p] = arg[1]; break;

    case 0x0C: // Start channels that were set up directly
        for (int i = 0; i < 16; i++) {
            if (!(arg[0] & rawReady & BIT(i))) continue;
            startHardware(channels[i], i);
            rawReady &= ~BIT(i);
            rawFast = (rawFast & ~BIT(i)) | (fast ? BIT(i) : 0);
        }
        break;
    case 0x0D: // Stop them
        for (int i = 0; i < 16; i++)
            if ((arg[0] & BIT(i)) && channels[i].raw) channels[i].on = false;
        break;

    case 0x0E: case 0x0F: case 0x10: { // Set up a channel directly
        int i = arg[0] & 0xF;
        Channel &c = channels[i];
        dropChannel(i);
        c = {};
        c.raw = true;
        c.track = -1;
        c.buf = -1;
        rawMask |= BIT(i);
        rawReady |= BIT(i);
        if (id == 0x0E) {
            uint32_t addr = arg[1] & 0x7FFFFFF, loopStart = (arg[3] & 0xFFFF) * 4, len = (arg[2] & 0x3FFFFF) * 4;
            c.format = (arg[3] >> 24) & 3;
            c.vol = (arg[2] >> 24) & 0x7F;
            c.div = (arg[2] >> 22) & 3;
            c.timer = arg[0] >> 16;
            c.pan = (arg[3] >> 16) & 0x7F;
            // Looped direct channels are streams refilled at game speed, so only one-shots can be replayed
            if (((arg[3] >> 26) & 3) == 1) { rawReady &= ~BIT(i); break; }
            if ((c.buf = grab(addr, loopStart + len)) < 0) { rawReady &= ~BIT(i); break; }
            c.end = buffers[c.buf].data.size();
        }
        else {
            c.format = 3;
            c.duty = id == 0x0F ? arg[3] & 7 : 0;
            c.vol = arg[1] & 0x7F;
            c.div = (arg[1] >> 8) & 3;
            c.timer = arg[2] >> 8;
            c.pan = arg[2] & 0x7F;
        }
        break;
    }

    case 0x13: for (int i = 0; i < 16; i++) if ((arg[0] & BIT(i)) && channels[i].raw) channels[i].timer = arg[1]; break;
    case 0x14: for (int i = 0; i < 16; i++) if ((arg[0] & BIT(i)) && channels[i].raw) { channels[i].vol = arg[1] & 0x7F; channels[i].div = arg[2] & 3; } break;
    case 0x15: for (int i = 0; i < 16; i++) if ((arg[0] & BIT(i)) && channels[i].raw) channels[i].pan = arg[1] & 0x7F; break;
    case 0x16: surround = arg[0] & 0x7FFF; break;
    case 0x18: masterPan = (int32_t)arg[0]; break;

    case 0x1A: case 0x1C: // Lock channels, or just stop the unlocked ones
        for (int i = 0; i < 16; i++) {
            if (!(arg[0] & BIT(i)) || (lockMask & BIT(i))) continue;
            dropChannel(i);
            channels[i].on = channels[i].active = false;
            channels[i].priority = 0;
        }
        if (id == 0x1A) ((arg[1] & 1) ? weakMask : lockMask) |= arg[0];
        break;
    case 0x1B: // Unlock channels
        ((arg[1] & 1) ? weakMask : lockMask) &= ~arg[0];
        if (!(arg[1] & 1)) {
            rawMask &= ~arg[0];
            rawReady &= ~arg[0];
        }
        break;

    case 0x1D: sharedWork = inRam(arg[0]) ? arg[0] : 0; break;

    case 0x1E: case 0x1F: // Sequence or bank data is going away
        for (int i = 0; i < 16; i++) {
            // If the real sequence already finished, let the slower copy end naturally from its own data
            if (!players[i].active || !realActive(i)) continue;
            bool hit = id == 0x1F && arg[0] <= players[i].bank && players[i].bank <= arg[1];
            for (int j = 0; id == 0x1E && j < 16; j++)
                if (players[i].trackIdx[j] != 0xFF && arg[0] <= tracks[players[i].trackIdx[j]].cur &&
                    tracks[players[i].trackIdx[j]].cur <= arg[1]) hit = true;
            if (hit) stopPlayer(i);
        }
        break;
    // 0x11/0x12 capture and alarms, 0x17 master volume (read from the SPU), 0x19 output routing,
    // 0x20 wave invalidation (copies are used) and 0x21 driver info need no handling
    }
}

void SeqPlayer::setFast(bool value) {
    fast = value;
    if (!fast) return;
    for (auto &p : players) if (p.active) p.diverged = true;
    for (auto &c : channels) if (c.on && !c.raw) c.diverged = true;
}

bool SeqPlayer::diverged() {
    for (auto &p : players) if (p.active && p.diverged) return true;
    for (auto &c : channels) if (c.on && c.diverged) return true;
    return false;
}

int SeqPlayer::activePlayers() {
    int n = 0;
    for (auto &p : players) n += p.active;
    return n;
}

// ---- Players and tracks --------------------------------------------------------------------

void SeqPlayer::prepare(int p, uint32_t base, uint32_t offset, uint32_t bank) {
    stopPlayer(p);
    collect();
    Player &pl = players[p];
    pl = {};
    pl.id = p;
    pl.prio = 64;
    pl.volume = 127;
    pl.tempo = 120;
    pl.tempoRatio = 256;
    pl.counter = 240;
    pl.bank = bank;
    pl.diverged = fast;
    pl.startOrder = ++order;
    memset(pl.trackIdx, 0xFF, sizeof(pl.trackIdx));
    memset(pl.vars, 0xFF, sizeof(pl.vars));
    owned[p].clear();
    capture(p, base, bank);
    tickCount[p] = 0;

    // Track 0 always exists; an 0xFE event at the start lists any others
    uint32_t mask = 1, cur = base + offset;
    if (rd8(p, cur) == 0xFE) {
        mask |= rd16(p, cur + 1);
        cur += 3;
    }
    for (int i = 0; i < 16; i++) {
        if (!(mask & BIT(i))) continue;
        int t = 0;
        while (t < 32 && tracks[t].used) t++;
        if (t == 32) break;
        Track &tr = tracks[t];
        tr = {};
        tr.used = true;
        tr.flags = NOTE_WAIT | CMP;
        tr.priority = 64;
        tr.volume = tr.expression = tr.panRange = 127;
        tr.attack = tr.decay = tr.sustain = tr.release = 255;
        tr.bendRange = 2;
        tr.portaKey = 60;
        tr.channelMask = 0xFFFF;
        tr.mod = { 0, 16, 0, 1, 0 };
        if (i == 0) { tr.base = base; tr.cur = cur; }
        pl.trackIdx[i] = t;
    }
    pl.active = true;
}

void SeqPlayer::stopTrack(int p, int i) {
    int t = players[p].trackIdx[i];
    if (t == 0xFF) return;
    releaseTrack(p, t, -1);
    freeTrack(t);
    tracks[t].used = false;
    players[p].trackIdx[i] = 0xFF;
}

void SeqPlayer::stopPlayer(int p) {
    if (!players[p].active) return;
    for (int i = 0; i < 16; i++) stopTrack(p, i);
    players[p].active = false;
}

void SeqPlayer::pausePlayer(int p, bool pause) {
    Player &pl = players[p];
    if (!pause) {
        // A jingle that finished early in game time may still be playing here; resume the music after it
        pl.resumeWait = false;
        for (int i = 0; i < 16 && fast && pl.paused; i++)
            if (i != p && players[i].active && players[i].startOrder > pl.pauseOrder && !realActive(i)) pl.resumeWait = true;
        if (!pl.resumeWait) pl.paused = false;
        return;
    }
    if (!pl.paused) pl.pauseOrder = order;
    pl.paused = true;
    pl.resumeWait = false;
    for (int i = 0; i < 16 && pl.active; i++) {
        if (pl.trackIdx[i] == 0xFF) continue;
        releaseTrack(p, pl.trackIdx[i], 127);
        freeTrack(pl.trackIdx[i]);
    }
}

void SeqPlayer::releaseTrack(int p, int t, int release) {
    updateTrack(p, t, false);
    for (auto &c : channels) {
        if (!c.active || c.track != t) continue;
        if (release >= 0) c.release = decayRate(release & 0xFF);
        c.priority = 1;
        c.env = RELEASE;
    }
}

void SeqPlayer::freeTrack(int t) {
    for (auto &c : channels) if (c.track == t) c.track = -1;
}

void SeqPlayer::muteTrack(int p, int t, int mode) {
    if (mode < 0 || mode > 3) return;
    if (mode) tracks[t].flags |= MUTED; else tracks[t].flags &= ~MUTED;
    if (mode >= 2) releaseTrack(p, t, mode == 3 ? 127 : -1);
    if (mode == 3) freeTrack(t);
}

void SeqPlayer::updateTrack(int p, int t, bool release) {
    // Pass track and player settings on to the channels they own
    Track &tr = tracks[t];
    Player &pl = players[p];
    int vol = decibel[tr.volume & 127] + decibel[tr.expression & 127] + decibel[pl.volume & 127];
    int pitch = ((tr.pitchBend * (tr.bendRange << 6)) >> 7) + tr.extPitch;
    int pan = tr.panRange == 127 ? tr.pan : (tr.pan * tr.panRange + 0x40) >> 7;
    for (auto &c : channels) {
        if (!c.active || c.track != t) continue;
        c.fader = clampTo(tr.extFader + pl.extFader, -32768, 32767);
        if (c.env == RELEASE) continue;
        c.volumeDb = clampTo(vol, -32768, 32767);
        c.userPitch = pitch;
        c.userPan = clampTo(pan + tr.extPan, -128, 127);
        c.panRange = tr.panRange;
        c.lfo = tr.mod;
        if (c.length == 0 && release) {
            c.priority = 1;
            c.env = RELEASE;
        }
    }
}

bool SeqPlayer::stepPlayer(int p, bool notes) {
    bool playing = false;
    for (int i = 0; i < 16; i++) {
        int t = players[p].trackIdx[i];
        if (t == 0xFF || !tracks[t].cur) continue;
        if (stepTrack(p, t, notes)) playing = true;
        else stopTrack(p, i);
    }
    tickCount[p]++;
    return playing;
}

uint16_t SeqPlayer::nextRandom() { return (random = random * 1664525 + 1013904223) >> 16; }

int16_t *SeqPlayer::variable(int p, int i) {
    return i < 16 ? &players[p].vars[i] : i < 32 ? &globals[i - 16] : nullptr;
}

int32_t SeqPlayer::value(int p, Track &t, int type) {
    switch (type) {
    case VAL_U8: return rd8(p, t.cur++);
    case VAL_U16: t.cur += 2; return rd16(p, t.cur - 2);
    case VAL_VLV: {
        int32_t v = 0;
        for (int i = 0; i < 5; i++) {
            uint8_t b = rd8(p, t.cur++);
            v = (v << 7) | (b & 0x7F);
            if (!(b & 0x80)) break;
        }
        return v;
    }
    case VAL_VAR: { int16_t *v = variable(p, rd8(p, t.cur++)); return v ? *v : 0; }
    default: {
        int lo = (int16_t)rd16(p, t.cur), hi = (int16_t)rd16(p, t.cur + 2);
        t.cur += 4;
        return ((int64_t)nextRandom() * (hi - lo + 1) >> 16) + lo;
    }}
}

bool SeqPlayer::stepTrack(int p, int index, bool notes) {
    Track &t = tracks[index];
    Player &pl = players[p];
    bool sounding = false;
    for (auto &c : channels) {
        if (!c.active || c.track != index) continue;
        sounding = true;
        if (c.length > 0) c.length--;
        if (!c.autoSweep && c.sweepCounter < c.sweepLength) c.sweepCounter++;
    }

    if (t.flags & FINISH) {
        if (sounding) return true;
        t.flags &= ~FINISH;
    }
    if (t.wait > 0 && --t.wait > 0) return true;

    // Limit events per tick so that bad data can't hang the player
    for (int guard = 0; !t.wait && !(t.flags & FINISH); guard++) {
        if (guard > 4096 || !find(p, t.cur, 1)) return false;
        uint8_t cmd = rd8(p, t.cur++);
        bool run = true;
        int type = -1;
        if (cmd == 0xA2) { cmd = rd8(p, t.cur++); run = t.flags & CMP; }
        if (cmd == 0xA0) { cmd = rd8(p, t.cur++); type = VAL_RAN; }
        if (cmd == 0xA1) { cmd = rd8(p, t.cur++); type = VAL_VAR; }

        if (cmd < 0x80) { // Note
            int velocity = rd8(p, t.cur++);
            int length = value(p, t, type < 0 ? VAL_VLV : type);
            if (!run) continue;
            int key = clampTo(cmd + t.transpose, 0, 127);
            if (!(t.flags & MUTED) && notes) note(p, index, key, velocity & 127, length > 0 ? length : -1);
            t.portaKey = key;
            if (t.flags & NOTE_WAIT) {
                t.wait = std::max(0, length);
                if (length == 0) t.flags |= FINISH;
            }
            continue;
        }

        auto flag = [&](int bit, bool on) { t.flags = on ? t.flags | bit : t.flags & ~bit; };
        switch (cmd >> 4) {
        case 0x8: {
            int v = value(p, t, type < 0 ? VAL_VLV : type);
            if (!run) break;
            if (cmd == 0x80) t.wait = std::max(0, v);
            if (cmd == 0x81 && v < 0x10000) t.program = v;
            break;
        }
        case 0x9: {
            int other = cmd == 0x93 ? rd8(p, t.cur++) : 0;
            uint32_t off = rd16(p, t.cur) | (rd8(p, t.cur + 2) << 16);
            if (cmd < 0x93 || cmd > 0x95) break;
            t.cur += 3;
            if (!run) break;
            if (cmd == 0x93) { // Open a track
                int o = other < 16 ? pl.trackIdx[other] : 0xFF;
                if (o == 0xFF || o == index) break;
                releaseTrack(p, o, -1);
                freeTrack(o);
                tracks[o].base = t.base;
                tracks[o].cur = t.base + off;
            }
            else if (cmd == 0x94) { // Jump
                t.cur = t.base + off;
            }
            else if (t.depth < 3) { // Call
                t.stack[t.depth++] = t.cur;
                t.cur = t.base + off;
            }
            break;
        }
        case 0xB: {
            int16_t *var = variable(p, rd8(p, t.cur++));
            int16_t v = value(p, t, type < 0 ? VAL_U16 : type);
            if (!run || !var) break;
            switch (cmd) {
            case 0xB0: *var = v; break;
            case 0xB1: *var += v; break;
            case 0xB2: *var -= v; break;
            case 0xB3: *var *= v; break;
            case 0xB4: if (v) *var /= v; break;
            case 0xB5: *var = v >= 0 ? *var << (v & 31) : *var >> (-v & 31); break;
            case 0xB6: { int r = (nextRandom() * (std::abs((int)v) + 1)) >> 16; *var = v < 0 ? -r : r; break; }
            case 0xB8: flag(CMP, *var == v); break;
            case 0xB9: flag(CMP, *var >= v); break;
            case 0xBA: flag(CMP, *var > v); break;
            case 0xBB: flag(CMP, *var <= v); break;
            case 0xBC: flag(CMP, *var < v); break;
            case 0xBD: flag(CMP, *var != v); break;
            }
            break;
        }
        case 0xC: case 0xD: {
            uint8_t v = value(p, t, type < 0 ? VAL_U8 : type);
            if (!run) break;
            switch (cmd) {
            case 0xC0: t.pan = v - 64; break;
            case 0xC1: t.volume = v; break;
            case 0xC2: pl.volume = v; break;
            case 0xC3: t.transpose = v; break;
            case 0xC4: t.pitchBend = v; break;
            case 0xC5: t.bendRange = v; break;
            case 0xC6: t.priority = v; break;
            case 0xC7: flag(NOTE_WAIT, v & 1); break;
            case 0xC8: flag(TIE, v & 1); releaseTrack(p, index, -1); freeTrack(index); break;
            case 0xC9: t.portaKey = v + t.transpose; t.flags |= PORTA; break;
            case 0xCA: t.mod.depth = v; break;
            case 0xCB: t.mod.speed = v; break;
            case 0xCC: t.mod.target = v; break;
            case 0xCD: t.mod.range = v; break;
            case 0xCE: flag(PORTA, v & 1); break;
            case 0xCF: t.portaTime = v; break;
            case 0xD0: t.attack = v; break;
            case 0xD1: t.decay = v; break;
            case 0xD2: t.sustain = v; break;
            case 0xD3: t.release = v; break;
            case 0xD4: if (t.depth < 3) { t.stack[t.depth] = t.cur; t.loops[t.depth++] = v; } break;
            case 0xD5: t.expression = v; break;
            case 0xD7: muteTrack(p, index, v); break;
            }
            break;
        }
        case 0xE: {
            int16_t v = value(p, t, type < 0 ? VAL_U16 : type);
            if (!run) break;
            if (cmd == 0xE0) t.mod.delay = v;
            if (cmd == 0xE1) pl.tempo = v;
            if (cmd == 0xE3) t.sweepPitch = v;
            break;
        }
        case 0xF:
            if (!run) break;
            if (cmd == 0xFF) return false;
            if (cmd == 0xFD && t.depth) t.cur = t.stack[--t.depth];
            if (cmd == 0xFC && t.depth) { // Loop end; a count of zero repeats forever
                uint8_t &n = t.loops[t.depth - 1];
                if (n && --n == 0) t.depth--;
                else t.cur = t.stack[t.depth - 1];
            }
            break;
        }
    }
    return true;
}

// ---- Notes and channels --------------------------------------------------------------------

void SeqPlayer::dropChannel(int i) {
    channels[i].track = -1;
}

int SeqPlayer::allocate(uint32_t mask, int priority, bool ignoreWeak) {
    static const uint8_t order[] = { 4, 5, 6, 7, 2, 0, 3, 1, 8, 9, 10, 11, 14, 12, 15, 13 };
    static const uint8_t shifts[] = { 0, 1, 2, 4 };
    mask &= ~lockMask;
    if (!ignoreWeak) mask &= ~weakMask;
    int best = -1;
    auto loud = [&](int i) { return (channels[i].vol << 4) >> shifts[channels[i].div]; };
    for (int i : order) {
        if (!(mask & BIT(i))) continue;
        if (best < 0 || channels[i].priority < channels[best].priority ||
            (channels[i].priority == channels[best].priority && loud(i) < loud(best))) best = i;
    }
    return (best >= 0 && (priority & 0xFF) >= channels[best].priority) ? best : -1;
}

void SeqPlayer::note(int p, int index, int key, int velocity, int length) {
    Track &t = tracks[index];
    Player &pl = players[p];
    Channel *ch = nullptr;

    if (t.flags & TIE) {
        // Tied notes carry on with the newest channel instead of starting another
        for (auto &c : channels)
            if (c.active && c.track == index && (!ch || c.order > ch->order)) ch = &c;
        if (ch) { ch->key = key; ch->velocity = velocity; }
    }

    if (!ch) {
        // Look up the instrument
        if (t.program >= rd32(p, pl.bank + 0x38)) return;
        uint32_t entry = rd32(p, pl.bank + 0x3C + t.program * 4), inst = pl.bank + (entry >> 8);
        int type = entry & 0xFF;
        if (type == 16) { // Drum set
            int lo = rd8(p, inst), hi = rd8(p, inst + 1);
            if (key < lo || key > hi) return;
            inst += 2 + (key - lo) * 12;
        }
        else if (type == 17) { // Key split
            int i = 0;
            while (i < 8 && key > rd8(p, inst + i)) i++;
            if (i == 8) return;
            inst += 8 + i * 12;
        }
        if (type >= 16) { type = rd8(p, inst); inst += 2; }
        if (type < 1 || type > 4) return;

        int i = allocate((type == 2 ? 0x3F00 : type == 3 ? 0xC000 : 0xFFFF) & t.channelMask, pl.prio + t.priority, t.flags & CHMASK);
        if (i < 0) return;
        Channel &c = channels[i];
        c = {};
        c.track = -1;
        c.buf = -1;
        c.duty = rd16(p, inst) & 7;
        c.format = 3;
        c.baseTimer = 8006;

        if (type == 1 || type == 4) { // Sampled
            uint32_t n = rd16(p, inst), a = rd16(p, inst + 2), wave;
            if (type == 4) wave = n | (a << 16);
            else {
                uint32_t arc = a < 4 ? rd32(p, pl.bank + 0x18 + a * 8) : 0;
                if (!arc || n >= rd32(p, arc + 0x38)) return;
                wave = rd32(p, arc + 0x3C + n * 4);
                if (!wave) return;
                if (!inRam(wave)) wave += arc;
            }
            const uint8_t *head = find(p, wave, 12, &c.buf);
            if (!head) return;
            c.format = head[0] & 3;
            c.loop = head[1];
            c.baseTimer = U8TO16(head, 4);
            Buffer &b = buffers[c.buf];
            c.begin = wave + 12 - b.addr;
            c.loopPos = c.begin + U8TO16(head, 6) * 4;
            c.end = std::min<uint32_t>(b.data.size(), c.loopPos + (U8TO32(head, 8) & 0x3FFFFF) * 4);
            if (c.begin >= c.end || c.format == 3) { c.buf = -1; return; }
        }

        int release = rd8(p, inst + 8);
        if (release == 0xFF) { length = -1; release = 0; }
        c.rootKey = rd8(p, inst + 4);
        c.attack = attackRate(rd8(p, inst + 5));
        c.decay = decayRate(rd8(p, inst + 6));
        c.sustain = rd8(p, inst + 7) & 127;
        c.release = decayRate(release);
        c.initPan = rd8(p, inst + 9) - 64;
        c.type = type;
        c.key = key;
        c.velocity = velocity;
        c.length = (t.flags & TIE) ? -1 : length;
        c.priority = pl.prio + t.priority;
        c.panRange = 127;
        c.lfo = { 0, 16, 0, 1, 0 };
        c.atten = -723 * 128;
        c.autoSweep = c.active = c.start = true;
        c.track = index;
        c.order = ++order;
        c.vol = 127;
        c.diverged = pl.diverged;
        noteCount++;
        ch = &c;
    }

    if (t.attack != 0xFF) ch->attack = attackRate(t.attack);
    if (t.decay != 0xFF) ch->decay = decayRate(t.decay);
    if (t.sustain != 0xFF) ch->sustain = t.sustain & 127;
    if (t.release != 0xFF) ch->release = decayRate(t.release);
    ch->sweepPitch = t.sweepPitch + ((t.flags & PORTA) ? (t.portaKey - key) * 64 : 0);
    ch->sweepCounter = 0;
    ch->autoSweep = t.portaTime;
    ch->sweepLength = t.portaTime ? (t.portaTime * t.portaTime * std::abs((int)ch->sweepPitch)) >> 11 : length;
}

void SeqPlayer::updateChannel(int i) {
    Channel &c = channels[i];
    if (!c.active) return;
    if (!c.start && !c.on) { // The sample ran out
        c.active = false;
        c.track = -1;
        c.priority = c.vol = 0;
        return;
    }

    // Envelope
    switch (c.env) {
    case ATTACK:
        c.atten = -((-c.atten * c.attack) >> 8);
        if (!c.atten) c.env = DECAY;
        break;
    case DECAY:
        c.atten -= c.decay;
        if (c.atten <= decibel[c.sustain] * 128) { c.atten = decibel[c.sustain] * 128; c.env = SUSTAIN; }
        break;
    case RELEASE:
        c.atten -= c.release;
        break;
    }

    int vol = decibel[c.velocity] + (c.atten >> 7) + c.volumeDb + c.fader;
    int pitch = (c.key - c.rootKey) * 64 + c.userPitch, pan = 0;
    if (c.sweepPitch && c.sweepCounter < c.sweepLength) {
        pitch += (int64_t)c.sweepPitch * (c.sweepLength - c.sweepCounter) / c.sweepLength;
        if (c.autoSweep) c.sweepCounter++;
    }

    // Vibrato, tremolo and auto-pan
    if (c.lfo.depth && c.lfoDelay >= c.lfo.delay) {
        int x = (c.lfoCounter >> 8) & 0x7F;
        int s = x < 32 ? sine[x] : x < 64 ? sine[64 - x] : x < 96 ? -sine[x - 64] : -sine[128 - x];
        int64_t v = (int64_t)s * c.lfo.depth * c.lfo.range;
        v = (c.lfo.target == 1 ? v * 60 : v * 64) >> 14;
        if (c.lfo.target == 0) pitch += v;
        if (c.lfo.target == 1 && vol > -32768) vol += v;
        if (c.lfo.target == 2) pan += v;
    }
    if (c.lfoDelay < c.lfo.delay) c.lfoDelay++;
    else c.lfoCounter = (c.lfoCounter + (c.lfo.speed << 6)) & 0x7FFF;

    pan += c.initPan;
    if (c.panRange != 127) pan = (pan * c.panRange + 0x40) >> 7;
    c.pan = clampTo(pan + c.userPan + 64, 0, 127);

    if (c.env == RELEASE && vol <= -723) { // Faded out
        c.active = c.on = false;
        c.track = -1;
        c.priority = c.vol = 0;
        return;
    }
    vol = clampTo(vol, -723, 0);
    c.vol = volumes[vol + 723];
    c.div = vol < -240 ? 3 : vol < -120 ? 2 : vol < -60 ? 1 : 0;

    // Convert the pitch, in 1/64 semitones, to a hardware timer period
    int octave = 0, rem = -pitch;
    while (rem < 0) { octave--; rem += 768; }
    while (rem >= 768) { octave++; rem -= 768; }
    double timer = std::ldexp((double)(pitches[rem] + 0x10000) * c.baseTimer, octave - 16);
    c.timer = timer < 16 ? 16 : timer > 65535 ? 65535 : (int)timer;
    if (c.type == 2) c.timer &= 0xFFFC;

    if (c.start) {
        c.start = false;
        startHardware(c, i);
    }
}

void SeqPlayer::tick() {
    // Resume players that were waiting for a jingle to end
    for (auto &pl : players) {
        if (!pl.resumeWait) continue;
        bool wait = false;
        for (int i = 0; i < 16; i++)
            if (&players[i] != &pl && players[i].active && players[i].startOrder > pl.pauseOrder && !realActive(i)) wait = true;
        if (!wait) pl.resumeWait = pl.paused = false;
    }

    for (int p = 0; p < 16; p++) {
        Player &pl = players[p];
        if (!pl.active || !pl.prepared) continue;
        if (!pl.paused) {
            int ticks = pl.counter / 240;
            pl.counter %= 240;
            for (int i = 0; i < ticks && pl.active; i++)
                if (!stepPlayer(p, true)) stopPlayer(p);
            pl.counter += (pl.tempo * pl.tempoRatio) >> 8;
        }
        for (int i = 0; i < 16 && pl.active; i++)
            if (pl.trackIdx[i] != 0xFF) updateTrack(p, pl.trackIdx[i], true);
    }
    for (int i = 0; i < 16; i++) updateChannel(i);
    nextRandom();
}

// ---- Sound generation ----------------------------------------------------------------------

void SeqPlayer::startHardware(Channel &c, int i) {
    c.on = true;
    c.count = 0;
    c.pos = c.begin;
    c.toggle = false;
    c.dutyPos = 0;
    c.noise = 0x7FFF;
    if (c.format == 2 && c.buf >= 0) {
        if (c.begin + 4 > c.end) { c.on = false; return; }
        const uint8_t *d = &buffers[c.buf].data[c.begin];
        c.adpcm = (int16_t)(d[0] | (d[1] << 8));
        c.index = std::min(d[2] & 0x7F, 88);
        c.pos += 4;
    }
}

int32_t SeqPlayer::sample(Channel &c, int i) {
    static const int8_t steps[] = { -1, -1, -1, -1, 2, 4, 6, 8 };
    static const std::vector<int16_t> table = [] {
        // Standard IMA step sizes
        std::vector<int16_t> t = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
            73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
            724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
            4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
            27086, 29794, 32767 };
        return t;
    }();

    const uint8_t *d = c.buf >= 0 ? buffers[c.buf].data.data() : nullptr;
    int32_t out;
    switch (c.format) {
    case 0: out = (int8_t)d[c.pos] << 8; break;
    case 1: out = (int16_t)(d[c.pos] | (d[c.pos + 1] << 8)); break;
    case 2: out = c.adpcm; break;
    default: out = i < 14 ? (c.dutyPos < 7 - c.duty ? -0x7FFF : 0x7FFF) : ((c.noise & BIT(15)) ? -0x7FFF : 0x7FFF); break;
    }

    // Advance by one output sample; the hardware clock is 512 timer steps long
    int period = std::max<int>(16, c.timer);
    for (c.count += 512; c.count >= period && c.on; c.count -= period) {
        if (c.format == 3) {
            c.dutyPos = (c.dutyPos + 1) & 7;
            c.noise &= 0x7FFF;
            c.noise = (c.noise & 1) ? BIT(15) | ((c.noise >> 1) ^ 0x6000) : c.noise >> 1;
            continue;
        }
        if (c.format == 2) {
            if (c.pos == c.loopPos && !c.toggle) { c.adpcmLoop = c.adpcm; c.indexLoop = c.index; }
            int n = c.toggle ? d[c.pos] >> 4 : d[c.pos] & 0xF, s = table[c.index];
            int diff = s / 8 + (n & 1 ? s / 4 : 0) + (n & 2 ? s / 2 : 0) + (n & 4 ? s : 0);
            c.adpcm = clampTo(c.adpcm + (n & 8 ? -diff : diff), -0x7FFF, 0x7FFF);
            c.index = clampTo(c.index + steps[n & 7], 0, 88);
            if (!(c.toggle = !c.toggle)) c.pos++;
        }
        else c.pos += 1 + c.format;

        if (c.pos + (c.format == 1) >= c.end) {
            if (!c.loop || c.loopPos >= c.end) { c.on = false; break; }
            c.pos = c.loopPos;
            if (c.format == 2) { c.adpcm = c.adpcmLoop; c.index = c.indexLoop; c.toggle = false; }
        }
    }
    return out;
}

void SeqPlayer::step(int32_t *left, int32_t *right) {
    // The driver updates every 2728 timer ticks of 64 cycles; a sample lasts 1024 cycles
    tickTimer -= 1024;
    if (tickTimer <= 0) {
        tickTimer += 2728 * 64;
        tick();
    }

    int64_t l = 0, r = 0;
    for (int i = 0; i < 16; i++) {
        Channel &c = channels[i];
        if (!c.on) continue;
        int64_t data = sample(c, i);
        if (c.raw && !(rawFast & BIT(i))) continue; // Played by the real SPU

        int pan = masterPan >= 0 ? masterPan & 0x7F : c.pan, vol = c.vol;
        if (surround && i != 1 && i != 3 && !c.raw) {
            if (pan < 24) vol = (int64_t)vol * (surround * (pan + 40) + ((0x7FFF - surround) << 6)) >> 21;
            else if (pan > 104) vol = (int64_t)vol * (-surround * (pan - 40) + ((surround + 0x7FFF) << 6)) >> 21;
        }
        vol = clampTo(vol, 0, 127);
        data = (data << (4 - (c.div == 3 ? 4 : c.div))) * (vol == 127 ? 128 : vol);
        if (pan == 127) pan = 128;
        l += (data * (128 - pan) / 128) >> 3;
        r += (data * pan / 128) >> 3;
    }
    if (!left) return;
    int master = core->spu.readMainSoundCnt() & 0x7F;
    if (master == 127) master = 128;
    *left = (l * master / 128) >> 8;
    *right = (r * master / 128) >> 8;
}
