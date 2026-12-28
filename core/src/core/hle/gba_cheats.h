/*
    GBA cheat codes: CodeBreaker, GameShark / Action Replay v1-2, Action Replay v3
    and plain "address:value" lines. Part of the DS Speed Player changes to NooDS (GPLv3).
*/

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class Core;

class GbaCheats {
public:
    GbaCheats(Core *core): core(core) {}

    void clear();
    int add(const std::vector<std::string> &lines, bool enabled);
    void apply();

private:
    enum OpType { SET, SET_POINTER, OR, AND, ADD, DATA, IF_EQ, IF_NE, IF_LT, IF_GT, IF_ULT, IF_UGT, IF_AND, IF_KEYS, JUMP };

    // One step of a cheat. For conditions and jumps, target is the step to go to (when the condition is false).
    struct Op {
        OpType type;
        uint8_t width;
        uint32_t address, value;
        uint32_t count = 1, addressStep = 0, valueStep = 0;
        uint32_t target = 0;
        std::vector<uint8_t> data;
    };

    // A line of a code, and the number of the line of text it came from
    struct Line { uint32_t a, b; int digits, number; };

    // Codes can be encrypted with keys that an earlier (master) code sets
    struct Keys {
        uint32_t v1[4], v3[4];
        bool cb = false;
        uint32_t cbMaster = 0, cbSeeds[4] = {};
        uint8_t cbTable[0x30] = {};
    };

    struct Parsed {
        std::vector<Op> ops;
        Keys keys;
        int error = 0, score = 0;
    };

    enum Format { RAW, CODEBREAKER, CODEBREAKER_KEYED, V1, V1_PLAIN, V3, V3_PLAIN };

    Core *core;
    Keys keys;
    std::vector<std::vector<Op>> cheats;
    std::map<uint32_t, uint8_t> original; // Bytes of the ROM that were changed

    Parsed parse(const std::vector<Line> &lines, Format format);
    static bool parseCodeBreaker(Parsed &out, const std::vector<Line> &lines, size_t &i);
    static bool parseV1(Parsed &out, const std::vector<Line> &lines, size_t &i, bool encrypted);
    static bool parseV3(Parsed &out, const std::vector<Line> &lines, size_t &i, bool encrypted, int &block, int &other);

    uint32_t read(uint32_t address, int width);
    void write(uint32_t address, int width, uint32_t value);
};
