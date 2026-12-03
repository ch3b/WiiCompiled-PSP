#pragma once

#include "item-sound-bank.h"

#include <array>

namespace ItemSound {

struct Command {
    unsigned opcode = 0;
    Bytes arguments;
};

inline bool ReadVariable(Bytes sequence, unsigned& pc, unsigned& value)
{
    value = 0;
    for (unsigned i = 0; i < 4 && pc < sequence.size(); ++i) {
        const unsigned byte = sequence[pc++];
        value = value << 7 | (byte & 127);
        if (byte < 128) return true;
    }
    return false;
}

// The supplied item and race UI sequences use note, variable-length wait
// and program commands, track flow, and NW4R parameter prefixes.
inline bool ReadCommand(Bytes sequence, unsigned& pc, Command& result)
{
    if (pc >= sequence.size()) return false;
    const auto opcode = sequence[pc++];
    const unsigned start = pc;
    if (opcode < 0x80 || opcode == 0x80 || opcode == 0x81) {
        if (opcode < 0x80) {
            if (pc >= sequence.size()) return false;
            ++pc;
        }
        unsigned value;
        if (!ReadVariable(sequence, pc, value)) return false;
    } else {
        unsigned width = 0;
        switch (opcode) {
        case 0x88:
        case 0xf0:
            width = 4;
            break;
        case 0x89:
        case 0x8a:
            width = 3;
            break;
        case 0xa0:
            if (pc >= sequence.size()) return false;
            width = sequence[pc] < 0x80 ? 6 : 5;
            break;
        case 0xa1:
        case 0xfe:
            width = 2;
            break;
        case 0xa3:
            width = 4;
            break;
        case 0xa2:
        case 0xfc:
        case 0xfd:
        case 0xff:
            break;
        default:
            if (opcode >= 0xb0 && opcode <= 0xdf) width = 1;
            else if (opcode >= 0xe0 && opcode <= 0xef) width = 2;
            else return false;
            break;
        }
        if (width > sequence.size() - pc) return false;
        pc += width;
    }
    result = {opcode, sequence.subspan(start, pc - start)};
    return true;
}

struct Note {
    unsigned program, key, velocity, duration;
};

class Track {
public:
    void Start(Cue cue)
    {
        *this = {};
        sequence_ = cue.sequence;
        pc_ = cue.pc;
        active_ = !sequence_.empty();
    }

    bool Active() const { return active_; }

    // The sink owns voice state and parameter evaluation. It returns whether
    // to execute a conditional command or accept a parameter instruction.
    template <class Sink>
    bool Tick(Sink& sink)
    {
        // Wii 800964A8 and 8009B3BC: a zero-length note in note-wait
        // mode pauses parsing until the track has no sounding channels.
        if (channelWait_) {
            if (sink.HasSoundingChannel()) return true;
            channelWait_ = false;
        }
        if (wait_ && --wait_) return true;
        for (unsigned steps = 0; active_ && steps < 256; ++steps) {
            Command c;
            if (!ReadCommand(sequence_, pc_, c)) return Fail();
            if (c.opcode == 0xa2) {
                if (!ReadCommand(sequence_, pc_, c)) return Fail();
                if (!sink.Condition()) continue;
            }
            if (c.opcode == 0xa0) {
                const unsigned target = c.arguments[0];
                const unsigned at = target < 0x80 ? 2 : 1;
                const int low = SignedWord(c.arguments.subspan(at, 2));
                const int high = SignedWord(c.arguments.subspan(at + 2, 2));
                const int value = sink.Random(low, high);
                if (target < 0x80) {
                    const auto duration = unsigned(value < 0 ? 0 : value);
                    sink.NoteOn(Note{program_, target, c.arguments[1], duration});
                    if (noteWait_) {
                        WaitForNote(duration);
                        return true;
                    }
                } else if (target == 0x81) {
                    program_ = unsigned(value < 0 ? 0 : value);
                } else {
                    const std::array<uint8_t, 1> argument{uint8_t(value)};
                    if (!sink.Parameter(Command{target, argument})) return Fail();
                }
                continue;
            }
            if (c.opcode < 0x80) {
                unsigned offset = 1, duration = 0;
                if (!ReadVariable(c.arguments, offset, duration)) return Fail();
                sink.NoteOn(Note{program_, c.opcode, c.arguments[0], duration});
                if (noteWait_) {
                    WaitForNote(duration);
                    return true;
                }
                continue;
            }
            unsigned offset = 0;
            switch (c.opcode) {
            case 0x80:
                if (!ReadVariable(c.arguments, offset, wait_)) return Fail();
                if (wait_) return true;
                break;
            case 0x81:
                if (!ReadVariable(c.arguments, offset, program_)) return Fail();
                break;
            case 0x88:
                if (!sink.OpenTrack(c.arguments[0], Address(c.arguments.last(3)))) return Fail();
                break;
            case 0x89:
                pc_ = Address(c.arguments);
                break;
            case 0x8a:
                if (returnCount_ == returns_.size()) return Fail();
                returns_[returnCount_++] = pc_;
                pc_ = Address(c.arguments);
                break;
            case 0xc7:
                noteWait_ = c.arguments[0] != 0;
                break;
            case 0xd4:
                if (loopCount_ == loops_.size()) return Fail();
                loops_[loopCount_++] = {pc_, c.arguments[0]};
                break;
            case 0xfc:
                if (!loopCount_) return Fail();
                if (auto& loop = loops_[loopCount_ - 1]; loop.remaining && --loop.remaining == 0)
                    --loopCount_;
                else
                    pc_ = loop.pc;
                break;
            case 0xfd:
                if (!returnCount_) return Fail();
                pc_ = returns_[--returnCount_];
                break;
            case 0xff:
                active_ = false;
                return true;
            default:
                if (!sink.Parameter(c)) return Fail();
                break;
            }
        }
        return !active_ || Fail();
    }

private:
    static int SignedWord(Bytes source)
    {
        const auto bits = uint16_t(unsigned(source[0]) << 8 | source[1]);
        return std::bit_cast<int16_t>(bits);
    }

    static unsigned Address(Bytes source)
    {
        return unsigned(source[0]) << 16 | unsigned(source[1]) << 8 | source[2];
    }

    void WaitForNote(unsigned duration)
    {
        wait_ = duration;
        channelWait_ = duration == 0;
    }

    bool Fail()
    {
        active_ = false;
        return false;
    }

    struct Loop { unsigned pc, remaining; };
    Bytes sequence_;
    std::array<unsigned, 4> returns_{};
    std::array<Loop, 4> loops_{};
    unsigned pc_ = 0, wait_ = 0, program_ = 0, returnCount_ = 0, loopCount_ = 0;
    bool active_ = false, noteWait_ = true, channelWait_ = false;
};

}
