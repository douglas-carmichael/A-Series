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
struct ProgItem { const char* id; const char* name; int p2, at, min, max; };
constexpr ProgItem kProgItems[6] = {{"prog_level", "Program level", 10, 83, 0, 127}, {"prog_transpose", "Program transpose", 13, 86, -127, 127},
                                    {"porta_type", "Portamento type", 16, 88, 0, 3}, {"porta_rate", "Portamento rate", 17, 89, 1, 127},
                                    {"porta_time", "Portamento time", 18, 90, 1, 127}, {"lfo_tempo", "Program LFO tempo", 14, 92, 25, 250}};
struct MacroItem { const char* id; const char* name; int p4, at, max; };
constexpr MacroItem kMacroItems[9] = {{"macro_level", "All samples: Level", 3, 22, 127}, {"macro_pan", "All samples: Pan", 4, 24, 127},
                                      {"macro_coarse", "All samples: Coarse tune", 6, 28, 127}, {"macro_fine", "All samples: Fine tune", 5, 26, 127},
                                      {"macro_cutoff", "All samples: Cutoff", 19, 41, 127}, {"macro_reso", "All samples: Resonance", 20, 43, 31},
                                      {"macro_attack", "All samples: Attack", 17, 37, 127}, {"macro_decay", "All samples: Decay", 27, 38, 127},
                                      {"macro_release", "All samples: Release", 18, 39, 127}};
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
        if (i >= kMacro) return 0.5f;
        if (i >= kProg) { const auto& q = kProgItems[i - kProg]; return to_norm(i == kProg ? 127 : i == kProg + 5 ? 120 : i > kProg + 2 ? 90 : 0, q.min, q.max); }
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
        if (i >= kMacro) id = kMacroItems[i - kMacro].id;
        else if (i >= kProg) id = kProgItems[i - kProg].id;
        else if (i >= kFx * kEach) id = i == kFx * kEach ? "input_l" : "input_r";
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
    if (i >= kMacro) return {-kMacroItems[i - kMacro].max, kMacroItems[i - kMacro].max};
    if (i >= kProg) return {kProgItems[i - kProg].min, kProgItems[i - kProg].max};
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
    if (i >= kMacro) return kMacroItems[i - kMacro].name;
    if (i >= kProg) return kProgItems[i - kProg].name;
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
    if (i >= kMacro || i == kProg + 1) return (raw > 0 ? "+" : "") + juce::String(raw);
    if (i == kProg + 2) { static const char* const t[4] = {"Rate (fingered)", "Rate (full time)", "Time (fingered)", "Time (full time)"}; return t[raw]; }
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

int FxHost::prog_p2(int item) { return kProgItems[item].p2; }
int FxHost::zone_p4(int item) { return kMacroItems[item].p4; }
int FxHost::zone_off(int item) { return kMacroItems[item].at; }

// A parameter change goes to the object selected last.  The select takes the sampler three times as long as the change, so it is left out
// while nobody else can have selected anything: no other SysEx, no key, encoder or program change lately.
void FxHost::send(a4000::Board& b, double now, std::initializer_list<int> P, int value, int size)
{
    const int n = program_.load();
    std::string m;
    if (selected_ != n || now - touched_s_ < 2 || now - selected_s_ > 1) {
        m = {char(0xF0), 0x43, 0x10, 0x58, 0x00, char('0' + n / 100), char('0' + n / 10 % 10), char('0' + n % 10)};
        m.append(13, ' ');
        m += char(20);
        m += char(0xF7);
        selected_ = n;
        selected_s_ = now;
    }
    for (int x : {0xF0, 0x43, 0x10, 0x58, 0x01}) m += char(x);
    for (int x : P) m += char(x);
    for (int k = 2 * size - 1; k >= 0; k--) m += char((unsigned(value) >> (4 * k)) & 15);
    m += char(0xF7);
    b.serial_input(m, 0);
    sysex_ = b.sysex_seen();
}

void FxHost::send(a4000::Board& b, double now, int i, int value)
{
    if (i >= kProg) return send(b, now, {1, kProgItems[i - kProg].p2, 0, 0, 0, 0}, value, 1);
    if (i >= kFx * kEach) return send(b, now, {1, kInputP2[i - kFx * kEach], 0, 0, 0, 0}, value, 1);
    const int e = i / kEach, k = i % kEach;
    if (k < 5) send(b, now, {1, 21, e, kP4[k], 0, 0}, value, 1);
    else send(b, now, {1, 21, e, 5, k - 5, 0}, value, 2);
}

