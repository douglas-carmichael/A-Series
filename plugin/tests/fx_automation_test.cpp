// fx_automation_test: the effects as parameters of the host (FxHost).  First without a machine: the list and its fixed ids.  Then, when
// ASERIES_TEST_FW names a folder with the firmware, on the emulated sampler: the parameters follow the program, a value set by the host
// is heard and arrives, and one changed elsewhere is told to the host.
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <thread>

#include "EditorModel.h"
#include "EditorView.h"
#include "PluginProcessor.h"

using namespace aseries;

namespace {

int fails = 0;
void check(bool ok, const juce::String& what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
    std::fflush(stdout);
    if (!ok) ++fails;
}
void set_env(const char* k, const char* v)
{
#if JUCE_WINDOWS
    _putenv_s(k, v ? v : "");
#else
    if (v && *v) setenv(k, v, 1);
    else unsetenv(k);
#endif
}
void ui(const std::function<void()>& fn)               // on the message thread, waited for
{
    juce::MessageManager::getInstance()->callFunctionOnMessageThread([](void* p) -> void* { (*static_cast<const std::function<void()>*>(p))(); return nullptr; }, const_cast<std::function<void()>*>(&fn));
}
bool wait(int ms, const std::function<bool()>& cond)
{
    const auto end = juce::Time::getMillisecondCounter() + juce::uint32(ms);
    for (;;) {
        bool ok = false;
        ui([&] { ok = cond(); });
        if (ok) return true;
        if (juce::Time::getMillisecondCounter() > end) return false;
        juce::Thread::sleep(20);
    }
}


struct Listener : juce::AudioProcessorListener {        // the host's side
    std::map<int, float> v;
    std::map<int, int> begun, ended;
    int infos = 0;
    void audioProcessorParameterChanged(juce::AudioProcessor*, int i, float x) override { v[i] = x; }
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& d) override { infos += d.parameterInfoChanged; }
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*, int i) override { begun[i]++; }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*, int i) override { ended[i]++; }
};

juce::AudioProcessorParameter* param(Processor& p, const juce::String& id)
{
    for (auto* x : p.getParameters()) if (auto* h = dynamic_cast<juce::HostedAudioProcessorParameter*>(x); h && h->getParameterID() == id) return x;
    std::abort();
}

void run_list()
{
    std::printf("the list, without a machine\n");
    ui([] {
        Processor p;
        std::set<juce::String> ids, names;
        for (auto* x : p.getParameters()) { ids.insert(dynamic_cast<juce::HostedAudioProcessorParameter*>(x)->getParameterID()); names.insert(x->getName(100)); }
        check(p.getParameters().size() == 143 && ids.size() == 143 && names.size() == 143, "143 parameters, each with its own id and name");
        for (const char* id : {"fx1_on", "fx1_in", "fx1_out", "fx1_pan", "fx1_width", "fx1_1", "fx6_16", "input_l", "input_r", "prog_level", "prog_transpose", "porta_type", "porta_rate", "porta_time", "lfo_tempo", "macro_level",
                               "macro_pan", "macro_coarse", "macro_fine", "macro_cutoff", "macro_reso", "macro_attack", "macro_decay", "macro_release"}) check(ids.count(id) != 0, juce::String("the id ") + id + " (projects keep it)");
        auto* x = param(p, "fx2_3");
        x->setValue(0.3f);
        check(std::fabs(x->getValue() - 0.3f) < 1e-6f, "a value set before the machine runs reads back");
        check(param(p, "fx1_pan")->getText(1.0f, 40).isNotEmpty() && std::fabs(param(p, "fx1_out")->getValueForText("100") - 100 / 127.0f) < 1e-4f, "values as text and back");
    });
}

