#include "FxHost.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "EditorModel.h"
#include "a4000.hpp"

namespace aseries {

namespace {

constexpr int kP4[5] = {0, 1, 2, 3, 7};                 // on, input level, output level, pan, width: the parameter change's P4 ...
constexpr int kAt[5] = {0, 1, 2, 3, 5};                 // ... and the place in the effect's part of the record
constexpr int kInputAt[2] = {374, 379}, kInputP2[2] = {7, 29};
constexpr double kGiveUp = 0.5;                         // s without the value in the record: the sampler did not take it
constexpr int kAhead = 4;                               // changes on their way at most: the sampler takes them in slower than MIDI brings them
size_t fx_at(int e) { return size_t(e < 3 ? 96 + 40 * e : 232 + 40 * (e - 3)); }

float to_norm(int v, int min, int max) { return max > min ? juce::jlimit(0.0f, 1.0f, float(v - min) / float(max - min)) : 0.0f; }
int to_raw(float n, int min, int max) { return min + int(std::lround(double(juce::jlimit(0.0f, 1.0f, n)) * (max - min))); }

}  // namespace

struct FxHost::Param : juce::AudioProcessorParameterWithID {
    FxHost& h;
    const int i;
    Param(FxHost& host, int index, const juce::String& id, const juce::String& nm)
        : AudioProcessorParameterWithID(juce::ParameterID{id, 1}, nm), h(host), i(index) {}
    float getValue() const override { return h.s_[size_t(i)].norm; }
    void setValue(float v) override { h.from_host(i, v); }
    float getDefaultValue() const override
    {
        if (i >= kFx * kEach) return 1;
        const int k = i % kEach;
        return k == Pan ? 0.5f : k <= Width ? 1.0f : 0.0f;
    }
    bool isBoolean() const override { return i < kFx * kEach && i % kEach == On; }
    bool isDiscrete() const override { return isBoolean(); }
    int getNumSteps() const override { return isBoolean() ? 2 : AudioProcessorParameterWithID::getNumSteps(); }
    juce::String getName(int max) const override { return h.name(i).substring(0, max); }
    juce::String getText(float v, int max) const override { const auto t = h.text(i, v); return max > 0 ? t.substring(0, max) : t; }
    float getValueForText(const juce::String& t) const override { return h.value(i, t); }
};

FxHost::FxHost(juce::AudioProcessor& p) : proc_(p)
{
    for (auto& t : type_) t = -1;
    static const char* const ids[5] = {"on", "in", "out", "pan", "width"};
    for (int i = 0; i < kCount; i++) {
        juce::String id;
        if (i >= kFx * kEach) id = i == kFx * kEach ? "input_l" : "input_r";
        else {
            const int k = i % kEach;
            id = "fx" + juce::String(i / kEach + 1) + "_" + (k < 5 ? juce::String(ids[k]) : juce::String(k - 4));
        }
        p_[size_t(i)] = new Param(*this, i, id, name(i));
        s_[size_t(i)].norm = p_[size_t(i)]->getDefaultValue();
        p.addParameter(p_[size_t(i)]);
    }
    startTimerHz(30);
}

FxHost::~FxHost() { stopTimer(); }

FxHost::Range FxHost::range(int i) const
{
    if (i >= kFx * kEach) return {0, 127};
    const int k = i % kEach;
    if (k == On) return {0, 1};
    if (k == Pan) return {-63, 63};
    if (k == Width) return {-126, 0};
    if (k < 5) return {0, 127};
    const int t = type(i / kEach);
    if (t < 0) return {};
    const FxTypeDef& d = ed::fx_type(t);
    if (k - 5 >= d.count) return {};
    const auto& q = ed::fx_param(d, k - 5);
    return {q.min, q.max};
}

juce::String FxHost::name(int i) const
{
    if (i >= kFx * kEach) return i == kFx * kEach ? "Audio in level L" : "Audio in level R";
    static const char* const n[5] = {"On", "Input level", "Output level", "Pan", "Width"};
    const int e = i / kEach, k = i % kEach;
    const juce::String fx = "FX" + juce::String(e + 1) + " ";
    if (k < 5) return fx + n[k];
    const juce::String base = fx + "Setting " + juce::String(k - 4);
    return range(i).used() ? base + ": " + ed::fx_param(ed::fx_type(type(e)), k - 5).name : base;
}

juce::String FxHost::text(int i, float v) const
{
    const Range r = range(i);
    if (!r.used()) return "-";
    const int raw = to_raw(v, r.min, r.max);
    if (i >= kFx * kEach) return juce::String(raw);
    const int e = i / kEach, k = i % kEach;
    if (k == On) return raw ? "On" : "Off";
    ed::Show show;
    if (k >= 5) { const auto& q = ed::fx_param(ed::fx_type(type(e)), k - 5); show = ed::fx_show(q.name, q.min, q.max); }
    else for (const auto& c : ed::fx_common()) if (c.p4 == kP4[k]) show = ed::fx_common_show(c);
    if (show.labels && raw >= 0 && raw < show.nlabels) return juce::String::fromUTF8(show.labels[raw]);
    return show.text ? show.text(raw) : juce::String(raw);
}

float FxHost::value(int i, const juce::String& t) const
{
    const Range r = range(i);
    if (!r.used()) return 0;
    const auto want = t.trim();
    if (r.max - r.min <= 1000)
        for (int v = r.min; v <= r.max; v++) { const float n = to_norm(v, r.min, r.max); if (text(i, n).equalsIgnoreCase(want)) return n; }
    return to_norm(juce::jlimit(r.min, r.max, want.getIntValue()), r.min, r.max);
}

// any thread the host likes
void FxHost::from_host(int i, float v)
{
    auto& s = s_[size_t(i)];
    if (!std::isfinite(v)) return;
    v = juce::jlimit(0.0f, 1.0f, v);
    const Range r = range(i);
    if (program_.load() == 0 || !r.used()) { s.norm = v; return; }   // (nothing to set yet; what the sampler has shows once it is read)
    const int raw = to_raw(v, r.min, r.max);
    // a host hands back what it was told, sometimes after the knob has moved on: that is not a change
    const auto now = juce::Time::currentTimeMillis();
    for (const auto& t : s.told) { const auto x = t.load(); if (x && now - (x >> 16) < 500 && int(x & 0xFFFF) - 32768 == raw) return; }
    s.norm = v;
    s.dirty = true;
}

void FxHost::send(a4000::Board& b, int i, int value)
{
    const int n = program_.load();
    std::string m = {char(0xF0), 0x43, 0x10, 0x58, 0x00, char('0' + n / 100), char('0' + n / 10 % 10), char('0' + n % 10)};
    m.append(13, ' ');
    m += char(20);
    m += char(0xF7);
    for (int x : {0xF0, 0x43, 0x10, 0x58, 0x01, 1}) m += char(x);
    int size = 1;
    if (i >= kFx * kEach) for (int x : {kInputP2[i - kFx * kEach], 0, 0, 0, 0}) m += char(x);
    else {
        const int e = i / kEach, k = i % kEach;
        for (int x : {21, e, k < 5 ? kP4[k] : 5, k < 5 ? 0 : k - 5, 0}) m += char(x);
        if (k >= 5) size = 2;
    }
    for (int k = 2 * size - 1; k >= 0; k--) m += char((unsigned(value) >> (4 * k)) & 15);
    m += char(0xF7);
    b.serial_input(m, 0);
}

void FxHost::tick(a4000::Board& b, double now, bool a5000, bool editor)
{
    if (now < last_s_) { for (auto& s : s_) s.sent = -1; fast_until_ = whole_until_ = -1; }   // (another machine)
    last_s_ = now;
    if (fast_ && now > fast_until_ && b.serial_pending(0) == 0) { fast_ = false; if (!editor) b.set_midi_speed(1); }

    uint8_t rec[a4000::Board::kProgramRecord];
    const int nfx = a5000 ? 6 : 3;
    bool ok = b.playing_program(rec);
    for (int e = 0; ok && e < nfx; e++) {               // (a firmware that keeps it otherwise: hands off)
        const uint8_t* f = rec + fx_at(e);
        ok = f[0] <= 1 && f[1] <= 127 && f[2] <= 127 && f[6] < 97;
    }
    if (!ok) { program_ = 0; return; }

    const int n = (rec[2] - '0') * 100 + (rec[3] - '0') * 10 + rec[4] - '0';
    const bool other = n != program_.load();
    bool retyped[kFx] = {};
    for (int e = 0; e < kFx; e++) {
        const int t = e < nfx ? rec[fx_at(e) + 6] : -1;
        if (t == type(e)) continue;
        retyped[e] = true;
        type_[size_t(e)] = t;
        renamed_ = true;
    }
    if (other || std::any_of(retyped, retyped + kFx, [](bool x) { return x; })) { whole_until_ = now + 0.5; whole_ = true; }
    else if (now > whole_until_) whole_ = false;
    program_ = n;

    int waiting = 0;
    for (int i = 0; i < kCount; i++) {
        auto& s = s_[size_t(i)];
        const int e = i / kEach, k = i % kEach;
        const Range r = range(i);
        int v = 0;
        if (e >= kFx) v = rec[kInputAt[i - kFx * kEach]];
        else if (e >= nfx || !r.used()) { if (other || retyped[e]) { s.dirty = false; s.known = 0; s.fresh = true; } continue; }
        else {
            const uint8_t* f = rec + fx_at(e);
            v = k < 5 ? (k == Pan || k == Width ? int(int8_t(f[kAt[k]])) : f[kAt[k]]) : int(int16_t(f[8 + 2 * (k - 5)] << 8 | f[9 + 2 * (k - 5)]));
        }
        const bool anew = other || (e < kFx && retyped[e]);
        if (anew) s.dirty = false;                      // (meant for what was there before)
        else if (s.sent >= 0) {                         // on its way: until the record shows it, an old value there means nothing
            if (v == s.known) { s.sent = -1; continue; }
            if (now - s.sent < kGiveUp) { waiting++; continue; }
            s.sent = -1;
        }
        if (!anew && s.dirty) { s.known = v; continue; }
        if (anew || v != s.known) { s.known = v; s.sent = -1; s.fresh = true; }
    }

    // the host's changes: only the newest value of each, and never so many at once that a note has to wait behind them
    for (int c = 0; c < kCount && waiting < kAhead && b.serial_pending(0) < 48; c++) {
        const int i = next_;
        next_ = (next_ + 1) % kCount;
        auto& s = s_[size_t(i)];
        if (s.sent >= 0 || !s.dirty.exchange(false)) continue;   // (one at a time of each)
        const Range r = range(i);
        if (!r.used() || (i < kFx * kEach && i / kEach >= nfx)) continue;
        const int v = to_raw(s.norm, r.min, r.max);
        if (v == s.known) continue;
        if (!fast_) { fast_ = true; if (!editor) b.set_midi_speed(8); }
        else if (!editor && b.midi_speed() != 8) b.set_midi_speed(8);
        fast_until_ = now + 1;
        send(b, i, v);
        s.known = v;
        waiting++;
        s.sent = now;
        s.shown = true;
    }
    busy_ = waiting > 0 || std::any_of(s_.begin(), s_.end(), [](const Slot& s) { return s.dirty.load(); });
}

// what the sampler changed, told to the host
void FxHost::timerCallback()
{
    const auto now = juce::Time::currentTimeMillis();
    const bool whole = whole_.load();
    if (renamed_.exchange(false)) proc_.updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withParameterInfoChanged(true));
    for (int i = 0; i < kCount; i++) {
        auto& s = s_[size_t(i)];
        auto* p = p_[size_t(i)];
        if (s.fresh.exchange(false) && !s.dirty) {
            const Range r = range(i);
            const int v = s.known;
            const float f = to_norm(v, r.min, r.max);
            if (f != s.norm.load()) {
                // one knob turned on the panel or in the editor: a gesture, which the host can record
                if (!whole && !s.gesture) { s.gesture = true; p->beginChangeGesture(); }
                s.gesture_ms = now;
                s.told[size_t(s.told_at++ % 8)] = (now << 16) | juce::int64(v + 32768);
                s.norm = f;
                p->sendValueChangedMessageToListeners(f);
            }
        }
        if (s.gesture && now - s.gesture_ms > 400) { s.gesture = false; p->endChangeGesture(); }
    }
}

std::vector<FxHost::Change> FxHost::take_changes()
{
    std::vector<Change> out;
    for (int i = 0; i < kCount; i++)
        if (s_[size_t(i)].shown.exchange(false)) out.push_back({i / kEach, i % kEach, s_[size_t(i)].known});
    return out;
}

}  // namespace aseries
