// The effects of the program being played, as parameters the host can automate: 6 effects (3 on an A4000) of 21 values and the audio
// input's two levels.  The sampler has the truth.  Its own record of the program is read as the machine runs, so the parameters follow the
// panel, the editor and program changes; a value the host sets goes to the sampler as a parameter change (docs/FINDINGS.md 23).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

namespace a4000 { class Board; }

namespace aseries {

class FxHost : private juce::Timer {
public:
    static constexpr int kFx = 6, kSlots = 16, kEach = 5 + kSlots, kCount = kFx * kEach + 2;
    enum Common { On, InLevel, OutLevel, Pan, Width };  // then the effect's own settings; after all effects: the input's L and R level

    explicit FxHost(juce::AudioProcessor& p);           // adds the parameters
    ~FxHost() override;

    // The thread that runs the machine, before each stretch of it.  editor: the editor holds the MIDI speed.
    void tick(a4000::Board& b, double machine_s, bool a5000, bool editor);

    int program() const { return program_.load(); }     // 1..128; 0: not known (yet)
    int type(int e) const { return type_[size_t(e)].load(); }   // -1: not known
    bool busy() const { return busy_.load(); }          // changes from the host still to be sent or confirmed
    // what the host changed since the last call, for an open editor (message thread)
    struct Change { int e, item, value; };              // e = kFx: the input's level, item 0 L, 1 R
    std::vector<Change> take_changes();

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
    Range range(int i) const;
    void from_host(int i, float v);
    void send(a4000::Board& b, int i, int value);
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
};

}  // namespace aseries
