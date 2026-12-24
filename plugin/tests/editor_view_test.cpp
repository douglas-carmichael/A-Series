// editor_view_test: the editor's window without a host.  First on a made-up memory: every parameter has a control, a change goes to every
// selected zone and undo takes it back.  Then, when ASERIES_TEST_FW names a folder with the firmware, on the emulated sampler: files
// imported, edits made, and the sampler's memory read again to see that they arrived.  ASERIES_TEST_SHOTS: a folder for pictures.
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <set>
#include <thread>

#include "EditorModel.h"
#include "EditorView.h"
#include "EditorViews.h"
#include "PluginProcessor.h"
#include "EditorTheme.h"
#include "PluginEditor.h"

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
        juce::Thread::sleep(std::getenv("ASERIES_TEST_LCD") ? 5 : 40);
    }
}

juce::String shots;
void shot(EditorView& v, const juce::String& name)
{
    if (shots.isEmpty()) return;
    juce::Thread::sleep(120);
    ui([&] {
        const auto img = v.createComponentSnapshot(v.getLocalBounds(), true, 1.5f);
        const juce::File f = juce::File(shots).getChildFile(name + ".png");
        f.deleteFile();
        juce::FileOutputStream os(f);
        juce::PNGImageFormat().writeImageToStream(img, os);
    });
}

const SampleParam& sp(const char* label) { for (const auto& p : ed::sample_params()) if (juce::String(p.label) == label) return p; std::abort(); }
void put(std::vector<uint8_t>& b, const char* label, int v)
{
    const auto& p = sp(label);
    for (int i = 0; i < p.size; i++) b[size_t(p.off + i)] = uint8_t(v >> (8 * (p.size - 1 - i)));
}

void made_up(EditorModel& m)
{
    std::lock_guard<std::recursive_mutex> l(m.m);
    auto& pg = m.programs["001"];
    pg.name = "GRANDPNO";
    m.programs["002"].name = "DRUMS";
    for (int i = 3; i <= 128; i++) m.programs[juce::String(i).paddedLeft('0', 3).toStdString()].empty = true;
    static const char* const names[] = {"PIANO C1", "PIANO C2", "PIANO C3 soft", "PIANO C3 hard", "PIANO C4", "PIANO C5"};
    static const int r[6][5] = {{0, 41, 0, 127, 36}, {42, 53, 0, 127, 48}, {54, 65, 0, 79, 60}, {54, 65, 80, 127, 60}, {66, 77, 0, 127, 72}, {78, 127, 0, 127, 84}};
    for (int i = 0; i < 6; i++) {
        auto& s = m.samples[names[i]];
        s.block.assign(224, 0);
        s.wave = s.wave_r = "";
        s.wave = names[i];
        put(s.block, "Key low", r[i][0]); put(s.block, "Key high", r[i][1]); put(s.block, "Velocity low", r[i][2]); put(s.block, "Velocity high", r[i][3]); put(s.block, "Root key", r[i][4]);
        put(s.block, "Level", 100); put(s.block, "Cutoff", 70); put(s.block, "Filter type", 1); put(s.block, "Resonance / width", 12);
        put(s.block, "AEG attack rate", 110); put(s.block, "AEG decay rate", 40); put(s.block, "AEG release rate", 60); put(s.block, "AEG sustain level", 80);
        put(s.block, "Loop mode", 1); put(s.block, "Start", 200); put(s.block, "End", 60000); put(s.block, "Loop start", 30000); put(s.block, "Loop end", 52000); put(s.block, "Sampling rate", 44100);
        EditorModel::Entry e;
        e.name = names[i];
        e.ee.assign(56, 0);
        for (const auto& x : ed::easy_params()) {
            const juce::String t = x.label;
            if (t.contains("high")) e.ee[size_t(x.off)] = 127;
            if (x.min == -1) e.ee[size_t(x.off)] = 0xFF;   // as the sample
            if (t == "MIDI control") e.ee[size_t(x.off)] = 1;
        }
        pg.entries.push_back(e);
        m.objects.push_back({16, names[i]});
        auto w = std::make_shared<std::vector<int16_t>>(size_t(66150));
        for (size_t k = 0; k < w->size(); k++) (*w)[k] = int16_t(24000 * std::exp(-double(k) / 30000) * std::sin(double(k) * 0.03 * (1 + i)) * (0.6 + 0.4 * std::sin(double(k) * 0.0007)));
        m.waves[names[i]] = w;
    }
    auto& pp = m.pparams["001"];
    for (const auto& q : ed::prog_params()) pp.v[EditorModel::pkey({1, q.p2, q.p3, q.p4, 0, 0})] = std::clamp(q.p2 == 21 ? 1 : (q.min + q.max) / 2, q.min, q.max);
    const auto& order = ed::fx_order();
    for (int e = 0; e < 6; e++) {
        for (const auto& c : ed::fx_common()) pp.v[EditorModel::pkey({1, 21, e, c.p4, 0, 0})] = std::clamp(c.p4 == 0 ? e % 2 : 90, c.min, c.max);
        pp.v[EditorModel::pkey({1, 21, e, 4, 0, 0})] = order[size_t(1 + e * 9)];
        const auto& t = ed::fx_type(order[size_t(1 + e * 9)]);
        std::vector<int> v;
        for (int k = 0; k < t.count; k++) v.push_back((ed::fx_param(t, k).min + ed::fx_param(t, k).max) / 2);
        pp.fx.push_back(v);
        pp.fx_have.push_back(std::vector<bool>(v.size(), true));
    }
    m.prog = "001";
    m.sel = {names[2], 2};
}