// The zones of the program as the sampler has them now, to the ones known: by name, as they may have moved.
bool FxHost::match_zones(Macros& mc, const std::vector<uint8_t>& rec, double now)
{
    constexpr size_t A = a4000::Board::kProgramRecord, Z = a4000::Board::kZoneRecord;
    const size_t n = (rec.size() - A) / Z;
    bool same = ids_.size() == n * 21;
    for (size_t z = 0; same && z < n; z++) same = std::equal(ids_.begin() + long(z * 21), ids_.begin() + long(z * 21 + 21), rec.begin() + long(A + z * Z));
    if (!same) {
        ids_.resize(n * 21);
        for (size_t z = 0; z < n; z++) std::copy_n(rec.begin() + long(A + z * Z), 21, ids_.begin() + long(z * 21));
        ids_s_ = now;
        zones_ok_ = false;
    }
    if (zones_ok_) return true;
    if (now - ids_s_ < 0.1) return false;               // (until the sampler is through with it)
    for (size_t x = 0; x < ids_.size(); x++) if (x % 21 < 16 && (ids_[x] < 0x20 || ids_[x] > 0x7E)) return false;   // (not a list of names: a copy of the first part)
    const auto known = [&](const Zone& o) { for (size_t z = 0; z < n; z++) if (std::equal(o.id.begin(), o.id.end(), ids_.begin() + long(z * 21))) return true; return false; };
    if (!mc.z.empty() && std::none_of(mc.z.begin(), mc.z.end(), known) && now - ids_s_ < 1) return false;   // (none of them left: only if it stays so)
    std::vector<Zone> old;
    old.swap(mc.z);
    std::vector<bool> taken(old.size());
    size_t kept = 0;
    std::vector<int> from(n, -1);
    for (size_t z = 0; z < n; z++)
        for (size_t o = 0; o < old.size(); o++)
            if (!taken[o] && std::equal(old[o].id.begin(), old[o].id.end(), ids_.begin() + long(z * 21))) { taken[o] = true; from[z] = int(o); kept++; break; }
    if (!kept)                                          // another program in its place, or none of it left: the macros start afresh
        for (int k = 0; k < kMacros; k++) {
            auto& s = s_[size_t(kMacro + k)];
            mc.v[size_t(k)] = 0;
            if (s.known != 0) { s.known = 0; s.fresh = true; whole_ = true; whole_until_ = now + 0.5; }
        }
    mc.z.resize(n);
    for (size_t z = 0; z < n; z++) {
        Zone& q = mc.z[z];
        const uint8_t* r = rec.data() + A + z * Z;
        if (from[z] >= 0) q = old[size_t(from[z])];
        std::copy_n(r, 21, q.id.begin());
        q.sent.fill(-1);
        for (size_t k = 0; k < size_t(kMacros); k++) {
            const int v = int8_t(r[kMacroItems[k].at]);
            if (from[z] < 0) q.base[k] = v - mc.v[k];   // (a new zone sounds as it was added)
            if (from[z] < 0 || mc.trust) q.known[k] = v;
        }
    }
    mc.trust = false;
    return zones_ok_ = true;
}

