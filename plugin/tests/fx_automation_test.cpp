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
        check(p.getParameters().size() == 128 && ids.size() == 128 && names.size() == 128, "128 parameters, each with its own id and name");
        for (const char* id : {"fx1_on", "fx1_in", "fx1_out", "fx1_pan", "fx1_width", "fx1_1", "fx6_16", "input_l", "input_r"}) check(ids.count(id) != 0, juce::String("the id ") + id + " (projects keep it)");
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
            if (fw.isNotEmpty()) run_live(fw);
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