int value(EditorModel& m, const std::string& s, const char* label) { std::lock_guard<std::recursive_mutex> l(m.m); return m.samples.count(s) ? EditorModel::read_param(sp(label), m.samples[s].block) : -99999; }

template <class T> T* find(juce::Component& c)
{
    for (auto* x : c.getChildren()) { if (auto* t = dynamic_cast<T*>(x)) return t; if (auto* t = find<T>(*x)) return t; }
    return nullptr;
}
void drag(juce::Component& c, juce::Point<float> a, juce::Point<float> b, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    const auto now = juce::Time::getCurrentTime();
    const auto ev = [&](juce::Point<float> p, bool moved) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, mods, 0, 0, 0, 0, 0, &c, &c, now, a, now, 1, moved); };
    c.mouseDown(ev(a, false));
    if (b != a) for (int i = 1; i <= 10; i++) c.mouseDrag(ev(a + (b - a) * (float(i) / 10), true));
    c.mouseUp(ev(b, b != a));
}
void run_mouse(EditorView& view, EditorModel& m)
{
    ui([&] { view.setSize(1280, 820); view.show("Keymap", "Mapping"); view.select_zones(4, 1); });
    ui([&] {
        auto& map = *find<MapView>(view);
        const auto r = map.zone_rect(4);              // PIANO C4, 66-77
        const float key = r.getWidth() / 12;
        drag(map, {r.getX(), r.getCentreY()}, {r.getX() - 3 * key, r.getCentreY()});
    });
    check(value(m, "PIANO C4", "Key low") == 63 && value(m, "PIANO C4", "Key high") == 77 && value(m, "PIANO C4", "Root key") == 72, "a zone's left edge dragged");
    ui([&] { view.undo(); });
    check(value(m, "PIANO C4", "Key low") == 66, "undone");
    ui([&] {
        auto& map = *find<MapView>(view);
        const auto r = map.zone_rect(4);
        drag(map, r.getCentre(), r.getCentre().translated(2 * r.getWidth() / 12, 3));
    });
    check(value(m, "PIANO C4", "Key low") == 68 && value(m, "PIANO C4", "Key high") == 79 && value(m, "PIANO C4", "Root key") == 74 && value(m, "PIANO C4", "Velocity low") == 0, "a zone moved, its root with it");
    ui([&] { view.undo(); });
    // the hard layer's lower edge up, then two zones (a click, a shift-click) moved together to the end of the keyboard
    ui([&] {
        view.select_zones(3, 1);
        auto& map = *find<MapView>(view);
        const auto r = map.zone_rect(3);
        drag(map, {r.getX() + 12, r.getBottom()}, {r.getX() + 12, r.getBottom() - 10 * float(map.getHeight()) / 128});
    });
    check(value(m, "PIANO C3 hard", "Velocity low") == 90, "a velocity edge dragged");
    ui([&] { view.undo(); });
    ui([&] {
        auto& map = *find<MapView>(view);
        drag(map, map.zone_rect(0).getCentre(), map.zone_rect(0).getCentre());
        drag(map, map.zone_rect(1).getCentre(), map.zone_rect(1).getCentre(), juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
        const auto c = map.zone_rect(1).getCentre();
        drag(map, c, c.translated(-300, 0));
    });
    check(value(m, "PIANO C2", "Key low") == 42 && value(m, "PIANO C1", "Key low") == 0, "zones moved together stop where the first one ends the keyboard");
    ui([&] {
        view.show("Waveform", "Wave");
        view.select_zones(3, 1);
        auto& w = *find<WaveView>(view);
        const float width = float(w.getWidth()) - 190, y = 34 + 30;   // (the bar above, the loop's join at the right)
        drag(w, {width * 200 / 66150, y}, {width * 10000 / 66150, y});
    });
    const int st = value(m, "PIANO C3 hard", "Start");
    check(std::abs(st - 10000) < 400, "the start marker dragged (" + juce::String(st) + ")");
    ui([&] {
        auto& w = *find<WaveView>(view);
        const float width = float(w.getWidth()) - 190, y = float(w.getHeight()) - 26 - 8;
        drag(w, {width * 30500 / 66150, y}, {width * 1000 / 66150, y});
    });
    check(value(m, "PIANO C3 hard", "Loop start") == st, "the loop start stops at the start");
    ui([&] { view.undo(); view.undo(); });
}

// every EASY EDIT setting of the first zone changed on the page, and the program dumped again from the sampler
void easy_edit(EditorView& view, EditorModel& m, const std::string& prog)
{
    std::vector<uint8_t> was;
    int idx = -1;
    ui([&] {
        view.select_zones(0, 1);
        view.show("Keymap", "Easy Edit");
        idx = m.zones(prog)[0].idx;
        was = m.programs[prog].entries[size_t(idx)].ee;
    });
    const auto want = [](const EasyParam& e) {
        switch (e.p4) {
        case 8: return 30; case 7: return 90; case 11: return 10; case 10: return 100;   // the limits
        case 12: case 13: case 14: case 21: case 23: return 1;
        case 25: return 0;
        case 2: return 5; case 16: return 3;
        default: return e.max / 2 * (e.p4 & 1 ? -1 : 1);
        }
    };
    const auto again = [&] {                             // the block as the sampler has it
        juce::Thread::sleep(3000);                       // (the changes still going out)
        ui([&] { auto& ee = m.programs[prog].entries[size_t(idx)].ee; std::fill(ee.begin() + 21, ee.end(), uint8_t(0xAA)); m.select_program(prog); });
        std::vector<uint8_t> ee;
        wait(60000, [&] { ee = m.programs[prog].entries[size_t(idx)].ee; return ee.size() == 56 && ee[55] != 0xAA; });
        ui([&] { view.select_zones(0, 1); });
        return ee;
    };
    ui([&] { for (const auto& e : ed::easy_params()) view.set_shown(e.label, want(e)); });
    auto now = again();
    juce::StringArray wrong;
    for (const auto& e : ed::easy_params()) if (ed::easy_decode(e, now[size_t(e.off)]) != want(e)) wrong.add(juce::String(e.label) + " " + juce::String(ed::easy_decode(e, now[size_t(e.off)])));
    check(wrong.isEmpty(), "every Easy Edit setting arrived" + (wrong.isEmpty() ? juce::String() : " but " + wrong.joinIntoString(", ")));
    std::set<int> mine;
    for (const auto& e : ed::easy_params()) mine.insert(e.off);
    juce::StringArray other;
    for (int i = 0; i < 56; i++) if (!mine.count(i) && was.size() == 56 && now[size_t(i)] != was[size_t(i)]) other.add(juce::String(i));
    check(other.isEmpty() && (now[35] & 0xC0) == (was[35] & 0xC0), "nothing else in the block changed " + other.joinIntoString(", "));
    ui([&] { for (const auto& e : ed::easy_params()) if (e.min == -1) view.set_shown(e.label, -1); });
    now = again();
    bool smp = true;
    for (const auto& e : ed::easy_params()) if (e.min == -1) smp = smp && ed::easy_decode(e, now[size_t(e.off)]) == -1;
    check(smp, "set back to the sample's own");
}

void run_made_up()
{
    std::printf("on a made-up memory\n");
    std::unique_ptr<Processor> proc;
    std::unique_ptr<EditorView> view;
    ui([&] {
        proc = std::make_unique<Processor>();
        if (const char* t = std::getenv("ASERIES_TEST_THEME")) theme_choice::set(th::THEMES[std::atoi(t) % th::NTHEMES].name, {});
        view = std::make_unique<EditorView>(*proc);
        view->setSize(1280, 820);
    });
    shot(*view, "00 nothing read");
    auto& m = view->model();
    ui([&] { made_up(m); m.on_change(); });
    for (const auto& pg : EditorView::pages()) {
        juce::StringArray have;
        ui([&] { view->show("Keymap", pg); have = view->shown_params(); });
        shot(*view, "page " + pg);
        static const std::map<juce::String, const char*> group = {{"Mapping", "Mapping"}, {"Pitch", "Pitch"}, {"Filter", "Filter"}, {"Amplitude", "Amplitude"}, {"LFO", "LFO"}, {"Wave", "Wave"}, {"Output", "Output"}, {"Controls", "Controls"}};
        if (const auto it = group.find(pg); it != group.end()) {
            juce::StringArray missing;
            for (const auto& p : ed::sample_params()) if (juce::String(p.group) == it->second && !have.contains(p.label)) missing.add(p.label);
            check(missing.isEmpty(), pg + ": a control for every parameter" + (missing.isEmpty() ? "" : " but " + missing.joinIntoString(", ")));
            juce::StringArray twice = have;
            twice.removeDuplicates(false);
            check(twice.size() == have.size(), pg + ": no parameter twice");
        } else if (pg == "Easy Edit") {
            juce::StringArray want;
            for (const auto& p : ed::easy_params()) want.add(p.label);
            check(have.size() == want.size() && std::all_of(want.begin(), want.end(), [&](const auto& l) { return have.contains(l); }), "Easy Edit: a control for every setting, once");
        } else check(!have.isEmpty() || pg == "MIDI", pg + ": has controls");
    }
    juce::StringArray groups;
    for (const auto& p : ed::sample_params()) groups.addIfNotAlreadyThere(p.group);
    check(groups.size() == 8, "every group of sample parameters has a page (" + groups.joinIntoString(", ") + ")");

    ui([&] { view->show("Keymap", "Filter"); view->select_zones(0, 3); });
    shot(*view, "three zones");
    // the themes: the editor follows the choice (its timer), and the page keeps its controls
    const juce::File themes = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("a5k-themes", {});
    themes.createDirectory();
    themes.getChildFile("Red.a5ktheme").replaceWithText("base = Modern\ncontrols = sliders\nsample = #FF0000\nfilter = #00ff00 ; a comment\n");
    themes.getChildFile("Broken.a5ktheme").replaceWithText("base = Nothing\ntabs = round\ntext = red\nsize = 3\njunk\n");
    const juce::String first = theme_choice::name(), folder = theme_choice::folder();
    for (const juce::String t : {"Bauhaus Dark", "Modern", "Red", "Broken", "Gone", "Bauhaus Light"}) {
        juce::StringArray before, after;
        ui([&] { before = view->shown_params(); theme_choice::set(t, themes.getFullPathName()); });
        juce::Thread::sleep(200);
        ui([&] { after = view->shown_params(); });
        check(after == before, t + ": the page unchanged");
        bool accents = false;                          // (the tabs made with the view take the new theme's colours)
        ui([&] {
            for (auto* c : view->getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*>(c); b && b->getButtonText() == "Keymap")
                    accents = juce::int64(b->getProperties()["accent"]) == juce::int64(th::SAMPLE.getARGB());
        });
        check(accents, t + ": the tabs' colour");
        if (t == "Red") check(th::active.name == "Red" && !th::active.knobs && th::active.underline_tabs && th::SAMPLE == juce::Colour(0xFFFF0000) && th::MAP_SAMPLE == th::SAMPLE
                                  && th::FILTER == juce::Colour(0xFF00FF00), "a theme file: its base, its choices, its colours");
        shot(*view, "three zones " + t);
    }
    ui([&] {
        check(th::theme_names(themes) == juce::StringArray{"Bauhaus Light", "Bauhaus Dark", "Modern", "Broken", "Red"}, "the themes: built in, then the folder's");
        check(th::use_theme("Broken", themes).size() == 5, "what a theme file has wrong is told");
        th::use_theme("Red", themes);
        themes.getChildFile("Again.a5ktheme").replaceWithText(th::theme_text());
        const juce::Colour sample = th::SAMPLE, bar = th::BAR;
        check(th::use_theme("Again", themes).isEmpty() && th::SAMPLE == sample && th::BAR == bar && !th::active.knobs, "a theme written out reads back the same");
        SettingsPanel panel(*proc);
        theme_choice::set("Red", themes.getFullPathName());
        panel.setSize(SettingsPanel::kWidth, 2000);
        panel.load();
        panel.setSize(SettingsPanel::kWidth, panel.content_height());
        auto* box = [&]() -> juce::ComboBox* {
            std::function<juce::Component*(juce::Component&)> find = [&](juce::Component& c) -> juce::Component* {
                if (c.getComponentID() == "theme") return &c;
                for (auto* k : c.getChildren()) if (auto* r = find(*k)) return r;
                return nullptr;
            };
            return dynamic_cast<juce::ComboBox*>(find(panel));
        }();
        check(box && box->getText() == "Red" && box->getNumItems() == 6, "Settings lists the themes and shows the chosen one");
        if (const char* d = std::getenv("ASERIES_TEST_SHOTS")) {
            juce::PNGImageFormat png;
            juce::File f = juce::File(d).getChildFile("settings.png");
            f.deleteFile();
            juce::FileOutputStream o(f);
            png.writeImageToStream(panel.createComponentSnapshot(panel.getLocalBounds()), o);
        }
        theme_choice::set(first, folder);
    });
    juce::Thread::sleep(200);
    themes.deleteRecursively();
    bool set = false;
    ui([&] { set = view->set_shown("Cutoff", 33); });
    check(set && value(m, "PIANO C1", "Cutoff") == 33 && value(m, "PIANO C2", "Cutoff") == 33 && value(m, "PIANO C3 soft", "Cutoff") == 33 && value(m, "PIANO C4", "Cutoff") == 70, "a change goes to the selected zones only");
    ui([&] { view->undo(); });
    check(value(m, "PIANO C1", "Cutoff") == 70 && value(m, "PIANO C3 soft", "Cutoff") == 70, "undo takes it back on all of them");
    ui([&] { view->redo(); });
    check(value(m, "PIANO C2", "Cutoff") == 33, "redo");
    ui([&] { view->show("Keymap", "Mapping"); view->select_zones(1, 1); view->set_shown("Key low", 90); });
    check(value(m, "PIANO C2", "Key low") == value(m, "PIANO C2", "Key high"), "the low key stops at the high one");
    ui([&] { view->undo(); });
    check(value(m, "PIANO C2", "Key low") == 42 && value(m, "PIANO C2", "Key high") == 53, "undo a range");
    for (const int w : {1280, 980})
        for (const auto& pg : EditorView::pages()) {
            juce::String over;
            ui([&] {
                view->setSize(w, 820);
                view->show("Keymap", pg);
                std::vector<juce::Component*> b;
                for (auto* c : view->getChildren()) if (c->isVisible() && dynamic_cast<juce::Button*>(c)) b.push_back(c);
                for (size_t i = 0; i < b.size(); i++) for (size_t j = i + 1; j < b.size(); j++)
                    if (b[i]->getBounds().intersects(b[j]->getBounds())) over << dynamic_cast<juce::Button*>(b[i])->getButtonText() << " / " << dynamic_cast<juce::Button*>(b[j])->getButtonText() << " ";
            });
            if (over.isNotEmpty()) check(false, pg + ", " + juce::String(w) + " wide: buttons overlap: " + over);
        }
    run_mouse(*view, m);
    // a page kept in a file and put on other zones; what belongs to the zone alone stays
    {
        const juce::File f = juce::File::createTempFile(".txt");
        std::string err;
        bool saved = false, loaded = false;
        int cut = 0, key = 0;
        ui([&] {
            view->select_zones(0, 1);
            view->show("Keymap", "Filter");
            view->set_shown("Cutoff", 21);
            cut = value(m, "PIANO C2", "Cutoff");
            saved = m.save_page_file(m.zones(m.prog)[0], "Filter", f, err);
            view->select_zones(1, 1);
            view->show("Keymap", "Amplitude");
            loaded = view->load_page(f);
        });
        check(saved && loaded && cut != 21 && value(m, "PIANO C2", "Cutoff") == 21, "a page saved in a file and loaded onto another zone (" + juce::String(cut) + " to " + juce::String(value(m, "PIANO C2", "Cutoff")) + ")");
        ui([&] { view->undo(); });
        check(value(m, "PIANO C2", "Cutoff") == cut, "loading a page is one step to undo");
        ui([&] {
            view->select_zones(0, 1);
            saved = m.save_page_file(m.zones(m.prog)[0], "Mapping", f, err);
            view->select_zones(1, 1);
            key = value(m, "PIANO C2", "Key low");
            loaded = view->load_page(f);
        });
        check(saved && loaded && value(m, "PIANO C2", "Key low") == key, "a Mapping page leaves the key range");
        ui([&] { view->undo(); f.replaceWithText("not a page"); loaded = view->load_page(f); });
        check(!loaded, "another file is refused");
        f.deleteFile();
    }
    ui([&] { view->show("Waveform", "Wave"); view->select_zones(3, 1); });
    shot(*view, "waveform");
    ui([&] { view->show("Zones", "Amplitude"); });
    shot(*view, "zone list");
    ui([&] { view->setSize(980, 620); view->show("Keymap", "Filter"); });
    shot(*view, "smallest");
    ui([&] { view->show("Waveform", ""); });
    shot(*view, "smallest waveform");
    ui([&] { view->setSize(1900, 1200); view->show("Keymap", "Effects"); });
    shot(*view, "large");
    ui([&] { view.reset(); proc.reset(); });
}

juce::File wav(const juce::File& dir, const juce::String& name, double hz, int hits, int seconds = 1)
{
    const int n = 44100 * seconds;
    juce::MemoryOutputStream o;
    o << "RIFF"; o.writeInt(36 + n * 2); o << "WAVEfmt "; o.writeInt(16); o.writeShort(1); o.writeShort(1); o.writeInt(44100); o.writeInt(88200); o.writeShort(2); o.writeShort(16); o << "data"; o.writeInt(n * 2);
    for (int i = 0; i < n; i++) {
        const double t = hits ? double(i % (n / hits)) / 44100 : double(i) / 44100;
        o.writeShort(short(26000 * std::exp(-t * (hits ? 25 : 1.5)) * std::sin(6.283185307 * hz * t)));
    }
    const auto f = dir.getChildFile(name + ".wav");
    f.replaceWithData(o.getData(), o.getDataSize());
    return f;
}

// the sampler's own display, for a look at what a key script met
void lcd_shot(Processor& p, const juce::String& name)
{
    if (shots.isEmpty()) return;
    PanelOut o;
    p.pull(o, 0);
    juce::Image img(juce::Image::RGB, 960, 240, true);
    for (int y = 0; y < 240; y++) for (int x = 0; x < 960; x++) img.setPixelAt(x, y, o.lcd[size_t(y / 3 * 320 + x / 3)] ? juce::Colours::black : juce::Colours::palegreen);
    const juce::File f = juce::File(shots).getChildFile(name + ".png");
    f.deleteFile();
    juce::FileOutputStream os(f);
    juce::PNGImageFormat().writeImageToStream(img, os);
}

void run_live(const juce::File& dir, const juce::String& fw)
{
    std::printf("on the emulated sampler\n");
    std::unique_ptr<Processor> proc;
    std::unique_ptr<EditorView> view;
    bool busy = false;
    juce::String text;
    juce::uint32 since = 0;
    ui([&] {
        proc = std::make_unique<Processor>();
        if (const char* t = std::getenv("ASERIES_TEST_THEME")) theme_choice::set(th::THEMES[std::atoi(t) % th::NTHEMES].name, {});
        auto s = proc->settings();
        s.fw_folder = fw;
        s.simm = 32;
        proc->set_settings(s, true);
        view = std::make_unique<EditorView>(*proc);
        view->setSize(1280, 820);
        auto& m = view->model();
        m.on_status = [&, old = m.on_status](const juce::String& t, bool b) { text = t; busy = b; since = juce::Time::getMillisecondCounter(); if (t.isNotEmpty()) std::printf("       %s\n", t.toRawUTF8()); old(t, b); };
    });
    auto& m = view->model();
    const auto settle = [&](int ms) { juce::Thread::sleep(300); return wait(ms, [&] { return !busy && juce::Time::getMillisecondCounter() - since > 1500; }); };
    const bool up = wait(180000, [&] { return proc->running() || proc->status() == Processor::Status::Failed; }) && proc->running();
    check(up, "the machine starts");
    if (up) {
        ui([&] { m.read_all(); });
        check(wait(180000, [&] { return !m.programs.empty(); }) && settle(180000), "memory read");
        const auto files = std::vector<juce::File>{wav(dir, "TONE C2", 130.8, 0), wav(dir, "TONE C3", 261.6, 0), wav(dir, "TONE C4", 523.3, 0, juce::jmax(5, juce::SystemStats::getEnvironmentVariable("ASERIES_TEST_SECONDS", "5").getIntValue())), wav(dir, "BEAT", 180, 4)};
        ui([&] { m.import_files(files, m.prog, 48); });
        std::vector<uint8_t> last;
        int frame = 0;
        const bool in = wait(60000, [&] {
            if (std::getenv("ASERIES_TEST_LCD")) {        // (every change of the display while the key script runs)
                PanelOut o;
                proc->pull(o, 0);
                if (o.lcd != last && frame < 60) { last = o.lcd; lcd_shot(*proc, "lcd " + juce::String(frame++).paddedLeft('0', 2)); }
            } return m.zones(m.prog).size() >= 4 || (!busy && text.contains("sampler")); });
        lcd_shot(*proc, "lcd after import");
        check(in && settle(120000) && m.zones(m.prog).size() >= 4, "four files imported into the program");
        std::vector<std::string> names;
        ui([&] { for (const auto& z : m.zones(m.prog)) names.push_back(z.sample); view->select_zones(0, 4); view->show("Keymap", "Filter"); });
        shot(*view, "live 1 imported");
        if (names.size() >= 4) {
            const int level0 = value(m, names[1], "Level");
            // a knob dragged over four zones, a range, a level that is undone
            ui([&] { for (int v = 100; v >= 40; v--) view->set_shown("Cutoff", v); view->show("", "Amplitude"); view->select_zones(1, 1); view->set_shown("Level", 55); });
            ui([&] { view->undo(); view->show("", "Mapping"); view->set_shown("Key high", 70); view->set_shown("Key low", 50); view->show("", "Program"); });
            check(wait(60000, [&] { return m.pparams.count(m.prog) != 0; }), "program settings read");
            settle(60000);
            ui([&] { view->show("", "Program"); view->set_shown("Program level", 77); view->show("", "Effects"); });
            settle(60000);
            shot(*view, "live 2 effects");
            const std::string prog = m.prog;
            ui([&] { m.read_all(); });
            juce::Thread::sleep(1500);
            settle(180000);
            ui([&] { if (m.prog != prog) m.select_program(prog); });
            settle(60000);
            check(wait(60000, [&] { return m.samples.count(names[3]) != 0; }), "memory read again");
            bool all = true;
            for (int i = 0; i < 4; i++) all = all && value(m, names[size_t(i)], "Cutoff") == 40;
            check(all, "the cutoff arrived in all four samples");
            check(value(m, names[1], "Level") == level0, "the undone level is back in the sampler");
            check(value(m, names[1], "Key high") == 70 && value(m, names[1], "Key low") == 50, "the key range arrived");
            ui([&] { view->show("", "Program"); });
            check(wait(60000, [&] { return m.pparams.count(prog) && m.pparams[prog].v.count(EditorModel::pkey({1, 0, 0, 0, 0, 0})) + m.pparams[prog].v.size() > 0; }), "program settings read again");
            settle(60000);
            int level = -1;
            for (const auto& q : ed::prog_params()) if (juce::String(q.label) == "Program level") { std::lock_guard<std::recursive_mutex> l(m.m); const auto& v = m.pparams[prog].v; const auto it = v.find(EditorModel::pkey({1, q.p2, q.p3, q.p4, 0, 0})); if (it != v.end()) level = it->second; }
            check(level == 77, "the program's level arrived (" + juce::String(level) + ")");
            easy_edit(*view, m, prog);
            const auto t0 = juce::Time::getMillisecondCounter();
            check(wait(120000, [&] { for (const auto& [n, p] : m.programs) if (p.unread) return false; return true; }), "the other programs read in the background");
            std::printf("       (%.1f s more)\n", double(juce::Time::getMillisecondCounter() - t0) / 1000);

            const auto beat = std::find_if(names.begin(), names.end(), [](const std::string& s) { return s.find("BEAT") != std::string::npos; });
            ui([&] { view->select_zones(int(beat - names.begin()), 1); view->show("Waveform", "Wave"); });
            check(beat != names.end() && wait(90000, [&] { return m.samples.count(*beat) && m.wave(m.samples[*beat].wave) != nullptr; }), "the waveform is read");
            settle(60000);
            shot(*view, "live 3 waveform");
            ui([&] { view->show("Keymap", "Mapping"); });   // (the waveform view would read its own again)
            for (const auto& n : names) {              // each wave straight from the sample memory and as the firmware dumps it: the same words
                EditorModel::Wave got[2];
                double ms[2] = {};
                const int direct = m.waves_direct;
                std::string w;
                ui([&] { std::lock_guard<std::recursive_mutex> l(m.m); w = m.samples[n].wave; });
                for (int k = 0; k < 2; k++) {
                    const auto t1 = juce::Time::getMillisecondCounterHiRes();
                    ui([&] { { std::lock_guard<std::recursive_mutex> l(m.m); m.waves.clear(); } m.dump_waves = k == 1; m.load_wave(n); });
                    wait(300000, [&] { got[k] = m.wave(w); return got[k] != nullptr; });
                    ms[k] = juce::Time::getMillisecondCounterHiRes() - t1;
                    settle(60000);
                }
                m.dump_waves = false;
                check(m.waves_direct == direct + 1, juce::String(n) + ": found in the sample memory (" + juce::String(m.waves_direct - direct) + ")");
                check(got[0] && got[1] && *got[0] == *got[1], juce::String(n) + ": read directly, the same as the firmware's dump (" + juce::String(got[0] ? int(got[0]->size()) : 0) + " words, " + juce::String(ms[0], 0) + " ms instead of " + juce::String(ms[1], 0) + ")");
            }
            {
                const juce::File out = dir.getChildFile("exported.wav");
                ui([&] { m.export_sample(*beat, out); });
                check(wait(60000, [&] { return out.existsAsFile(); }) && settle(60000), "a sample saved as a WAV");
                juce::MemoryBlock d;
                out.loadFileAsData(d);
                const auto w = m.wave(m.samples[*beat].wave);
                const auto* p = static_cast<const uint8_t*>(d.getData());
                size_t o = 12, n = 0;
                while (o + 8 <= d.getSize()) { n = size_t(juce::ByteOrder::littleEndianInt(p + o + 4)); if (!std::memcmp(p + o, "data", 4)) break; o += 8 + n + (n & 1); }
                bool same = w && o + 8 + n <= d.getSize() && n == w->size() * 2;
                for (size_t i = 0; same && i < w->size(); i++) same = int16_t(juce::ByteOrder::littleEndianShort(p + o + 8 + 2 * i)) == (*w)[i];
                check(same, "the WAV has the sampler's own words");
            }
            std::optional<EditorModel::Zone> z;
            ui([&] { for (const auto& q : m.zones(m.prog)) if (beat != names.end() && q.sample == *beat) z = q; });
            if (z) {
                ui([&] { m.slice_to_keys(*z, 0, 36); });
                check(wait(300000, [&] { return m.prog != prog && m.zones(m.prog).size() == 4; }), "sliced at the hits: four keys in a new program");
                settle(120000);
                ui([&] { view->show("Keymap", "Mapping"); });
                shot(*view, "live 4 sliced");
            }
            // sound: a zone played gives a level on the meter (the test is the host here)
            ui([&] { proc->enableAllBuses(); proc->prepareToPlay(44100, 512); });
            float peak = 0;
            bool lit = false;
            ui([&] {
                juce::AudioBuffer<float> b(std::max(proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels()), 512);
                juce::MidiBuffer mb;
                (void)proc->take_peak(0);
                view->play(m.zones(m.prog).empty() ? 60 : m.zones(m.prog)[0].k0, true, 110);
                lit = proc->note_held(m.zones(m.prog).empty() ? 60 : m.zones(m.prog)[0].k0);
                for (int i = 0; i < 80; i++) { b.clear(); mb.clear(); proc->processBlock(b, mb); peak = std::max(peak, proc->take_peak(0)); }
            });
            check(lit && peak > 0.001f, "a slice played is heard (peak " + juce::String(peak, 3) + ")");
            // the audio input through a live effects program: the test goes on being the host, with a sine on the left input only
            double ph = 0;
            float in = 0, out[2] = {};
            const auto pump = [&](int ms, const std::function<bool()>& until) {
                juce::AudioBuffer<float> b(std::max(proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels()), 512);
                juce::MidiBuffer mb;
                out[0] = out[1] = 0;
                for (const auto t1 = juce::Time::getMillisecondCounter() + juce::uint32(ms); juce::Time::getMillisecondCounter() < t1;) {
                    b.clear();
                    mb.clear();
                    for (int i = 0; i < 512; i++, ph += 6.283185307 * 440 / 44100) b.setSample(0, i, in * float(std::sin(ph)));
                    proc->processBlock(b, mb);
                    for (int c = 0; c < 2; c++) out[c] = std::max(out[c], b.getMagnitude(c, 0, 512));
                    if (until && until()) return true;
                    juce::Thread::sleep(10);
                }
                return !until;
            };
            std::string first;
            for (int chain = 0; chain < int(EditorModel::live_chains().size()); chain++) {
                const auto& c = EditorModel::live_chains()[size_t(chain)];
                const std::string was = m.prog;
                in = 0;
                ui([&] { view->live_fx(chain); });
                check(pump(120000, [&] { std::lock_guard<std::recursive_mutex> l(m.m); return m.prog != was && m.pparams.count(m.prog) != 0; }), juce::String("live effects: ") + c.title + ", program " + juce::String(m.prog));
                pump(4000, nullptr);
                pump(1000, nullptr);
                const float quiet = std::max(out[0], out[1]);
                in = 0.5f;
                pump(1500, nullptr);
                pump(1000, nullptr);
                bool types = true;
                {
                    std::lock_guard<std::recursive_mutex> l(m.m);
                    for (int e = 0; e < 3; e++) types = types && !std::strcmp(ed::fx_type(m.pparams[m.prog].v[EditorModel::pkey({1, 21, e, 4, 0, 0})]).name, c.fx[e]);
                    types = types && m.programs[m.prog].name == c.name;
                }
                check(types, "its name and effects are in the sampler");
                check(out[0] > 0.01f && out[0] > 4 * quiet, "the input is heard (left " + juce::String(out[0], 3) + ", right " + juce::String(out[1], 3) + ", without input " + juce::String(quiet, 4) + ")");
                if (chain == 0) { first = m.prog; check(out[1] < out[0] / 4, "left stays left"); shot(*view, "live 5 effects program"); }
                else check(m.prog != first, "an effects program is not taken for an empty one");
            }
        }
    }
    ui([&] { view.reset(); proc.reset(); });
}

}  // namespace

int main()
{
    const juce::File temp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("aseries_editor_view_test_" + juce::String(juce::Random::getSystemRandom().nextInt64()));
    temp.createDirectory();
    set_env("ASERIES_SETTINGS_DIR", temp.getFullPathName().toRawUTF8());
    shots = juce::SystemStats::getEnvironmentVariable("ASERIES_TEST_SHOTS", {});
    if (shots.isNotEmpty()) juce::File(shots).createDirectory();
    const juce::String fw = juce::SystemStats::getEnvironmentVariable("ASERIES_TEST_FW", {});
    {
        juce::ScopedJuceInitialiser_GUI init;
        std::atomic<bool> done{false};
        std::thread t([&] {
            run_made_up();
            if (fw.isNotEmpty()) run_live(temp, fw);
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
    if (fails) { std::fprintf(stderr, "editor_view: %d FAILED\n", fails); return 1; }
    std::printf("editor_view: ok\n");
    return 0;
}
