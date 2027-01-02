#pragma once
// LZO1X as the format has it, to check a title's own decoder against
// (dispatch_trace.cpp): a decoder that refuses a stream that is malformed or
// would leave its room, and a stream that takes a decoder through every
// instruction byte in each of the three places one can stand.
//
// A stream is instructions. What an instruction's first byte means depends on
// what came before it, which is the decoder's state:
//
//   1  an instruction's start (the stream's start, or after a match with no
//      literals behind it)
//   2  after a run of literals
//   0  after a match and the one to three literals behind it
//
//   byte       state 1                 state 2                  state 0
//   0..15      a run of byte + 3       3 bytes from 2049 back   2 bytes from
//              literals (0: longer)    or further               near
//   16..31     a match from 16384 back or further; no distance at all is the end
//   32..63     a match from up to 16384 back
//   64..255    a match of 3 to 8 bytes from up to 2048 back
//
// A length of 0 in the byte is continued: each zero byte that follows is 255
// more, and the byte after them is added. The low two bits of a match's last
// distance byte (of the instruction byte itself for the short ones) count the
// literals that follow it. A stream that starts with a byte over 17 starts
// with that many less 17 literals. Black Ops III's decoder (the Xbox 360
// build's, T_LZO1X_Decompress) dispatches on byte + 256 * state through one
// table of 768 cases, which is why the states are numbered so.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lzo1x
{
    inline constexpr size_t kStates = 3;

    // The stream's bytes, decoded into [out, out + room). False when the
    // stream is malformed, ends early, has bytes behind its end mark, reaches
    // back before the output's start or would write past the room. `taken`,
    // when given, is 768 bytes: one is set for each (state, instruction byte)
    // the stream has, at byte + 256 * state.
    inline bool Decode(const uint8_t* in, size_t size, uint8_t* out, size_t room, size_t& written,
                       uint8_t* taken = nullptr)
    {
        size_t ip = 0, op = 0;
        const auto literals = [&](size_t count) {
            if (size - ip < count || room - op < count) return false;
            std::memcpy(out + op, in + ip, count);
            ip += count;
            op += count;
            return true;
        };
        // Byte by byte: a match may run into what it writes (a distance of 1
        // repeats the last byte).
        const auto match = [&](size_t distance, size_t count) {
            if (distance > op || room - op < count) return false;
            for (size_t i = 0; i < count; ++i, ++op) out[op] = out[op - distance];
            return true;
        };
        const auto longer = [&](size_t& length, size_t most) {
            while (ip < size && in[ip] == 0) { length += 255; ++ip; }
            if (ip >= size) return false;
            length += most + in[ip++];
            return true;
        };

        written = 0;
        unsigned state = 1;
        if (size && in[0] > 17) {
            const size_t count = size_t(in[ip++]) - 17;
            if (!literals(count)) return false;
            state = count < 4 ? 0 : 2;
        }
        for (;;) {
            if (ip >= size) return false;
            const size_t byte = in[ip++];
            if (taken) taken[byte + 256 * state] = 1;
            size_t behind;      // the literals after this match
            if (byte < 16) {
                if (state == 1) {
                    size_t count = byte;
                    if (count == 0 && !longer(count, 15)) return false;
                    if (!literals(count + 3)) return false;
                    state = 2;
                    continue;
                }
                if (ip >= size) return false;
                const size_t distance = (byte >> 2) + (size_t(in[ip++]) << 2);
                behind = byte & 3;
                if (!(state == 2 ? match(distance + 0x801, 3) : match(distance + 1, 2))) return false;
            } else if (byte >= 64) {
                if (ip >= size) return false;
                const size_t distance = 1 + ((byte >> 2) & 7) + (size_t(in[ip++]) << 3);
                behind = byte & 3;
                if (!match(distance, (byte >> 5) + 1)) return false;
            } else {
                const size_t most = byte >= 32 ? 31 : 7;
                size_t count = byte & most;
                if (count == 0 && !longer(count, most)) return false;
                if (size - ip < 2) return false;
                size_t distance = (in[ip] >> 2) + (size_t(in[ip + 1]) << 6);
                behind = in[ip] & 3;
                ip += 2;
                if (byte >= 32) {
                    distance += 1;
                } else {
                    distance += (byte & 8) << 11;
                    if (distance == 0) {            // the end mark
                        written = op;
                        return ip == size;
                    }
                    distance += 0x4000;
                }
                if (!match(distance, count + 2)) return false;
            }
            if (behind && !literals(behind)) return false;
            state = behind ? 0 : 1;
        }
    }

    // A stream that has every byte value as an instruction in each of the
    // three states (768 of them, with the instructions that lead from one
    // state to the next between them), and what it decodes to. It starts with
    // literals and a long match, so that the matches from 32768 back have
    // something to copy: the first instruction a decoder dispatches on is 32.
    inline std::vector<uint8_t> EveryInstruction(std::vector<uint8_t>& decoded)
    {
        std::vector<uint8_t> stream;
        decoded.clear();
        uint32_t seed = 0x2F0C0DE5u;
        unsigned state = 1;
        const auto literals = [&](size_t count) {
            for (size_t i = 0; i < count; ++i) {
                seed = seed * 1664525u + 1013904223u;
                stream.push_back(uint8_t(seed >> 24));
                decoded.push_back(uint8_t(seed >> 24));
            }
        };
        const auto copy = [&](size_t distance, size_t count) {
            for (size_t i = 0; i < count; ++i) decoded.push_back(decoded[decoded.size() - distance]);
        };
        const auto after = [&](size_t behind) {
            literals(behind);
            state = behind ? 0 : 1;
        };
        // One instruction whose first byte is `byte`, as the state reads it.
        const auto instruction = [&](unsigned byte) {
            stream.push_back(uint8_t(byte));
            if (byte < 16) {
                if (state == 1) {
                    size_t count = byte;
                    if (count == 0) {               // one zero byte, then 1: 15 + 255 + 1
                        stream.push_back(0);
                        stream.push_back(1);
                        count = 271;
                    }
                    literals(count + 3);
                    state = 2;
                    return;
                }
                const unsigned far = state == 2 ? 5 : 3;
                stream.push_back(uint8_t(far));
                const size_t distance = (byte >> 2) + (size_t(far) << 2);
                if (state == 2) copy(distance + 0x801, 3);
                else copy(distance + 1, 2);
                after(byte & 3);
            } else if (byte >= 64) {
                const unsigned far = byte & 31;
                stream.push_back(uint8_t(far));
                copy(1 + ((byte >> 2) & 7) + (size_t(far) << 3), (byte >> 5) + 1);
                after(byte & 3);
            } else {
                const size_t most = byte >= 32 ? 31 : 7;
                size_t count = byte & most;
                if (count == 0) {
                    stream.push_back(0);
                    stream.push_back(1);
                    count = most + 256;
                }
                const size_t distance = byte >= 32 ? 300 + byte : 5 + byte;
                const size_t behind = byte & 3;
                stream.push_back(uint8_t(((distance & 63) << 2) | behind));
                stream.push_back(uint8_t(distance >> 6));
                copy(byte >= 32 ? distance + 1 : distance + ((byte & 8) << 11) + 0x4000, count + 2);
                after(behind);
            }
        };
        // The shortest way into a state: a match with nothing behind it, the
        // same and a run of four literals, or a match with one behind it.
        const auto reach = [&](unsigned wanted) {
            if (state == wanted) return;
            if (wanted == 0) {
                instruction(0x41);
            } else {
                if (state != 1) instruction(0x40);
                if (wanted == 2) instruction(1);
            }
        };

        // 238 literals, then 33,638 bytes repeating them: 31 + 131 * 255 + 200 + 2.
        stream.push_back(17 + 238);
        literals(238);
        state = 2;
        stream.push_back(32);
        stream.insert(stream.end(), 131, uint8_t(0));
        stream.push_back(200);
        stream.push_back(uint8_t((236 & 63) << 2));
        stream.push_back(236 >> 6);
        copy(237, 33638);
        state = 1;

        for (unsigned wanted : { 1u, 2u, 0u }) {
            for (unsigned byte = 0; byte < 256; ++byte) {
                reach(wanted);
                instruction(byte);
            }
        }
        stream.push_back(17);
        stream.push_back(0);
        stream.push_back(0);
        return stream;
    }
}
