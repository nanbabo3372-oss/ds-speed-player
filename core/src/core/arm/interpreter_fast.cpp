/*
    Fast paths for the interpreter. The most common opcodes are handled in a single loop that keeps the
    program counter, flags, and cycle count in local variables. Anything else, including memory accesses
    that aren't directly mapped, goes through the regular functions with identical results and timing.
    GPLv3, like the rest of NooDS.
*/
#include "../core.h"

#ifdef LOCKSTEP
bool slowOnly = false;
#endif

#define SET_NZ(res) (psr = (psr & ~0xC0000000) | ((res) & BIT(31)) | (((res) == 0) << 30))
#define SET_ADD(a, b, res) (psr = (psr & ~0xF0000000) | ((res) & BIT(31)) | (((res) == 0) << 30) | \
    (((a) > (res)) << 29) | ((~((b) ^ (a)) & ((res) ^ (b)) & BIT(31)) >> 3))
#define SET_SUB(a, b, res) (psr = (psr & ~0xF0000000) | ((res) & BIT(31)) | (((res) == 0) << 30) | \
    (((a) >= (res)) << 29) | ((((b) ^ (a)) & ~((res) ^ (b)) & BIT(31)) >> 3))
#define SET_C(c) (psr = (psr & ~BIT(29)) | ((uint32_t)(c) << 29))

// Finish an instruction, using CPU cycles
#define DONE(n) { cycles += (n) << shift; continue; }

// Get a pointer to mapped memory, or use the regular function if there isn't one
#define MAP_READ(T, addr) uint8_t *data = readMap[(addr) >> 12]; if (!data) goto regular; \
    data += (addr) & (0x1000 - sizeof(T))
#define MAP_WRITE(T, addr) uint8_t *data = writeMap[(addr) >> 12]; if (!data) goto regular; \
    data += (addr) & (0x1000 - sizeof(T))

