// pgo_train: the training run for profile-guided optimisation of the sound-chip core (cmake/pgo.cmake).
//
// It drives the SWP30B directly: 64 voices over all four sample formats, loops and one-shots, filters, envelopes, LFOs, mixer
// routes, and the effects DSP both interpreted and compiled.  Everything it plays is generated here from a fixed random
// sequence: no firmware and no sample data are needed, so the profile can be made on any build machine.
//
// The build runs it once, compiled with -fprofile-instr-generate; it is not part of the program or the plug-in.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "mame/sound/swp30.h"

namespace {

struct Random {
    uint32_t s = 0x1234567u;
    uint32_t operator()() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    uint32_t below(uint32_t n) { return (*this)() % n; }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

struct Chip {
    std::unique_ptr<swp30_device> swp = std::make_unique<swp30_device>();
    Random &rnd;
    std::vector<uint8_t> ram;
    std::vector<uint16_t> sine;

    explicit Chip(Random &r) : rnd(r), ram(16u << 20), sine(0x8000)
    {
        // half smooth waveform, half noise: 16-bit, 12-bit, 8-bit and compressed voices all read these bytes
        for (size_t i = 0; i < ram.size(); i += 2) {
            const int v = int(12000.0 * std::sin(double(i) * 0.0123)) + int(rnd.below(4000)) - 2000;
            ram[i] = uint8_t(v);
            ram[i + 1] = uint8_t(v >> 8);
        }
        for (size_t i = 0; i < sine.size(); i++)
            sine[i] = uint16_t(std::min(65535.0, std::round(0x8000 + std::sin((double(i) + 0.5) / 0x8000 * 3.14159265358979323846 / 2.0) * 0x7FFF)));
        swp->set_wave_rom(nullptr, 0);
        swp->set_sample_ram_at(ram.data(), 0x2000000u - uint32_t(ram.size() >> 2), ram.size());
        swp->set_a4000_wave_port(true);
        swp->set_sintab(sine.data(), sine.size());
    }

    void w(uint32_t reg, uint32_t value) { swp->write16(reg, uint16_t(value)); }
    void voice(int ch, uint32_t slot, uint32_t value) { w(uint32_t(ch << 6) | slot, value); }