void run_live(const juce::String& fw)
{
    std::printf("on the emulated sampler\n");
    std::unique_ptr<Processor> proc;
    std::unique_ptr<EditorView> view;
    Listener host;
    ui([&] {
        proc = std::make_unique<Processor>();
        proc->addListener(&host);
        auto s = proc->settings();
        s.fw_folder = fw;
        s.simm = 0;
        proc->set_settings(s, true);
    });
    check(wait(180000, [&] { return proc->running(); }), "the machine starts");
    ui([&] { proc->enableAllBuses(); proc->prepareToPlay(44100, 64); });
    double ph = 0;
    const int nch = std::max(proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels());
    juce::AudioBuffer<float> b(nch, 64);
    juce::MidiBuffer mb;
    std::vector<float> rec;
    // blocks of 1.45 ms at about the speed of a host; rec: the left output
    const auto pump = [&](int blocks, float amp, const std::function<void(int)>& at = {}) {
        rec.clear();
        for (int k = 0; k < blocks; k++) {
            mb.clear();
            if (at) at(k);
            for (int i = 0; i < 64; i++, ph += 6.283185307 * 440 / 44100) for (int c = 0; c < nch; c++) b.setSample(c, i, c < 2 ? amp * float(std::sin(ph)) : 0);
            proc->processBlock(b, mb);
            rec.insert(rec.end(), b.getReadPointer(0), b.getReadPointer(0) + 64);
            if (k % 8 == 7) juce::Thread::sleep(10);
        }
    };
    const auto until = [&](int ms, const std::function<bool()>& cond) {
        for (const auto end = juce::Time::getMillisecondCounter() + juce::uint32(ms); juce::Time::getMillisecondCounter() < end;) {
            bool ok = false;
            ui([&] { ok = cond(); });
            if (ok) return true;
            pump(8, 0);
        }
        return false;
    };
    const auto level = [&](size_t a, size_t n) { float v = 0; for (size_t i = a; i < std::min(a + n, rec.size()); i++) v = std::max(v, std::fabs(rec[i])); return v; };
    const auto raw = [&](const char* id, int min, int max) { return min + int(std::lround(param(*proc, id)->getValue() * float(max - min))); };
    const auto set = [&](const char* id, float v) { param(*proc, id)->setValue(v); };   // (as a wrapper does with the host's automation)

    check(until(20000, [&] { return proc->fx.program() == 1; }), "the playing program is found without the editor");
    // a chain of effects made with the editor's own window, which stays open
    ui([&] { view = std::make_unique<EditorView>(*proc); view->setSize(1280, 820); view->live_fx(1); });
    auto& m = view->model();
    check(until(120000, [&] { return m.prog != "" && m.pparams.count(m.prog) && proc->fx.program() == juce::String(m.prog).getIntValue() && proc->fx.type(2) >= 0; }), "a live effects program, followed");
    check(until(120000, [&] { std::lock_guard<std::recursive_mutex> l(m.m); for (const auto& [n, p] : m.programs) if (p.unread) return false; return true; }), "the other programs read");
    pump(700, 0.3f);
    const std::string prog = m.prog;
    const juce::String name3 = param(*proc, "fx2_2")->getName(100);
    check(name3.startsWith("FX2 Setting 2: ") && host.infos > 0, "the settings have the effects' names: " + name3);
    check(raw("fx1_out", 0, 127) == 127 && raw("input_l", 0, 127) == 127 && raw("fx1_on", 0, 1) == 1, "and the sampler's values");

    // heard, and how soon
    pump(500, 0.3f);
    const float before = level(rec.size() - 6400, 6400);
    pump(800, 0.3f, [&](int k) { if (k == 100) set("fx3_out", 0); });
    size_t t = 100 * 64;                                // (the last time it is still there: the chorus makes it come and go)
    for (size_t x = t; x + 16 < rec.size(); x += 16) if (level(x, 16) > before * 0.05f) t = x + 16;
    const float after = level(rec.size() - 6400, 6400);
    check(before > 0.05f && after < before / 20 && t < 100 * 64 + 44100 / 20, "effect 3's output level to 0 is heard after " + juce::String(double(t - 6400) / 44.1, 1) + " ms (" + juce::String(before, 3) + " to " + juce::String(after, 3) + ")");
    ui([&] {});
    pump(100, 0.3f);
    check(until(3000, [&] { std::lock_guard<std::recursive_mutex> l(m.m); return m.pparams[prog].v[EditorModel::pkey({1, 21, 2, 2, 0, 0})] == 0; }), "the open editor shows it");

    // every parameter at once, each moved ten times: the last values arrive
    ui([&] { host.begun.clear(); });
    std::map<juce::String, float> want;
    int done = 0;
    pump(1500, 0.3f, [&](int k) {
        if (k > 100 && !done && !proc->fx.busy()) done = k - 90;
        if (k >= 100 || k % 10) return;
        for (auto* x : proc->getParameters()) {
            const auto id = dynamic_cast<juce::HostedAudioProcessorParameter*>(x)->getParameterID();
            if (id.endsWith("_on")) continue;
            const float v = float((x->getParameterIndex() * 7 + k) % 23) / 23;
            x->setValue(v);
            want[id] = v;
        }
    });
    check(done > 0, "all sent and confirmed " + juce::String(done * 64 / 44100.0, 2) + " s after the last of them");
    int bad = 0, used = 0;
    ui([&] { std::lock_guard<std::recursive_mutex> l(m.m); m.pparams.erase(prog); m.read_program_params(prog); });
    check(until(60000, [&] { return m.pparams.count(prog) != 0; }), "the sampler asked over MIDI what it has");
    ui([&] {
        std::lock_guard<std::recursive_mutex> l(m.m);
        const auto& pp = m.pparams[prog];
        for (int e = 0; e < m.nfx(); e++) {
            const auto& d = ed::fx_type(proc->fx.type(e));
            for (int k = 0; k < d.count; k++) {
                const auto& q = ed::fx_param(d, k);
                const int w = q.min + int(std::lround(want["fx" + juce::String(e + 1) + "_" + juce::String(k + 1)] * float(q.max - q.min)));
                used++;
                if (pp.fx[size_t(e)][size_t(k)] != w) { bad++; std::printf("       effect %d %s: %d, not %d\n", e + 1, q.name, pp.fx[size_t(e)][size_t(k)], w); }
            }
            const int w = int(std::lround(want["fx" + juce::String(e + 1) + "_out"] * 127));
            used++;
            if (pp.v.at(EditorModel::pkey({1, 21, e, 2, 0, 0})) != w) bad++;
        }
    });
    ui([&] { check(host.begun.empty(), "none of it comes back as a turn of a knob (" + juce::String(int(host.begun.size())) + ")"); });
    check(bad == 0 && used > 30, juce::String(used) + " values set together by the host, " + juce::String(bad) + " did not arrive");
    // changed in the editor: the host is told, with a gesture, and its echo does not turn it back
    ui([&] { host.v.clear(); host.begun.clear(); host.ended.clear(); });
    const int out1 = param(*proc, "fx1_out")->getParameterIndex();
    for (int v = 60; v <= 90; v += 5) {
        ui([&] { m.set_prog_param(prog, {1, 21, 0, 2, 0, 0}, v, 1); });
        pump(40, 0.3f, [&](int k) { if (k % 20 == 19) ui([&] { if (host.v.count(out1)) proc->getParameters()[out1]->setValue(host.v[out1]); }); });
    }
    pump(700, 0.3f);
    check(until(3000, [&] { return raw("fx1_out", 0, 127) == 90 && host.ended[out1] > 0 && host.begun[out1] == host.ended[out1]; }), "a level turned in the editor reaches the host as a gesture and stays (" + juce::String(raw("fx1_out", 0, 127)) + ", " + juce::String(host.begun[out1]) + " begun, " + juce::String(host.ended[out1]) + " ended)");
    ui([&] { check(host.v.size() == 1, "and nothing else moves (" + juce::String(int(host.v.size())) + ")"); });
    // another type of effect: other names and values, no gestures
    ui([&] { host.v.clear(); host.begun.clear(); m.set_fx_type(prog, 1, 1); });
    check(until(5000, [&] { return proc->fx.type(1) == 1; }), "another type of effect 2");
    pump(700, 0.3f);
    ui([&] { check(param(*proc, "fx2_2")->getName(100) != name3 && host.begun.empty(), "its settings' names follow, not as gestures: " + param(*proc, "fx2_2")->getName(100)); });
    // another program, chosen on the front panel
    ui([&] { view.reset(); });
    pump(1500, 0);
    const int was = proc->fx.program();
    const auto press = [&](int c) { for (int d = 1; d >= 0; d--) { ui([&] { PanelEvent ev{}; ev.kind = PanelEvent::Key; ev.a = c; ev.b = d; proc->push(ev); }); pump(120, 0); } };
    press(8);
    press(0);
    for (int k = 0; k < 3 && proc->fx.program() == was; k++) { ui([&] { PanelEvent ev{}; ev.kind = PanelEvent::Enc; ev.a = k; ev.b = 3; proc->push(ev); }); pump(700, 0); }
    const int now = proc->fx.program();
    check(now > 0 && now != was, "a program chosen on the panel is followed (" + juce::String(was) + " to " + juce::String(now) + ")");
    check(raw("fx1_out", 0, 127) == 127, "with its values");
    ui([&] { proc->play_program(was - 1); });
    check(until(5000, [&] { return proc->fx.program() == was && raw("fx1_out", 0, 127) == 90; }), "and back by a program change");
    ui([&] { proc->removeListener(&host); proc.reset(); });
}