void FxHost::tick(a4000::Board& b, double now, bool a5000, bool editor, uint64_t gen)
{
    std::lock_guard<std::mutex> l(macros_m_);
    if (gen != gen_ || now < last_s_) {                 // another machine
        gen_ = gen;
        for (auto& s : s_) s.sent = -1;
        fast_until_ = whole_until_ = -1;
        fast_ = zones_ok_ = false;
        program_ = selected_ = 0;
        touched_s_ = -10;
        ids_.clear();
        ids_s_ = last_s_ = now;
        for (auto& [n, mc] : macros_) mc.trust = true;
    }
    const double step = now - last_s_;
    last_s_ = now;
    if (b.sysex_seen() != sysex_) { sysex_ = b.sysex_seen(); selected_ = 0; }
    if (b.touches_seen() != touches_) { touches_ = b.touches_seen(); touched_s_ = now; selected_ = 0; }
    if (fast_ && now > fast_until_ && b.serial_pending(0) == 0) { fast_ = false; if (!editor) b.set_midi_speed(1); }

    const int nfx = a5000 ? 6 : 3;
    bool ok = b.playing_program(rec_);
    const uint8_t* rec = rec_.data();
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
    if (other) { zones_ok_ = false; ids_.clear(); ids_s_ = now; }
    Macros& mc = macros_[n];
    if (rec_.size() == a4000::Board::kProgramRecord && ids_.empty() && mc.z.empty()) zones_ok_ = true;
    else match_zones(mc, rec_, now);

    int waiting = 0;
    for (int i = 0; i < kCount; i++) {
        auto& s = s_[size_t(i)];
        const int e = i / kEach, k = i % kEach;
        const Range r = range(i);
        int v = 0;
        if (i >= kMacro) {                              // the sampler does not know the macros: they are the host's
            const size_t q = size_t(i - kMacro);
            if (other) { s.dirty = false; s.known = mc.v[q]; s.fresh = true; }
            else if (zones_ok_ && s.dirty.exchange(false)) { mc.v[q] = to_raw(s.norm, r.min, r.max); s.known = mc.v[q]; mc.used = mc.used || mc.v[q]; }
            continue;
        }
        if (i >= kProg) { const auto& q = kProgItems[i - kProg]; v = q.min < 0 ? int(int8_t(rec[q.at])) : rec[q.at]; }
        else if (e >= kFx) v = rec[kInputAt[i - kFx * kEach]];
        else if (e >= nfx || !r.used()) { if (other || retyped[e]) { s.dirty = false; s.known = 0; s.fresh = true; } continue; }
        else {
            const uint8_t* f = rec + fx_at(e);
            v = k < 5 ? (k == Pan || k == Width ? int(int8_t(f[kAt[k]])) : f[kAt[k]]) : int(int16_t(f[8 + 2 * (k - 5)] << 8 | f[9 + 2 * (k - 5)]));
        }
        const bool anew = other || (i < kFx * kEach && retyped[e]);
        if (anew) s.dirty = false;                      // (meant for what was there before)
        else if (s.sent >= 0) {                         // on its way: until the record shows it, an old value there means nothing
            if (v == s.known) { s.sent = -1; continue; }
            if (now - s.sent < kGiveUp) { waiting++; continue; }
            s.sent = -1;
        }
        if (!anew && s.dirty) { s.known = v; continue; }
        if (anew || v != s.known) { s.known = v; s.sent = -1; s.fresh = true; }
    }

    // the zones: one changed elsewhere has another offset of its own from now on
    size_t open = 0;
    if (zones_ok_)
        for (size_t z = 0; z < mc.z.size(); z++)
            for (size_t k = 0; k < size_t(kMacros); k++) {
                Zone& q = mc.z[z];
                const auto& it = kMacroItems[k];
                const int v = int8_t(rec[a4000::Board::kProgramRecord + z * a4000::Board::kZoneRecord + size_t(it.at)]);
                if (q.sent[k] >= 0) {
                    if (v != q.known[k] && now - q.sent[k] < kGiveUp) { waiting++; continue; }
                    q.sent[k] = -1;
                }
                if (v != q.known[k]) { q.known[k] = v; q.base[k] = v - mc.v[k]; }
                if (juce::jlimit(-it.max, it.max, q.base[k] + mc.v[k]) != v) open++;
            }

    // The host's changes: only the newest value of each, and one on its way at a time (more only if the host's blocks are long): under
    // sounding notes the sampler takes about 11 ms for one, and a note has to wait behind it.
    const int ahead = juce::jlimit(1, 4, 1 + int(step / 0.012));
    const auto speed_up = [&] {
        if (!fast_) { fast_ = true; if (!editor) b.set_midi_speed(8); }
        else if (!editor && b.midi_speed() != 8) b.set_midi_speed(8);
        fast_until_ = now + 1;
    };
    const auto next_zone = [&] {
        const size_t cells = open ? mc.z.size() * size_t(kMacros) : 0;
        for (size_t c = 0; c < cells; c++) {
            next_cell_ = (next_cell_ + 1) % cells;
            const size_t z = next_cell_ / size_t(kMacros), k = next_cell_ % size_t(kMacros);
            Zone& q = mc.z[z];
            const auto& it = kMacroItems[k];
            const int v = juce::jlimit(-it.max, it.max, q.base[k] + mc.v[k]);
            if (q.sent[k] >= 0 || v == q.known[k]) continue;
            speed_up();
            send(b, now, {2, int(z / 100), int(z % 100), it.p4, 0, 0}, v & 255, 1);
            q.known[k] = v;
            q.sent[k] = now;
            q.shown[k] = true;
            open--;
            return true;
        }
        return false;
    };
    const auto next_slot = [&] {
        for (int c = 0; c < kMacro; c++) {
            next_ = (next_ + 1) % kMacro;
            const int i = next_;
            auto& s = s_[size_t(i)];
            if (s.sent >= 0 || !s.dirty.exchange(false)) continue;   // (one at a time of each)
            const Range r = range(i);
            if (!r.used() || (i < kFx * kEach && i / kEach >= nfx)) continue;
            const int v = to_raw(s.norm, r.min, r.max);
            if (v == s.known) continue;
            speed_up();
            send(b, now, i, v);
            s.known = v;
            s.sent = now;
            s.shown = true;
            return true;
        }
        return false;
    };
    while (waiting < ahead) {                           // the zones and the others take turns
        zones_turn_ = !zones_turn_;
        if (!(zones_turn_ ? next_zone() || next_slot() : next_slot() || next_zone())) break;
        waiting++;
    }
    busy_ = waiting > 0 || open > 0 || std::any_of(s_.begin(), s_.end(), [](const Slot& s) { return s.dirty.load(); });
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
    for (int i = 0; i < kMacro; i++)
        if (s_[size_t(i)].shown.exchange(false)) out.push_back({i >= kProg ? -1 : i / kEach, i >= kProg ? i - kProg : i % kEach, s_[size_t(i)].known});
    std::lock_guard<std::mutex> l(macros_m_);
    if (const auto it = macros_.find(program_.load()); it != macros_.end())
        for (size_t z = 0; z < it->second.z.size(); z++)
            for (size_t k = 0; k < size_t(kMacros); k++)
                if (auto& q = it->second.z[z]; q.shown[k]) { q.shown[k] = false; out.push_back({kZone + int(z), int(k), q.known[k]}); }
    return out;
}