    // typical: what a sampler mostly plays (16 bits, looped, one filter, a plain envelope); otherwise anything the chip can do
    void setup_voice(int ch, bool typical)
    {
        const uint32_t base = 0x2000000u - uint32_t(ram.size() >> 2);
        const uint32_t format = typical ? (rnd.chance(90) ? 0 : 2) : rnd.below(4);   // 16, 12, 8 bits, compressed
        const uint32_t loop = 64 + rnd.below(20000);
        const uint32_t start = rnd.below(3000);
        const uint32_t address = base + 0x10000 + rnd.below(uint32_t(ram.size() >> 2) - 0x40000);
        const bool one_shot = rnd.chance(typical ? 5 : 15);
        const bool backwards = rnd.chance(typical ? 2 : 10);
        voice(ch, 0x12, (one_shot ? 0x4000 : 0) | ((rnd.chance(20) ? rnd.below(64) : 0) << 8) | (start >> 16));
        voice(ch, 0x13, start);
        voice(ch, 0x14, (backwards ? 0x8000 : 0) | (rnd.below(128) << 8) | (loop >> 16));
        voice(ch, 0x15, loop);
        const uint32_t scale = format == 3 ? rnd.below(4) : rnd.chance(10) ? 1 : 0;
        voice(ch, 0x16, (format << 14) | (scale << 11) | (rnd.below(4) << 9) | (address >> 16));
        voice(ch, 0x17, address);

        // pitch: mostly within two octaves of the recorded rate, sometimes far above
        const int pitch = int(rnd.below(2048)) - 1024 + (rnd.chance(5) ? 2048 : 0);
        voice(ch, 0x11, uint32_t(pitch) & 0x3FFF);

        // filters, with a cutoff that moves
        voice(ch, 0x00, typical ? (rnd.below(4) << 13) | rnd.below(0x1000) : rnd());
        voice(ch, 0x02, typical ? rnd.below(0x1000) : rnd());
        voice(ch, 0x04, rnd() & 0xF800);
        voice(ch, 0x01, rnd.below(0x40));                               // glide rate / dry level
        voice(ch, 0x03, rnd.below(0x80));                               // post-filter level
        for (uint32_t slot = 0x20; slot <= 0x2A; slot += 2) {           // the two free IIR filters: flat, or filtering
            const bool gain = slot == 0x24 || slot == 0x2A;
            const bool active = !typical || rnd.chance(20);
            voice(ch, slot, gain ? (active ? 0x1800 + rnd.below(0x1000) : 0x2000) : (active ? rnd.below(0x600) : 0));
        }

        // envelope and LFO
        voice(ch, 0x06, 0xFF00 - (rnd.below(64) << 8));
        voice(ch, 0x07, (rnd.below(0x60) << 8) | rnd.below(0x40));
        voice(ch, 0x08, (rnd.below(0x30) << 8) | rnd.below(0x80));
        voice(ch, 0x09, rnd.below(0x20));
        voice(ch, 0x0A, rnd.chance(typical ? 30 : 60) ? rnd() : 0);
        voice(ch, 0x05, rnd.chance(typical ? 10 : 50) ? rnd.below(0x80) : 0);
        voice(ch, 0x10, rnd.chance(typical ? 5 : 30) ? rnd.below(0x4000) : 0);   // pitch envelope level
        voice(ch, 0x0B, rnd.chance(typical ? 5 : 30) ? rnd.below(0x2000) : 0);   // pitch envelope rate

        // mixer: the voice to the outputs and to the effect sends
        voice(ch, 0x32, rnd() & 0x3F3F);
        voice(ch, 0x33, rnd() & 0x007F);
        voice(ch, 0x34, rnd() & 0x7F7F);
        voice(ch, 0x35, rnd.chance(60) ? 0x0111 : rnd() & 0x0F1F);
        voice(ch, 0x36, rnd.chance(70) ? 0 : rnd() & 0x0F0F);
        voice(ch, 0x37, rnd.chance(70) ? 0 : rnd() & 0x0F0F);
    }

    void key_on(uint64_t mask)
    {
        w(0x1CF, uint32_t(mask));
        w(0x1CE, uint32_t(mask >> 16));
        w(0x18F, uint32_t(mask >> 32));
        w(0x18E, uint32_t(mask >> 48));
        w(0x20E, 1);
    }

    // one effects instruction: source registers, multiplier, adder, destination, delay memory
    void meg_op(uint32_t pc, uint64_t op)
    {
        w(0x40F, pc);
        w(0x44E, uint32_t(op >> 48));
        w(0x44F, uint32_t(op >> 32));
        w(0x48E, uint32_t(op >> 16));
        w(0x48F, uint32_t(op));
    }

    // two instructions that only pass the effect sends on to the outputs: with silent voices the core puts this program to sleep
    void pass_through()
    {
        for (uint32_t pc = 0; pc < 0x180; pc++) {
            uint64_t op = 0;
            if (pc < 2) {
                op |= uint64_t(0x20 + pc) << 0x04;                      // sm: an effect send
                op |= uint64_t(1) << 0x12;
                op |= uint64_t(2) << 0x16;
                op |= uint64_t(3) << 0x18;
                op |= uint64_t(0x30 + pc) << 0x27;                      // dm: a DAC
                op |= uint64_t(6) << 0x2D;
            }
            meg_op(pc, op);
        }
    }