// The macros: a program of five samples whose own offsets differ, two of them near the end of the range.
void run_macros(const juce::String& fw)
{
    std::printf("the macros for all samples\n");
    using Vals = std::vector<std::array<int, 9>>;
    std::unique_ptr<Processor> proc;
    std::unique_ptr<EditorModel> model;
    juce::AudioBuffer<float> b;
    juce::MidiBuffer mb;
    std::vector<float> rec;
    const auto start = [&](const juce::MemoryBlock* project) {
        ui([&] {
            model.reset();
            proc = std::make_unique<Processor>();
            auto s = proc->settings();
            s.fw_folder = fw;
            s.simm = 0;
            proc->set_settings(s, true);
            if (project) proc->setStateInformation(project->getData(), int(project->getSize()));
        });
        check(wait(180000, [&] { return proc->running(); }), project ? "a second plug-in loads the project" : "the machine starts");
        ui([&] { proc->enableAllBuses(); proc->prepareToPlay(44100, 64); model = std::make_unique<EditorModel>(*proc); });
        b.setSize(std::max(proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels()), 64);
    };
    const auto pump = [&](int blocks, const std::function<void(int)>& at = {}) {
        rec.clear();
        for (int k = 0; k < blocks; k++) {
            mb.clear();
            b.clear();
            if (at) at(k);
            proc->processBlock(b, mb);
            rec.insert(rec.end(), b.getReadPointer(0), b.getReadPointer(0) + 64);
            if (k % 8 == 7) juce::Thread::sleep(10);
        }
    };
    const auto until = [&](int ms, const std::function<bool()>& cond) {
        for (const auto end = juce::Time::getMillisecondCounter() + juce::uint32(ms); juce::Time::getMillisecondCounter() < end;) {
            bool ok = false;
            ui([&] { ok = cond(); });
            if (ok) return true;
            pump(8);
        }
        return false;
    };
    const auto set = [&](const char* id, int v) { auto* p = param(*proc, id); p->setValue(p->getValueForText(juce::String(v > 0 && !juce::String(id).startsWith("fx") && juce::String(id) != "prog_level" ? "+" : "") + juce::String(v))); };
    const auto shown = [&](const char* id) { return param(*proc, id)->getText(param(*proc, id)->getValue(), 20); };
    const auto level = [&](size_t a, size_t n) { double s = 0; for (size_t i = a; i < std::min(a + n, rec.size()); i++) s += double(rec[i]) * rec[i]; return std::sqrt(s / double(n)); };
    const auto settled = [&] { pump(8); return until(20000, [&] { return !proc->fx.busy(); }); };
    // what the sampler has, asked over MIDI
    const auto offsets = [&](const std::string& prog) {
        ui([&] { std::lock_guard<std::recursive_mutex> l(model->m); model->programs[prog].entries.clear(); model->programs[prog].name = "?"; model->read_program_again(prog); });
        until(20000, [&] { std::lock_guard<std::recursive_mutex> l(model->m); return model->programs[prog].name != "?"; });
        Vals v;
        std::lock_guard<std::recursive_mutex> l(model->m);
        for (const auto& e : model->programs[prog].entries) { v.emplace_back(); for (int k = 0; k < 9; k++) v.back()[size_t(k)] = int8_t(e.ee[size_t(FxHost::zone_off(k))]); }
        return v;
    };
    const auto same = [&](const Vals& got, const Vals& want, const char* what) {
        juce::String t;
        for (size_t z = 0; z < std::max(got.size(), want.size()); z++) for (size_t k = 0; k < 9; k++)
            if (z >= got.size() || z >= want.size() || got[z][k] != want[z][k]) t << " zone " << int(z) << "/" << int(k) << ": " << (z < got.size() ? got[z][k] : 999) << ", not " << (z < want.size() ? want[z][k] : 999);
        check(t.isEmpty(), what + t);
    };
    const auto plus = [](Vals v, size_t k, int m) { const int max = k == 5 ? 31 : 127; for (auto& z : v) z[k] = std::clamp(z[k] + m, -max, max); return v; };
    const auto read_all = [&] {
        ui([&] { model->read_all(); });
        return until(180000, [&] { std::lock_guard<std::recursive_mutex> l(model->m); if (model->programs.size() < 128) return false; for (const auto& [n, p] : model->programs) if (p.unread) return false; return true; });
    };

    start(nullptr);
    check(read_all(), "the memory read");
    const std::string a = "010";
    ui([&] { model->select_program(a); proc->play_program(9); });
    size_t n = 0;
    for (const char* s : {"saw up", "square", "triangle", "pulse 1", "pulse 2"}) { ui([&] { model->link(a, s, 16, true); }); n++; until(30000, [&] { std::lock_guard<std::recursive_mutex> l(model->m); return model->programs[a].entries.size() == n; }); }
    check(until(10000, [&] { return proc->fx.program() == 10; }), "a program of five samples is played");
    const auto own = [&](int z, int k, int v) { for (const auto& e : ed::easy_params()) if (e.p4 == FxHost::zone_p4(k)) model->set_easy(a, z, e, v); };
    ui([&] { own(1, 4, -10); own(2, 4, 20); own(3, 4, -100); own(4, 4, 110); own(1, 0, -30); own(2, 5, 25); own(3, 8, 12); });
    pump(1200);
    const Vals orig = offsets(a);
    check(orig.size() == 5 && orig[3][4] == -100 && orig[4][4] == 110 && orig[2][5] == 25, "with offsets of their own");
    const Vals other = offsets("001");

    set("macro_cutoff", 40);
    check(settled(), "cutoff macro at +40");
    Vals now = plus(orig, 4, 40);
    same(offsets(a), now, "is added to each sample's own offset, up to the limit");
    for (int v = 40; v >= -127; v -= 3) { set("macro_cutoff", v); pump(4); }
    set("macro_cutoff", -127);
    settled();
    same(offsets(a), plus(orig, 4, -127), "all the way down");
    set("macro_cutoff", 0);
    settled();
    same(offsets(a), orig, "back at 0 every sample has its own offset again, also those that were at the limit");

    // an edit while a macro is up
    set("macro_cutoff", 20);
    settled();
    ui([&] { own(1, 4, 50); });
    pump(700);
    now = plus(orig, 4, 20);
    now[1][4] = 50;
    same(offsets(a), now, "a sample's offset set in the editor meanwhile stays as set");
    set("macro_cutoff", 0);
    settled();
    now = orig;
    now[1][4] = 30;
    same(offsets(a), now, "and is its own offset without the macro");
    ui([&] { own(1, 4, -10); });
    pump(700);

    // heard on a held note
    const auto note = [&](bool on) { mb.addEvent(juce::MidiMessage(on ? 0x90 : 0x80, 60, 110), 0); };
    pump(1200, [&](int k) { if (k == 0) note(true); if (k == 600) set("macro_level", -100); if (k == 1190) note(false); });
    check(level(400 * 64, 9600) > 0.02 && level(1000 * 64, 9600) < level(400 * 64, 9600) / 5, "level macro on a held note: " + juce::String(level(400 * 64, 9600), 3) + " to " + juce::String(level(1000 * 64, 9600), 3));
    set("macro_level", 0);
    settled();
    pump(1200, [&](int k) { if (k == 0) note(true); if (k == 600) set("prog_level", 20); if (k == 1190) note(false); });
    check(level(400 * 64, 9600) > 0.02 && level(1000 * 64, 9600) < level(400 * 64, 9600) / 5, "and the program's level: " + juce::String(level(400 * 64, 9600), 3) + " to " + juce::String(level(1000 * 64, 9600), 3));
    set("prog_level", 127);
    settled();

    // how late a note is under a lot of automation (all macros and an effect moving), to one without
    const auto lateness = [&](bool busy) {
        double sum = 0, worst = 0;
        for (int i = 0; i < 12; i++) {
            const int at = 150 + i * 7;
            pump(520, [&](int k) {
                if (busy && k % 4 == 0 && k < 400) for (int j = 0; j < 9; j++) { static const char* const id[9] = {"macro_pan", "macro_fine", "macro_coarse", "macro_reso", "macro_decay", "macro_release", "lfo_tempo", "fx1_pan", "fx1_out"}; auto* p = param(*proc, id[j]); p->setValue(0.5f + 0.3f * float(std::sin(k * 0.05 + j))); }
                if (k == at) note(true);
                if (k == at + 80) note(false);
            });
            size_t t = size_t(at) * 64;
            while (t < rec.size() && std::fabs(rec[t]) < 0.002f) t++;
            const double ms = double(t - size_t(at) * 64) / 44.1;
            sum += ms / 12;
            worst = std::max(worst, ms);
        }
        return std::pair{sum, worst};
    };
    const auto quiet = lateness(false);
    const auto busy = lateness(true);
    check(busy.first < quiet.first + 20 && busy.second < quiet.first + 30, "notes under 9 moving curves: " + juce::String(busy.first, 1) + " ms on average, " + juce::String(busy.second, 1) + " at most (without: " + juce::String(quiet.first, 1) + ", " + juce::String(quiet.second, 1) + ")");
    for (const char* id : {"macro_pan", "macro_fine", "macro_coarse", "macro_reso", "macro_decay", "macro_release"}) set(id, 0);
    settled();
    same(offsets(a), orig, "after it, with the macros at 0, nothing is left of it");

    // a sweep of a macro and an effect together: both get on
    const auto t0 = proc->fx.busy();
    int k_done = 0;
    pump(1200, [&](int k) { if (k < 400 && k % 4 == 0) { set("macro_cutoff", k / 4); set("fx1_out", k / 4); } if (k > 400 && !k_done && !proc->fx.busy()) k_done = k - 396; });
    check(!t0 && k_done > 0 && k_done < 200 && shown("fx1_out") == "99", "a macro and an effect moving together, both there " + juce::String(k_done * 64 / 44.1, 0) + " ms after the end");
    set("macro_cutoff", 0);
    settled();

    // the panel used in the middle of a curve: no change goes elsewhere
    const auto push = [&](int kind, int c, int d) { ui([&] { PanelEvent ev{}; ev.kind = decltype(ev.kind)(kind); ev.a = c; ev.b = d; proc->push(ev); }); };
    pump(1600, [&](int k) {
        if (k % 4 == 0) set("macro_cutoff", k * 3 % 100 - 50);
        if (k % 200 == 50) push(PanelEvent::Key, 8 + k / 200 % 3, 1);
        if (k % 200 == 100) push(PanelEvent::Key, 8 + k / 200 % 3, 0);
    });
    push(PanelEvent::Key, 9, 1); pump(100); push(PanelEvent::Key, 9, 0); pump(300);
    ui([&] { proc->play_program(9); });
    until(5000, [&] { return proc->fx.program() == 10; });
    pump(200);
    set("macro_cutoff", 7);
    settled();
    same(offsets(a), plus(orig, 4, 7), "keys pressed on the panel during a curve: the program is right");
    same(offsets("001"), other, "and another program untouched");

    // other program and back; a sample taken out
    ui([&] { proc->play_program(0); });
    check(until(5000, [&] { return proc->fx.program() == 1 && shown("macro_cutoff") == "0"; }), "another program has its own macros");
    ui([&] { proc->play_program(9); });
    check(until(5000, [&] { return proc->fx.program() == 10 && shown("macro_cutoff") == "+7"; }), "and back");
    ui([&] { model->link(a, "square", 16, false); });
    until(30000, [&] { std::lock_guard<std::recursive_mutex> l(model->m); return model->programs[a].entries.size() == 4; });
    pump(300);
    Vals four = orig;
    four.erase(four.begin() + 1);
    set("macro_cutoff", 30);
    settled();
    same(offsets(a), plus(four, 4, 30), "one sample taken out: the others keep their own offsets");

    // the project
    juce::MemoryBlock project;
    ui([&] { proc->getStateInformation(project); });
    start(&project);
    check(until(10000, [&] { return proc->fx.program() == 10 && shown("macro_cutoff") == "+30"; }), "with the macro where it was: " + shown("macro_cutoff"));
    pump(300);
    set("macro_cutoff", 0);
    settled();
    same(offsets(a), four, "and at 0 the samples' own offsets, from before the project was saved");
    ui([&] { model.reset(); proc.reset(); });
}

}  // namespace

int main()
{
    const juce::File temp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("aseries_fx_automation_test_" + juce::String(juce::Random::getSystemRandom().nextInt64()));
    temp.createDirectory();
    set_env("ASERIES_SETTINGS_DIR", temp.getFullPathName().toRawUTF8());
    const juce::String fw = juce::SystemStats::getEnvironmentVariable("ASERIES_TEST_FW", {});
    {
        juce::ScopedJuceInitialiser_GUI init;
        std::atomic<bool> done{false};
        std::thread t([&] {
            run_list();
            if (fw.isNotEmpty()) { run_live(fw); run_macros(fw); }
            done = true;
#if !JUCE_MAC
            juce::MessageManager::getInstance()->stopDispatchLoop();
#endif
        });
#if JUCE_MAC
        while (!done) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);   // (no NSApplication here, which JUCE's loop needs)
#else
        juce::MessageManager::getInstance()->runDispatchLoop();
#endif
        t.join();
    }
    temp.deleteRecursively();
    if (fails) { std::fprintf(stderr, "fx_automation: %d FAILED\n", fails); return 1; }
    std::printf("fx_automation: ok\n");
    return 0;
}