// a line for each program: its number, the macros, then name and offsets of each zone
juce::String FxHost::save()
{
    std::lock_guard<std::mutex> l(macros_m_);
    juce::String out;
    const auto list = [](const auto& a) { juce::StringArray t; for (int v : a) t.add(juce::String(v)); return t.joinIntoString(","); };
    for (const auto& [n, mc] : macros_) {
        if (!mc.used) continue;
        out << n << " " << list(mc.v);
        for (const auto& z : mc.z) out << " " << juce::String::toHexString(z.id.data(), int(z.id.size()), 0) << ":" << list(z.base);
        out << "\n";
    }
    return out;
}

void FxHost::load(const juce::String& text)
{
    std::lock_guard<std::mutex> l(macros_m_);
    macros_.clear();
    const auto read = [](const juce::String& s, auto& a, int max) {
        const auto t = juce::StringArray::fromTokens(s, ",", "");
        for (int k = 0; k < kMacros && k < t.size(); k++) a[size_t(k)] = juce::jlimit(-max, max, t[k].getIntValue());
    };
    for (const auto& line : juce::StringArray::fromLines(text)) {
        const auto t = juce::StringArray::fromTokens(line, " ", "");
        const int n = t[0].getIntValue();
        if (t.size() < 2 || n < 1 || n > 128) continue;
        Macros mc;
        read(t[1], mc.v, 127);
        for (int k = 0; k < kMacros; k++) mc.v[size_t(k)] = juce::jlimit(-kMacroItems[k].max, kMacroItems[k].max, mc.v[size_t(k)]);
        for (int i = 2; i < t.size() && i < 1026; i++) {
            juce::MemoryBlock id;
            id.loadFromHexString(t[i].upToFirstOccurrenceOf(":", false, false));
            if (id.getSize() != 21) continue;
            Zone z;
            std::copy_n(static_cast<const uint8_t*>(id.getData()), 21, z.id.begin());
            read(t[i].fromFirstOccurrenceOf(":", false, false), z.base, 254);
            mc.z.push_back(z);
        }
        mc.used = mc.trust = true;
        macros_[n] = std::move(mc);
    }
}

}  // namespace aseries