    void effects(uint32_t length)
    {
        for (uint32_t ch = 0; ch < 64; ch++)
            for (uint32_t k = 0; k < 6; k++)
                voice(int(ch), 0x21 + 2 * k, rnd.below(0x3000));        // constants
        for (uint32_t ch = 0; ch < 64; ch++) {
            voice(int(ch), 0x30, rnd.below(0x4000));                    // delay offsets
            voice(int(ch), 0x31, rnd.below(0x4000));
        }
        for (uint32_t i = 0; i < 24; i++) {
            const uint32_t lfo = i < 12 ? i : i + 20;
            voice(int(lfo), 0x3E + (i & 1), rnd());
        }
        w(0x40E, 0);
        for (uint32_t m = 0; m < 8; m++)
            w(0x60E + m * 0x40, 0x0200 + (m << 2));
        w(0x80E, 0x00FE);
        for (uint32_t pc = 0; pc < 0x180; pc++) {
            uint64_t op = 0;
            if (pc < length) {
                op |= uint64_t(rnd.below(0x40)) << 0x04;                // sm
                op |= uint64_t(rnd.below(0x80)) << 0x0B;                // sr
                op |= uint64_t(rnd.below(2)) << 0x12;
                op |= uint64_t(rnd.below(3)) << 0x14;
                op |= uint64_t(rnd.below(4)) << 0x16;                   // multiplier mode
                op |= uint64_t(rnd.below(4)) << 0x18;                   // adder input
                if (rnd.chance(5)) op |= uint64_t(1) << 0x20;           // flags
                if (rnd.chance(12)) op |= uint64_t(1 + rnd.below(3)) << 0x24;   // delay memory
                op |= uint64_t(rnd.below(0x40)) << 0x27;                // destinations
                op |= uint64_t(rnd.below(8)) << 0x2D;
                op |= uint64_t(rnd.chance(30) ? rnd.below(0x80) : 0) << 0x30;
                if (rnd.chance(10)) op |= uint64_t(1) << 0x3B;
                if (rnd.chance(10)) op |= uint64_t(1) << 0x3D;
            }
            meg_op(pc, op);
        }
    }
};

}  // namespace

int main()
{
    Random rnd;
    Chip chip(rnd);
    int64_t sum = 0;
    int sounding = 0;
    auto run = [&](int samples) {
        for (int i = 0; i < samples; i++) {
            int32_t l = 0, r = 0;
            chip.swp->run_sample(l, r);
            sum += l + r;
        }
        sounding = std::max(sounding, chip.swp->sounding_voices());
    };

    // Scenes of rising polyphony, each with its own effects program.  Between blocks the registers move the way a playing
    // sampler moves them: pitch, cutoff and level change, notes are released and struck again.
    const int voices[] = { 4, 16, 32, 64, 64, 48, 64, 8 };
    for (int scene = 0; scene < 8; scene++) {
        chip.swp->reset();
        chip.effects(scene == 0 ? 0x40 : 0x100 + rnd.below(0x80));
        const bool typical = scene != 1 && scene != 5;
        for (int ch = 0; ch < 64; ch++)
            chip.setup_voice(ch, typical);
        chip.key_on(voices[scene] == 64 ? ~uint64_t(0) : (uint64_t(1) << voices[scene]) - 1);
        for (int block = 0; block < 700; block++) {
            run(64);
            for (int i = 0; i < 4; i++) {
                const int ch = int(rnd.below(uint32_t(voices[scene])));
                switch (rnd.below(6)) {
                case 0: chip.voice(ch, 0x11, rnd.below(1024)); break;
                case 1: chip.voice(ch, 0x00, rnd()); break;
                case 2: chip.voice(ch, 0x32, rnd() & 0x3F3F); break;
                case 3: chip.voice(ch, 0x09, 0x8000 | (rnd.below(0x70) << 8)); break;                 // release
                case 4: chip.setup_voice(ch, typical); chip.key_on(uint64_t(1) << ch); break;
                default: chip.voice(int(rnd.below(64)), 0x21 + 2 * rnd.below(6), rnd.below(0x3000)); break;
                }
            }
        }
    }
    // notes with silences between them: released voices, idle effects and the effects waking up again
    chip.swp->reset();
    chip.effects(0);
    chip.pass_through();
    for (int round = 0; round < 4; round++) {
        for (int ch = 0; ch < 8; ch++) {
            chip.setup_voice(ch, true);
            chip.voice(ch, 0x09, 0x0000);
        }
        run(4000);
        chip.key_on(0xFF);
        run(4000);
        for (int ch = 0; ch < 8; ch++)
            chip.voice(ch, 0x09, 0xFF00);
        run(12000);
    }
    std::printf("pgo_train: up to %d voices sounding (checksum %llx)\n", sounding, static_cast<unsigned long long>(sum));
    return 0;
}
