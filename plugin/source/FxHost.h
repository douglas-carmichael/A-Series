// The program being played, as parameters the host can automate: 6 effects (3 on an A4000) of 21 values, the audio input's two levels,
// 6 settings of the program, and 9 macros for all its samples (zones).  A macro is added to each zone's own offset, which is kept here:
// the differences between the zones stay, and a macro back at 0 gives back what was there.  The sampler has the truth.  Its own record of the program is read as the machine runs, so the parameters follow the
// panel, the editor and program changes; a value the host sets goes to the sampler as a parameter change (docs/FINDINGS.md 23).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <mutex>
#include <vector>

namespace a4000 { class Board; }

namespace aseries {

class FxHost : private juce::Timer {
public:
    static constexpr int kFx = 6, kSlots = 16, kEach = 5 + kSlots, kProg = kFx * kEach + 2, kMacro = kProg + 6, kMacros = 9, kCount = kMacro + kMacros;
    enum Common { On, InLevel, OutLevel, Pan, Width };  // then the effect's own settings; after all effects: the input's L and R level;
    // from kProg on: program level, transpose, portamento type, rate, time, LFO tempo; from kMacro on: level, pan, coarse, fine, cutoff,
    // resonance, attack, decay, release

    explicit FxHost(juce::AudioProcessor& p);           // adds the parameters
    ~FxHost() override;

    // The thread that runs the machine, before each stretch of it.  editor: the editor holds the MIDI speed.
    // gen: which machine it is (another one after a project is loaded).
    void tick(a4000::Board& b, double machine_s, bool a5000, bool editor, uint64_t gen);

    int program() const { return program_.load(); }     // 1..128; 0: not known (yet)
    int type(int e) const { return type_[size_t(e)].load(); }   // -1: not known
    bool busy() const { return busy_.load(); }          // changes from the host still to be sent or confirmed
    // what the host changed since the last call, for an open editor (message thread)
    struct Change { int e, item, value; };              // e = kFx: the input's level, item 0 L, 1 R; -1: item a setting of the program;
                                                        // kZone + z: offset `item` (as the macros) of zone z
    static constexpr int kZone = 100;
    std::vector<Change> take_changes();
    static int prog_p2(int item);                       // a program setting's and a zone offset's numbers in the parameter change
    static int zone_p4(int item);
    static int zone_off(int item);                      // ... and its place in the zone's part of the program
    // the macros of every program with the zones' own offsets, for the project
    juce::String save();
    void load(const juce::String& s);

private:
    struct Param;
    struct Range { int min = 0, max = 0; bool used() const { return max > min; } };
    struct Slot {
        std::atomic<float> norm{0};
        std::atomic<int> known{0};                      // the sampler's value, as last read or sent
        std::atomic<bool> dirty{false}, fresh{false}, shown{false};   // from the host; from the sampler; for the editor
        double sent = -1;                               // machine time (the machine's thread)
        std::array<std::atomic<juce::int64>, 8> told{};   // values told to the host lately: (ms << 16 | value + 32768)
        int told_at = 0;                                // (message thread, as the next two)
        bool gesture = false;
        juce::int64 gesture_ms = 0;
    };
    struct Zone {
        std::array<uint8_t, 21> id{};                   // name and type
        std::array<int, size_t(kMacros)> base{}, known{};   // its own offset; the sampler's value, as last read or sent
        std::array<double, size_t(kMacros)> sent{};
        std::array<bool, size_t(kMacros)> shown{};
    };
    struct Macros { std::array<int, size_t(kMacros)> v{}; std::vector<Zone> z; bool used = false, trust = false; };   // trust: of a loaded project
    Range range(int i) const;
    void from_host(int i, float v);
    void send(a4000::Board& b, double now, std::initializer_list<int> P, int value, int size);
    void send(a4000::Board& b, double now, int i, int value);
    bool match_zones(Macros& mc, const std::vector<uint8_t>& rec, double now);   // false: the list of zones is just changing
    void timerCallback() override;
    juce::String name(int i) const;
    juce::String text(int i, float v) const;
    float value(int i, const juce::String& t) const;

    std::array<Slot, size_t(kCount)> s_;
    std::array<Param*, size_t(kCount)> p_{};            // (the processor's)
    juce::AudioProcessor& proc_;
    std::array<std::atomic<int>, size_t(kFx)> type_;
    std::atomic<int> program_{0};
    std::atomic<bool> renamed_{false}, whole_{false}, busy_{false};   // other settings than before; not one knob turned but another program or effect
    int next_ = 0;                                      // the machine's thread, as the next three
    double fast_until_ = -1, whole_until_ = -1, last_s_ = 0;
    bool fast_ = false;
    uint64_t gen_ = 0;
    int selected_ = 0;                                  // the program parameter changes go to now; 0: not sure
    unsigned sysex_ = 0, touches_ = 0;
    double selected_s_ = 0, touched_s_ = -10;
    size_t next_cell_ = 0;
    std::vector<uint8_t> rec_, ids_;                    // the program's record; its zones' names
    double ids_s_ = 0;
    bool zones_ok_ = false, zones_turn_ = false;
    std::mutex macros_m_;
    std::map<int, Macros> macros_;                      // by program
};

}  // namespace aseries