template void Interpreter::runBurst<false, 0>(uint32_t end);
template void Interpreter::runBurst<true, 0>(uint32_t end);
template void Interpreter::runBurst<true, 1>(uint32_t end);
template <bool _arm7, int shift> void Interpreter::runBurst(uint32_t end) {
    // Run at least one opcode, then keep going until the given cycle or the next scheduled task
    Core &core = *this->core;
    uint8_t **const readMap = _arm7 ? core.memory.readMap7 : core.memory.readMap9A;
    uint8_t **const writeMap = _arm7 ? core.memory.writeMap7 : core.memory.writeMap9A;
    uint32_t *const r = registers.r;
    uint32_t cycles = core.globalCycles;
    uint32_t limit = std::min(core.nextCycles, end);
    uint32_t psr = cpsr, pc = r[15], opcode;
    bool mapped = pcData;
    uintptr_t code = (uintptr_t)pcData - pc;

// Move to a new address in the current instruction set
#define JUMP(address, size) { \
        uint32_t target = ((address) & -(size)) + (size); \
        if ((target ^ pc) >> 12) { \
            uint8_t *data = readMap[target >> 12]; \
            mapped = data; \
            code = (uintptr_t)data + (target & 0xFFF) - target; \
        } \
        pc = target; \
    }

    do {
#ifdef LOCKSTEP
        // Allow tests to compare against the regular functions
        if (slowOnly) goto slow;
#endif

        if (psr & BIT(5)) { // THUMB mode
            if (!((pc + 2) & 0xFFC) || !mapped) goto slow;
            opcode = *(uint16_t*)(code + pc - 2 + 0);
            pc += 2;

            #define RD r[opcode & 0x7]
            #define RS r[(opcode >> 3) & 0x7]
            #define RN r[(opcode >> 6) & 0x7]
            #define R8 r[(opcode >> 8) & 0x7]
            #define IMM5 ((opcode >> 6) & 0x1F)
            #define IMM8 (opcode & 0xFF)

            switch (opcode >> 8) {
            case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: { // LSL Rd,Rs,#i
                uint32_t a = RS, b = IMM5, res = a << b;
                RD = res;
                SET_NZ(res);
                if (b) SET_C((a >> (32 - b)) & 1);
                DONE(1)
            }
            case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: { // LSR Rd,Rs,#i
                uint32_t a = RS, b = IMM5, res = b ? (a >> b) : 0;
                RD = res;
                SET_NZ(res);
                SET_C((a >> ((b - 1) & 31)) & 1);
                DONE(1)
            }
            case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: { // ASR Rd,Rs,#i
                uint32_t a = RS, b = IMM5, res = (int32_t)a >> (b ? b : 31);
                RD = res;
                SET_NZ(res);
                SET_C((a >> ((b - 1) & 31)) & 1);
                DONE(1)
            }
            case 0x18: case 0x19: { uint32_t a = RS, b = RN, res = a + b; RD = res; SET_ADD(a, b, res); DONE(1) } // ADD Rd,Rs,Rn
            case 0x1A: case 0x1B: { uint32_t a = RS, b = RN, res = a - b; RD = res; SET_SUB(a, b, res); DONE(1) } // SUB Rd,Rs,Rn
            case 0x1C: case 0x1D: { uint32_t a = RS, b = (opcode >> 6) & 7, res = a + b; RD = res; SET_ADD(a, b, res); DONE(1) } // ADD Rd,Rs,#i
            case 0x1E: case 0x1F: { uint32_t a = RS, b = (opcode >> 6) & 7, res = a - b; RD = res; SET_SUB(a, b, res); DONE(1) } // SUB Rd,Rs,#i
            case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: // MOV Rd,#i
                R8 = IMM8;
                SET_NZ(IMM8);
                DONE(1)
            case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: // CMP Rd,#i
                { uint32_t a = R8, b = IMM8, res = a - b; SET_SUB(a, b, res); DONE(1) }
            case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: // ADD Rd,#i
                { uint32_t a = R8, b = IMM8, res = a + b; R8 = res; SET_ADD(a, b, res); DONE(1) }
            case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F: // SUB Rd,#i
                { uint32_t a = R8, b = IMM8, res = a - b; R8 = res; SET_SUB(a, b, res); DONE(1) }

            case 0x40: case 0x41: case 0x42: case 0x43: { // Register operations
                uint32_t a = RD, b = RS, res;
                switch ((opcode >> 6) & 0xF) {
                    case 0x0: res = a & b; break; // AND
                    case 0x1: res = a ^ b; break; // EOR
                    case 0x2: // LSL
                        b &= 0xFF;
                        res = (b < 32) ? (a << b) : 0;
                        if (b) SET_C(b <= 32 && ((a >> ((32 - b) & 31)) & 1));
                        break;
                    case 0x3: // LSR
                        b &= 0xFF;
                        res = (b < 32) ? (a >> b) : 0;
                        if (b) SET_C(b <= 32 && ((a >> (b - 1)) & 1));
                        break;
                    case 0x4: // ASR
                        b &= 0xFF;
                        res = (int32_t)a >> std::min(b, 31U);
                        if (b) SET_C((a >> std::min(b - 1, 31U)) & 1);
                        break;
                    case 0x8: res = a & b; SET_NZ(res); DONE(1) // TST
                    case 0x9: res = -b; RD = res; SET_SUB(0U, b, res); goto neg; // NEG
                    case 0xA: res = a - b; SET_SUB(a, b, res); DONE(1) // CMP
                    case 0xB: res = a + b; SET_ADD(a, b, res); DONE(1) // CMN
                    case 0xC: res = a | b; break; // ORR
                    case 0xD: // MUL
                        if (_arm7) goto regular;
                        res = a * b;
                        RD = res;
                        SET_NZ(res);
                        DONE(4)
                    case 0xE: res = a & ~b; break; // BIC
                    case 0xF: res = ~b; break; // MVN
                    default: goto regular;
                }
                RD = res;
                SET_NZ(res);
                DONE(1)
            neg:
                // Match the regular function, which doesn't set the overflow flag
                psr &= ~BIT(28);
                DONE(1)
            }

            case 0x44: case 0x46: { // ADD/MOV Rd,Rs
                uint32_t d = ((opcode >> 4) & 0x8) | (opcode & 0x7);
                r[15] = pc;
                uint32_t value = r[(opcode >> 3) & 0xF];
                if (!(opcode & BIT(9))) value += r[d];
                if (d != 15) {
                    r[d] = value;
                    DONE(1)
                }
                JUMP(value, 2)
                DONE(3)
            }
            case 0x45: { // CMP Rd,Rs
                r[15] = pc;
                uint32_t a = r[((opcode >> 4) & 0x8) | (opcode & 0x7)], b = r[(opcode >> 3) & 0xF], res = a - b;
                SET_SUB(a, b, res);
                DONE(1)
            }
            case 0x47: { // BX/BLX Rs
                if (_arm7 && (opcode & BIT(7))) goto regular;
                r[15] = pc;
                uint32_t dst = r[(opcode >> 3) & 0xF];
                if (opcode & BIT(7)) r[14] = pc - 1;
                if (dst & BIT(0)) {
                    JUMP(dst, 2)
                    DONE(3)
                }
                psr &= ~BIT(5);
                JUMP(dst, 4)
                DONE(3)
            }

            #define LOAD(T, S, addr) { uint32_t address = addr; if (address & (sizeof(T) - 1)) goto regular; \
                MAP_READ(T, address); dstReg = (S)*(T*)data; DONE(_arm7 ? 3 : 1) }
            #define STORE(T, addr) { uint32_t address = addr; MAP_WRITE(T, address); *(T*)data = dstReg; DONE(_arm7 + 1) }

            #define dstReg R8
            case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: // LDR Rd,[PC,#i]
                LOAD(uint32_t, uint32_t, (pc & ~3) + (IMM8 << 2))
            case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: // STR Rd,[SP,#i]
                STORE(uint32_t, r[13] + (IMM8 << 2))
            case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F: // LDR Rd,[SP,#i]
                LOAD(uint32_t, uint32_t, r[13] + (IMM8 << 2))
            #undef dstReg

            #define dstReg RD
            case 0x50: case 0x51: STORE(uint32_t, RS + RN)
            case 0x52: case 0x53: STORE(uint16_t, RS + RN)
            case 0x54: case 0x55: STORE(uint8_t, RS + RN)
            case 0x56: case 0x57: LOAD(uint8_t, int8_t, RS + RN)
            case 0x58: case 0x59: LOAD(uint32_t, uint32_t, RS + RN)
            case 0x5A: case 0x5B: LOAD(uint16_t, uint16_t, RS + RN)
            case 0x5C: case 0x5D: LOAD(uint8_t, uint8_t, RS + RN)
            case 0x5E: case 0x5F: LOAD(uint16_t, int16_t, RS + RN)
            case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
                STORE(uint32_t, RS + (IMM5 << 2))
            case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x6F:
                LOAD(uint32_t, uint32_t, RS + (IMM5 << 2))
            case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
                STORE(uint8_t, RS + IMM5)
            case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
                LOAD(uint8_t, uint8_t, RS + IMM5)
            case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
                STORE(uint16_t, RS + (IMM5 << 1))
            case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F:
                LOAD(uint16_t, uint16_t, RS + (IMM5 << 1))
            #undef dstReg

            case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xA6: case 0xA7: // ADD Rd,PC,#i
                R8 = (pc & ~3) + (IMM8 << 2);
                DONE(1)
            case 0xA8: case 0xA9: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: // ADD Rd,SP,#i
                R8 = r[13] + (IMM8 << 2);
                DONE(1)
            case 0xB0: // ADD SP,#i
                r[13] += ((opcode & BIT(7)) ? -(opcode & 0x7F) : (opcode & 0x7F)) << 2;
                DONE(1)

            case 0xB4: case 0xB5: { // PUSH <Rlist>(,LR)
                uint32_t m = bitCount[IMM8] + ((opcode >> 8) & 1), address = r[13] - (m << 2);
                if ((address & 0xFFF) + (m << 2) > 0x1000) goto regular;
                MAP_WRITE(uint32_t, address);
                r[13] = address;
                uint32_t *out = (uint32_t*)data;
                for (uint32_t list = IMM8; list; list &= list - 1)
                    *out++ = r[__builtin_ctz(list)];
                if (opcode & BIT(8)) *out = r[14];
                DONE(m + (_arm7 || m < 2))
            }
            case 0xBC: case 0xBD: { // POP <Rlist>(,PC)
                uint32_t m = bitCount[IMM8] + ((opcode >> 8) & 1), address = r[13];
                if ((address & 0xFFF) + (m << 2) > 0x1000) goto regular;
                MAP_READ(uint32_t, address);
                r[13] = address + (m << 2);
                uint32_t *in = (uint32_t*)data;
                for (uint32_t list = IMM8; list; list &= list - 1)
                    r[__builtin_ctz(list)] = *in++;
                if (!(opcode & BIT(8))) DONE(m + (_arm7 ? 2 : (m < 2)))
                uint32_t dst = *in;
                if (_arm7 || (dst & BIT(0))) {
                    JUMP(dst, 2)
                    DONE(m + 4)
                }
                psr &= ~BIT(5);
                JUMP(dst, 4)
                DONE(m + 4)
            }

            #define BRANCH(cond) if (cond) { JUMP(pc + ((int8_t)opcode << 1), 2) DONE(3) } DONE(1)
            case 0xD0: BRANCH(psr & BIT(30)) // BEQ
            case 0xD1: BRANCH(!(psr & BIT(30))) // BNE
            case 0xD2: BRANCH(psr & BIT(29)) // BCS
            case 0xD3: BRANCH(!(psr & BIT(29))) // BCC
            case 0xD4: BRANCH(psr & BIT(31)) // BMI
            case 0xD5: BRANCH(!(psr & BIT(31))) // BPL
            case 0xD6: BRANCH(psr & BIT(28)) // BVS
            case 0xD7: BRANCH(!(psr & BIT(28))) // BVC
            case 0xD8: BRANCH((psr & 0x60000000) == 0x20000000) // BHI
            case 0xD9: BRANCH((psr & 0x60000000) != 0x20000000) // BLS
            case 0xDA: BRANCH(!((psr ^ (psr << 3)) & BIT(31))) // BGE
            case 0xDB: BRANCH((psr ^ (psr << 3)) & BIT(31)) // BLT
            case 0xDC: BRANCH(!(((psr ^ (psr << 3)) | (psr << 1)) & BIT(31))) // BGT
            case 0xDD: BRANCH(((psr ^ (psr << 3)) | (psr << 1)) & BIT(31)) // BLE

            case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: case 0xE7: // B label
                JUMP(pc + ((int32_t)(int16_t)(opcode << 5) >> 4), 2)
                DONE(3)
            case 0xF0: case 0xF1: case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6: case 0xF7: // BL/BLX label
                r[14] = pc + (((int32_t)(int16_t)(opcode << 5) >> 4) << 11);
                DONE(1)
            case 0xF8: case 0xF9: case 0xFA: case 0xFB: case 0xFC: case 0xFD: case 0xFE: case 0xFF: { // BL label
                uint32_t dst = r[14] + ((opcode & 0x7FF) << 1);
                r[14] = pc - 1;
                JUMP(dst, 2)
                DONE(3)
            }
            case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: case 0xEE: case 0xEF: { // BLX label
                if (_arm7) goto regular;
                uint32_t dst = r[14] + ((opcode & 0x7FF) << 1);
                r[14] = pc - 1;
                psr &= ~BIT(5);
                JUMP(dst, 4)
                DONE(3)
            }
            default: goto regular;
            }
        }
        else { // ARM mode
            if (!((pc + 4) & 0xFF8) || !mapped) goto slow;
            opcode = *(uint32_t*)(code + pc - 4 + 0);
            pc += 4;

            // Check the condition, skipping the lookup for opcodes that always run
            if ((opcode >> 28) != 0xE) {
                uint8_t result = condition[((opcode >> 24) & 0xF0) | (psr >> 28)];
                if (result == 0) DONE(1)
                if (result == 2) goto regular;
            }
            r[15] = pc;
            uint32_t rd = (opcode >> 12) & 0xF, rn = (opcode >> 16) & 0xF;

            switch ((opcode >> 25) & 0x7) {
            case 0: // Register operations
                if (opcode & BIT(4)) {
                    // Half-word and signed transfers with a plain offset
                    if ((opcode & 0x1200090) != 0x1000090 || !(opcode & 0x60) || rd == 15) goto regular;
                    uint32_t offset = (opcode & BIT(22)) ? (((opcode >> 4) & 0xF0) | (opcode & 0xF)) : r[opcode & 0xF];
                    uint32_t address = (opcode & BIT(23)) ? (r[rn] + offset) : (r[rn] - offset);
                    if (opcode & BIT(20)) {
                        if ((opcode & 0x60) == 0x40) { // LDRSB
                            MAP_READ(uint8_t, address);
                            r[rd] = (int8_t)*data;
                            DONE(_arm7 ? 3 : 1)
                        }
                        if (address & 1) goto regular;
                        MAP_READ(uint16_t, address);
                        r[rd] = (opcode & BIT(6)) ? (int16_t)*(uint16_t*)data : *(uint16_t*)data;
                        DONE(_arm7 ? 3 : 1)
                    }
                    if ((opcode & 0x60) != 0x20) goto regular;
                    MAP_WRITE(uint16_t, address);
                    *(uint16_t*)data = r[rd];
                    DONE(_arm7 + 1)
                }
            case 1: { // Immediate operations
                if (rd == 15) goto regular;
                uint32_t op = (opcode >> 21) & 0xF, a = r[rn], b, res;
                bool set = opcode & BIT(20), carry = (psr >> 29) & 1;
                if (!set && (op & 0xC) == 0x8) goto regular;
                if (set && op >= 5 && op <= 7) goto regular;

                // Get the second operand and shifter carry
                if (opcode & BIT(25)) {
                    uint32_t value = opcode & 0xFF, amount = (opcode >> 7) & 0x1E;
                    b = (value >> amount) | (value << ((32 - amount) & 31));
                    if (amount) carry = b >> 31;
                }
                else {
                    uint32_t value = r[opcode & 0xF], amount = (opcode >> 7) & 0x1F;
                    switch ((opcode >> 5) & 0x3) {
                        case 0: b = value << amount; if (amount) carry = (value >> (32 - amount)) & 1; break;
                        case 1: b = amount ? (value >> amount) : 0; carry = (value >> ((amount - 1) & 31)) & 1; break;
                        case 2: b = (int32_t)value >> (amount ? amount : 31); carry = (value >> ((amount - 1) & 31)) & 1; break;
                        default:
                            if (amount) {
                                b = (value >> amount) | (value << (32 - amount));
                                carry = (value >> (amount - 1)) & 1;
                            }
                            else {
                                b = (value >> 1) | ((uint32_t)carry << 31);
                                carry = value & 1;
                            }
                            break;
                    }
                }

                switch (op) {
                    case 0x0: res = a & b; break; // AND
                    case 0x1: res = a ^ b; break; // EOR
                    case 0x2: r[rd] = res = a - b; if (set) SET_SUB(a, b, res); DONE(1) // SUB
                    case 0x3: r[rd] = res = b - a; if (set) SET_SUB(b, a, res); DONE(1) // RSB
                    case 0x4: r[rd] = res = a + b; if (set) SET_ADD(a, b, res); DONE(1) // ADD
                    case 0x5: r[rd] = a + b + ((psr >> 29) & 1); DONE(1) // ADC
                    case 0x6: r[rd] = a - b - 1 + ((psr >> 29) & 1); DONE(1) // SBC
                    case 0x7: r[rd] = b - a - 1 + ((psr >> 29) & 1); DONE(1) // RSC
                    case 0x8: res = a & b; SET_NZ(res); SET_C(carry); DONE(1) // TST
                    case 0x9: res = a ^ b; SET_NZ(res); SET_C(carry); DONE(1) // TEQ
                    case 0xA: res = a - b; SET_SUB(a, b, res); DONE(1) // CMP
                    case 0xB: res = a + b; SET_ADD(a, b, res); DONE(1) // CMN
                    case 0xC: res = a | b; break; // ORR
                    case 0xD: res = b; break; // MOV
                    case 0xE: res = a & ~b; break; // BIC
                    default: res = ~b; break; // MVN
                }
                r[rd] = res;
                if (set) {
                    SET_NZ(res);
                    SET_C(carry);
                }
                DONE(1)
            }

            case 3: // Register offset transfers
                if (opcode & BIT(4)) goto regular;
            case 2: { // Immediate offset transfers
                bool pre = opcode & BIT(24), back = opcode & BIT(21);
                if (rd == 15 || (!pre && back) || ((back || !pre) && (rn == rd || rn == 15))) goto regular;
                uint32_t offset;
                if (opcode & BIT(25)) {
                    uint32_t value = r[opcode & 0xF], amount = (opcode >> 7) & 0x1F;
                    switch ((opcode >> 5) & 0x3) {
                        case 0: offset = value << amount; break;
                        case 1: offset = amount ? (value >> amount) : 0; break;
                        case 2: offset = (int32_t)value >> (amount ? amount : 31); break;
                        default: goto regular;
                    }
                }
                else {
                    offset = opcode & 0xFFF;
                }
                uint32_t base = r[rn], moved = (opcode & BIT(23)) ? (base + offset) : (base - offset);
                uint32_t address = pre ? moved : base;
                switch ((opcode >> 20) & 0x5) {
                    case 0x0: { MAP_WRITE(uint32_t, address); *(uint32_t*)data = r[rd]; break; } // STR
                    case 0x4: { MAP_WRITE(uint8_t, address); *data = r[rd]; break; } // STRB
                    case 0x1: { // LDR
                        if (address & 3) goto regular;
                        MAP_READ(uint32_t, address);
                        r[rd] = *(uint32_t*)data;
                        break;
                    }
                    default: { MAP_READ(uint8_t, address); r[rd] = *data; break; } // LDRB
                }
                if (back || !pre) r[rn] = moved;
                DONE((opcode & BIT(20)) ? (_arm7 ? 3 : 1) : (_arm7 + 1))
            }

            case 4: { // Block transfers
                uint32_t list = opcode & 0xFFFF, m = __builtin_popcount(list);
                bool back = opcode & BIT(21);
                if (!list || (opcode & BIT(22)) || (list & BIT(15)) || rn == 15 || (list & BIT(rn))) goto regular;

                // Find the lowest address
                bool pre = opcode & BIT(24), up = opcode & BIT(23);
                uint32_t base = r[rn], size = m << 2;
                uint32_t address = up ? (base + (pre ? 4 : 0)) : (base - size + (pre ? 0 : 4));
                if ((address & 3) || (address & 0xFFF) + size > 0x1000) goto regular;
                if (opcode & BIT(20)) { // LDM
                    MAP_READ(uint32_t, address);
                    uint32_t *in = (uint32_t*)data;
                    for (; list; list &= list - 1)
                        r[__builtin_ctz(list)] = *in++;
                    if (back) r[rn] = up ? (base + size) : (base - size);
                    DONE(m + (_arm7 ? 2 : (m < 2)))
                }
                MAP_WRITE(uint32_t, address); // STM
                uint32_t *out = (uint32_t*)data;
                for (; list; list &= list - 1)
                    *out++ = r[__builtin_ctz(list)];
                if (back) r[rn] = up ? (base + size) : (base - size);
                DONE(m + (_arm7 || m < 2))
            }

            case 5: { // B/BL label
                uint32_t dst = pc + ((int32_t)(opcode << 8) >> 6);
                if (opcode & BIT(24)) r[14] = pc - 4;
                JUMP(dst, 4)
                DONE(3)
            }
            default: goto regular;
            }
        }

    regular:
        // Run the current opcode with its regular function
        core.globalCycles = cycles;
        cpsr = psr;
        r[15] = pc;
        pcData = mapped ? (uint8_t*)(code + pc) : nullptr;
        if (psr & BIT(5))
            cycles += thumbInstrs[(opcode >> 6) & 0x3FF](this, opcode) << shift;
        else if ((opcode >> 28) == 0xF)
            cycles += handleReserved(opcode) << shift;
        else
            cycles += armInstrs[((opcode >> 16) & 0xFF0) | ((opcode >> 4) & 0xF)](this, opcode) << shift;
        goto reload;

    slow:
        // Run the next opcode without assuming anything
        core.globalCycles = cycles;
        cpsr = psr;
        r[15] = pc;
        pcData = mapped ? (uint8_t*)(code + pc) : nullptr;
        cycles += runOpcode() << shift;

    reload:
        // Update local values, since anything could have changed
        limit = std::min(core.nextCycles, end);
        psr = cpsr;
        pc = r[15];
        mapped = pcData;
        code = (uintptr_t)pcData - pc;
    } while (cycles < limit);

    // Write the local values back
    core.globalCycles = cycles;
    cpsr = psr;
    r[15] = pc;
    pcData = mapped ? (uint8_t*)(code + pc) : nullptr;
}
