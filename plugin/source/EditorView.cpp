#include "EditorView.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "EditorModel.h"
#include "EditorTheme.h"
#include "EditorTools.h"
#include "EditorViews.h"
#include "EditorWidgets.h"
#include "PluginProcessor.h"

namespace aseries {

using edtools::Range;
using Zone = EditorModel::Zone;

namespace {

const juce::String ELLIPSIS = juce::String::fromUTF8("…");

struct Page { const char* title; const char* group; bool program; const char* brief = nullptr; };   // brief: the short name   // group: the parameter tables' name for it
const Page PAGES[] = {{"Mapping", "Mapping", false}, {"Pitch", "Pitch", false}, {"Filter", "Filter", false}, {"Amplitude", "Amplitude", false, "Amp"}, {"LFO", "LFO", false},
    {"Wave", "Wave", false}, {"Output", "Output", false}, {"Controls", "Controls", false, "Modulation"}, {"In this program", "In this program", false, "Offsets"},
    {"Program", "Program", true, "Settings"}, {"Effects", "Effects", true}, {"Program LFO", "Program LFO", true}, {"Program controls", "Program controls", true, "Controllers"},
    {"AD input", "AD input", true, "Audio in"}, {"MIDI", "MIDI", true}};

juce::Colour page_colour(const juce::String& group)
{
    if (group == "Pitch") return th::PITCH;
    if (group == "Filter") return th::FILTER;
    if (group == "Amplitude") return th::AMP;
    if (group == "LFO") return th::LFO;
    for (const auto& p : PAGES) if (p.program && group == p.group) return th::PROGRAM;
    return th::SAMPLE;
}

// ---- lines of a module that are not one parameter ----
class Line : public Control {
public:
    Line() : Control(nullptr) {}
    int want_w() const override { return 10000; }
    int want_h() const override { return 28; }
};

class NameLine : public Line {                         // a name to type, and Rename
public:
    std::function<void(const juce::String&)> on_run;
    NameLine(const juce::String& name, int max_len)
    {
        // what the sampler's Rename dialog can show: printable ASCII but the backslash
        name_.setInputRestrictions(max_len, " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[]^_`abcdefghijklmnopqrstuvwxyz{|}~");
        name_.setFont(th::ui(14));
        name_.setIndents(6, 5);
        name_.setText(name, false);
        name_.setTitle("Name");
        name_.onReturnKey = [this] { run_.triggerClick(); };
        run_.onClick = [this] { if (on_run) on_run(name_.getText()); };
        addAndMakeVisible(name_);
        addAndMakeVisible(run_);
    }
    void refresh() override {}
    void resized() override
    {
        auto r = getLocalBounds();
        run_.setBounds(r.removeFromRight(80));
        r.removeFromRight(8);
        name_.setBounds(r);
    }

private:
    juce::TextEditor name_;
    juce::TextButton run_{"Rename"};
};

class ToolLine : public Line {                         // one or two choices and a button that runs something on the sample
public:
    std::function<void(int, int)> on_run;
    ToolLine(const juce::StringArray& a, int& ka, const juce::StringArray& b, int& kb, const juce::String& button)
    {
        auto fill = [this](juce::ComboBox& box, const juce::StringArray& items, int& keep) {
            for (int i = 0; i < items.size(); i++) box.addItem(items[i], i + 1);
            box.setSelectedId(keep + 1, juce::dontSendNotification);
            box.onChange = [&box, &keep] { keep = box.getSelectedId() - 1; };
            addAndMakeVisible(box);
        };
        fill(a_, a, ka);
        if (!b.isEmpty()) fill(b_, b, kb);
        run_.setButtonText(button);
        run_.onClick = [this, &ka, &kb] { if (on_run) on_run(ka, kb); };
        addAndMakeVisible(run_);
    }
    int want_h() const override { return b_.getNumItems() ? 60 : 28; }
    void refresh() override {}
    void resized() override
    {
        auto r = getLocalBounds();
        auto top = r.removeFromTop(28);
        if (b_.getNumItems()) { a_.setBounds(top); r.removeFromTop(4); run_.setBounds(r.removeFromRight(110)); r.removeFromRight(8); b_.setBounds(r); }
        else { run_.setBounds(top.removeFromRight(110)); top.removeFromRight(8); a_.setBounds(top); }
    }

private:
    juce::ComboBox a_, b_;
    juce::TextButton run_;
};

class ButtonLine : public Line {                       // buttons, as many to a line as fit
public:
    void add(const juce::String& t, std::function<void()> fn, bool enabled = true)
    {
        auto b = std::make_unique<juce::TextButton>(t);
        b->onClick = std::move(fn);
        b->setEnabled(enabled);
        addAndMakeVisible(*b);
        b_.push_back(std::move(b));
    }
    int want_h() const override { return 32 * int((b_.size() + 1) / 2) - 4; }
    void refresh() override {}
    void resized() override
    {
        const int w = (getWidth() - 8) / 2;
        for (size_t i = 0; i < b_.size(); i++) b_[i]->setBounds(int(i % 2) * (w + 8), int(i / 2) * 32, w, 28);
    }

private:
    std::vector<std::unique_ptr<juce::TextButton>> b_;
};

class TextLine : public Line {
public:
    TextLine(juce::String t, int h) : t_(std::move(t)), h_(h) {}
    int want_h() const override { return h_; }
    void paint(juce::Graphics& g) override
    {
        g.setColour(th::DIM);
        g.setFont(th::ui(12.5f));
        g.drawFittedText(t_, getLocalBounds(), juce::Justification::topLeft, 4, 1.0f);
    }

private:
    juce::String t_;
    int h_;
};

class MatrixLine : public Line {                       // a controller, what it moves, how, how far
public:
    MatrixLine(int n, P dev, P func, P type, P range, juce::Colour c) : n_(n), dev_(std::move(dev), false), func_(std::move(func), false), type_(std::move(type), false), range_(std::move(range), c)
    {
        for (Control* x : all()) addAndMakeVisible(x);
    }
    int want_h() const override { return n_ == 0 ? 48 : 30; }   // (the first has the headings)
    void refresh() override { for (Control* x : all()) x->refresh(); }
    std::vector<Control*> all() { return {&dev_, &func_, &type_, &range_}; }
    void resized() override
    {
        const auto c = columns();
        dev_.setBounds(c[0]); func_.setBounds(c[1]); type_.setBounds(c[2]); range_.setBounds(c[3]);
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(th::DIM);
        g.setFont(th::ui(12));
        const auto c = columns();
        g.drawText(juce::String(n_ + 1), 0, c[0].getY(), 18, 26, juce::Justification::centredLeft);
        if (n_) return;
        static const char* const t[] = {"Controller", "Moves", "Response", "Amount"};
        for (int i = 0; i < 4; i++) g.drawText(t[i], c[size_t(i)].withY(0).withHeight(16), juce::Justification::centredLeft);
    }

private:
    std::array<juce::Rectangle<int>, 4> columns() const
    {
        auto r = getLocalBounds().withTrimmedLeft(20).withTop(getHeight() - 28).withHeight(26);
        const int w = (r.getWidth() - 30) / 4;
        std::array<juce::Rectangle<int>, 4> c;
        for (auto& x : c) { x = r.removeFromLeft(w); r.removeFromLeft(10); }
        return c;
    }
    int n_;
    Choice dev_, func_, type_;
    Bar range_;
};

class FxType : public Line {                           // the effect types in the sampler's own order
public:
    FxType(std::function<int()> get, std::function<void(int)> set) : get_(std::move(get))
    {
        const auto& order = ed::fx_order();
        for (size_t i = 0; i < order.size(); i++) box_.addItem(juce::String(int(i)).paddedLeft('0', 3) + "  " + ed::fx_type(order[i]).name, order[i] + 1);
        box_.setTitle("Effect type");
        box_.onChange = [this, set = std::move(set)] { if (box_.getSelectedId() > 0 && box_.getSelectedId() - 1 != get_()) set(box_.getSelectedId() - 1); };
        addAndMakeVisible(box_);
        refresh();
    }
    void refresh() override { box_.setSelectedId(get_() + 1, juce::dontSendNotification); }
    void resized() override { box_.setBounds(getLocalBounds()); }

private:
    std::function<int()> get_;
    juce::ComboBox box_;
};

std::unique_ptr<Control> make_control(const P& p, juce::Colour c)
{
    if (p->show.labels) return std::make_unique<Choice>(p);
    if (p->min == 0 && p->max == 1) return std::make_unique<Switch>(p, c);
    if (p->max - p->min > 4000) return std::make_unique<Number>(p);
    return std::make_unique<Knob>(p, c);
}

}  // namespace

// ==================================================================================================== the view
struct EditorView::Impl : EditorHost, private juce::Timer, private juce::MouseListener {
    EditorView& view;
    th::LnF lnf;
    juce::String upper = "Keymap", page = "Mapping", status_text = "Read memory loads what is in the sampler.", hint_text;
    bool busy = false;
    int pulse = 0;
    edtools::History history;
    std::vector<std::pair<edtools::History::Fn, edtools::History::Fn>>* group = nullptr;   // the steps of a change made of several

    // ---- the browser ----
    struct Browser : juce::Component, juce::ListBoxModel {
        struct Item { juce::String name, note; int type; bool dim; };   // type: 20 program, 16 sample, 17 bank
        Impl& m;
        int kind = 20;
        std::vector<Item> all, items;
        std::string shown;
        juce::TextButton tabs[3] = {juce::TextButton("Programs"), juce::TextButton("Samples"), juce::TextButton("Banks")}, import{"Import files" + ELLIPSIS};
        juce::TextEditor search;
        juce::ListBox list;
        std::unique_ptr<juce::FileChooser> chooser;
        explicit Browser(Impl& im) : m(im)
        {
            static const int kinds[3] = {20, 16, 17};
            for (int i = 0; i < 3; i++) {
                tabs[i].getProperties().set("tab", true);
                tabs[i].onClick = [this, i] { set_kind(kinds[i]); };
                addAndMakeVisible(tabs[i]);
            }
            tabs[0].getProperties().set("on", true);
            search.setTextToShowWhenEmpty("Search", th::FAINT);
            search.setFont(th::ui(13));
            search.setIndents(6, 5);
            search.setTitle("Search the list");
            search.onTextChange = [this] { filter(); };
            addAndMakeVisible(search);
            list.setModel(this);
            list.setRowHeight(26);
            list.setMultipleSelectionEnabled(true);
            list.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
            list.setTitle("Programs");
            addAndMakeVisible(list);
            import.onClick = [this] {
                chooser = std::make_unique<juce::FileChooser>("Import WAV or AIFF files", juce::File(), "*.wav;*.aif;*.aiff;*.aifc");
                chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                                     [this](const juce::FileChooser& c) {
                                         juce::StringArray f;
                                         for (const auto& x : c.getResults()) f.add(x.getFullPathName());
                                         if (!f.isEmpty()) m.import(f, 60);
                                     });
            };
            addAndMakeVisible(import);
        }
        void set_kind(int k)
        {
            kind = k;
            static const int kinds[3] = {20, 16, 17};
            for (int i = 0; i < 3; i++) { tabs[i].getProperties().set("on", kinds[i] == k); tabs[i].repaint(); if (kinds[i] == k) list.setTitle(tabs[i].getButtonText()); }
            list.deselectAllRows();
            refresh();
        }
        void refresh()                                 // (the model's lock is held)
        {
            std::vector<Item> now;
            if (kind == 20) {
                for (const auto& [n, p] : m.model.programs) {
                    const bool none = p.empty || p.entries.empty();
                    now.push_back({juce::String(n) + "  " + (p.name.empty() ? p.unread ? ELLIPSIS : juce::String(none ? "empty" : "") : juce::String(p.name)), none ? juce::String() : juce::String(int(p.entries.size())), 20, none});
                }
            } else {
                std::set<std::string> names;
                for (const auto& o : m.model.objects) if (o.type == kind) names.insert(o.name);
                for (const auto& n : names) {
                    juce::String note;
                    if (kind == 16) note = m.model.bank_of_sample(n);
                    else { int c = 0; for (const auto& b : m.model.bank_of) c += b.second == n; note = juce::String(c); }
                    now.push_back({n, note, kind, false});
                }
            }
            all = std::move(now);
            filter();
            if (kind == 20 && shown != m.model.prog) { // (the program shown, in sight when it changes)
                shown = m.model.prog;
                for (int i = 0; i < int(items.size()); i++) if (items[size_t(i)].name.startsWith(juce::String(shown))) list.scrollToEnsureRowIsOnscreen(i);
            }
        }
        void filter()
        {
            std::set<juce::String> kept;
            for (int i = 0; i < list.getNumSelectedRows(); i++) if (const int r = list.getSelectedRow(i); r >= 0 && r < int(items.size())) kept.insert(items[size_t(r)].name);
            items.clear();
            for (const auto& i : all) if (search.isEmpty() || i.name.containsIgnoreCase(search.getText())) items.push_back(i);
            list.updateContent();
            juce::SparseSet<int> s;
            for (int i = 0; i < int(items.size()); i++) if (kept.count(items[size_t(i)].name)) s.addRange({i, i + 1});
            list.setSelectedRows(s, juce::dontSendNotification);
            list.repaint();
        }
        int getNumRows() override { return int(items.size()); }
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (row < 0 || row >= int(items.size())) return;
            const auto& it = items[size_t(row)];
            const bool cur = it.type == 20 && it.name.startsWith(juce::String(m.model.prog)) && !m.model.prog.empty();
            const juce::Colour c = it.type == 20 ? th::PROGRAM : it.type == 17 ? th::BANK : th::SAMPLE;
            if (th::style().filled_panels) {
                if (selected || cur) { g.setColour(c.withAlpha(cur ? 0.26f : 0.18f)); g.fillRoundedRectangle(4, 1, float(w) - 8, float(h) - 2, 4); }
            } else {
                if (selected || cur) { g.setColour(th::style().dark ? c.withAlpha(cur ? 0.3f : 0.2f) : th::LIST_SELECTED); g.fillRect(4, 0, w - 8, h); }
                g.setColour(th::LINE);
                g.fillRect(8, h - 1, w - 16, 1);
            }
            g.setColour(it.dim ? th::FAINT : th::TEXT);
            g.setFont(th::ui(13, cur));
            const int nw = it.note.isEmpty() ? 0 : std::min(90, th::ui(11.5f).getStringWidth(it.note) + 8);
            g.drawText(it.name, 12, 0, w - 24 - nw, h, juce::Justification::centredLeft, true);
            g.setColour(it.type == 16 ? th::BANK_TEXT : th::DIM);
            g.setFont(th::ui(11.5f));
            g.drawText(it.note, w - 12 - nw, 0, nw, h, juce::Justification::centredRight, true);
        }
        void open(int row)
        {
            if (row >= 0 && row < int(items.size()) && items[size_t(row)].type == 20) m.open_program(items[size_t(row)].name.substring(0, 3).toStdString());
        }
        void add_selected()
        {
            juce::StringArray n;
            for (int i = 0; i < list.getNumSelectedRows(); i++) n.add(items[size_t(list.getSelectedRow(i))].name);
            if (kind != 20 && !n.isEmpty()) m.add_objects(kind, n);
        }
        void listBoxItemClicked(int row, const juce::MouseEvent& e) override
        {
            if (!e.mods.isPopupMenu()) { if (e.mods.isShiftDown() || e.mods.isCommandDown()) return; open(row); if (kind != 20) m.show_in_program(items[size_t(row)].name.toStdString()); return; }
            if (kind == 20) return;
            juce::PopupMenu menu;
            menu.addItem(1, "Add to program " + juce::String(m.model.prog), !m.model.prog.empty());
            const std::string one = kind == 16 && row >= 0 && row < int(items.size()) && list.getNumSelectedRows() <= 1 ? items[size_t(row)].name.toStdString() : std::string();
            if (!one.empty()) { menu.addSeparator(); m.sample_items(menu, one); }
            menu.showMenuAsync(juce::PopupMenu::Options(), [self = juce::Component::SafePointer<Browser>(this), one](int r) {
                if (!self || !r) return;
                if (r == 1) self->add_selected(); else self->m.sample_action(r, one);
            });
        }
        void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override { add_selected(); }
        void returnKeyPressed(int row) override { if (kind == 20) open(row); else add_selected(); }
        juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override
        {
            if (kind == 20) return {};
            juce::StringArray n;
            for (int i = 0; i < rows.size(); i++) if (rows[i] < int(items.size())) n.add(items[size_t(rows[i])].name);
            return "a5k:" + juce::String(kind) + ":" + n.joinIntoString("\n");
        }
        void resized() override
        {
            auto r = getLocalBounds();
            auto t = r.removeFromTop(36).reduced(4, 0);
            const int w = t.getWidth() / 3;
            for (auto& b : tabs) b.setBounds(t.removeFromLeft(w).reduced(0, th::style().underline_tabs ? 0 : 3));
            search.setBounds(r.removeFromTop(38).reduced(8, 6));
            import.setBounds(r.removeFromBottom(42).reduced(8, 7));
            list.setBounds(r);
        }
        void paint(juce::Graphics& g) override
        {
            g.fillAll(th::BAR);
            if (!th::style().filled_panels) { g.setColour(th::EDGE); g.fillRect(getWidth() - 2, 0, 2, getHeight()); }
            if (!items.empty()) return;
            g.setColour(th::DIM);
            g.setFont(th::ui(13));
            g.drawFittedText(all.empty() ? "Nothing read yet" : "No match", list.getBounds().reduced(12).withHeight(60), juce::Justification::centred, 2);
        }
    };

    struct Split : juce::Component {                   // the edge between the map and the parameters
        Impl& m;
        explicit Split(Impl& im) : m(im) { setMouseCursor(juce::MouseCursor::UpDownResizeCursor); setRepaintsOnMouseActivity(true); setTitle("Drag to resize"); }
        void paint(juce::Graphics& g) override
        {
            const bool soft = th::style().soft_buttons;
            g.setColour(isMouseOverOrDragging() ? (soft ? th::DIM : th::TEXT) : (soft ? th::LINE : th::DIM));
            g.fillRoundedRectangle(float(getWidth()) / 2 - 22, float(getHeight()) / 2 - 1.5f, 44, 3, 1.5f);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            m.proc.ed_split = std::clamp(e.getEventRelativeTo(&m.view).y * 100 / std::max(1, m.view.getHeight()), 25, 75);
            m.layout();
        }
    };

    Browser browser{*this};
    MapView map{*this};
    ZoneTable table{*this};
    WaveView wave{*this};
    KeysView keys{*this};
    Split split{*this};
    juce::TextButton read{"Read memory"}, undo_b{"Undo"}, redo_b{"Redo"}, prev{"<"}, next{">"}, copy{"Copy"}, paste{"Paste"}, files{"File" + ELLIPSIS}, live{"Live FX" + ELLIPSIS}, fit{"All keys"}, zoom_zones{"Fit zones"};
    juce::ComboBox prog_box, size_box;
    std::vector<std::unique_ptr<juce::TextButton>> upper_tabs, page_tabs;
    struct PageBody : juce::Component {} body;
    juce::Viewport vp;
    std::vector<std::unique_ptr<Module>> modules;
    std::string built;                                 // what the page's controls were made for
    juce::Rectangle<int> r_top, r_utabs, r_ptabs, r_status, r_meter, r_zone, r_prog_label;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> tab_groups;
    int title_w = 280;
    int worn = -1;                                     // the theme choice's generation the view is dressed for
    float level[2] = {};
    std::array<uint32_t, 4> notes_seen{};
    juce::TooltipWindow tips{&view, 600};
    std::optional<std::pair<int, juce::int64>> sounding;   // a note played by audition(), and when it stops
    std::unique_ptr<juce::FileChooser> chooser;        // a page or a sample to or from a file
    struct { juce::String group; std::vector<std::pair<int, int>> v; } clip;   // a page copied: (index in sample_params, value)

    Impl(EditorView& v, Processor& p) : EditorHost(p), view(v)
    {
        dress();
        view.setLookAndFeel(&lnf);
        for (juce::Component* c : {(juce::Component*)&browser, (juce::Component*)&map, (juce::Component*)&table, (juce::Component*)&wave, (juce::Component*)&keys, (juce::Component*)&split,
                                   (juce::Component*)&read, (juce::Component*)&undo_b, (juce::Component*)&redo_b, (juce::Component*)&prev, (juce::Component*)&next, (juce::Component*)&copy,
                                   (juce::Component*)&paste, (juce::Component*)&files, (juce::Component*)&live, (juce::Component*)&fit, (juce::Component*)&zoom_zones, (juce::Component*)&prog_box, (juce::Component*)&size_box, (juce::Component*)&vp})
            view.addAndMakeVisible(c);
        vp.setViewedComponent(&body, false);
        vp.setScrollBarsShown(true, false);
        vp.setScrollBarThickness(10);
        read.getProperties().set("primary", true);
        read.setTooltip("Read the programs, samples and banks in the sampler (the sound pauses meanwhile)");
        read.onClick = [this] { history.clear(); model.read_all(); };
        undo_b.onClick = [this] { undo(); };
        redo_b.onClick = [this] { redo(); };
        prev.setTitle("Previous program");
        next.setTitle("Next program");
        prev.onClick = [this] { step_program(-1); };
        next.onClick = [this] { step_program(1); };
        prog_box.setTitle("Program");
        prog_box.onChange = [this] { if (const int id = prog_box.getSelectedId(); id > 0) open_program(juce::String(id).paddedLeft('0', 3).toStdString()); };
        for (int pc : {75, 90, 100, 110, 125, 150, 175, 200, 250, 300}) size_box.addItem("Size " + juce::String(pc) + "%", pc);
        size_box.setSelectedId(100, juce::dontSendNotification);
        size_box.setTitle("The editor's size");
        size_box.onChange = [this] { if (view.on_size && size_box.getSelectedId() > 0) view.on_size(size_box.getSelectedId()); };
        copy.setTooltip("Copy this page's values from the zone shown");
        paste.setTooltip("Set the copied values on every selected zone");
        copy.onClick = [this] { copy_page(); };
        paste.onClick = [this] { paste_page(); };
        files.setTooltip("Keep this page in a file, or set the selected zones from one");
        files.onClick = [this] { page_file_menu(); };
        live.setTooltip("Make a program that plays the track's audio through the sampler's effects");
        live.onClick = [this] { live_menu(); };
        live.setVisible(!JucePlugin_IsSynth);          // (A-Series FX; the AD input page has it in both)
        fit.onClick = [this] { axis.set(0, 128); axis_changed(); };
        zoom_zones.onClick = [this] { fit_zones(); };
        for (const char* t : {"Keymap", "Zones", "Waveform"}) add_tab(upper_tabs, t, th::SAMPLE, [this, t] { set_upper(t); });
        for (const auto& pg : PAGES) add_tab(page_tabs, pg.title, page_colour(pg.group), [this, t = pg.title] { set_page(t); });
        name_tabs();
        model.on_change = [this] { refresh(); };
        model.on_status = [this](const juce::String& t, bool b) { status_text = t; busy = b; view.repaint(r_status); };
        body.addMouseListener(this, true);
        refresh();
        startTimerHz(30);
    }
    ~Impl() override
    {
        stopTimer();
        if (sounding) play(sounding->first, false, 0);
        body.removeMouseListener(this);
        model.on_change = nullptr;
        model.on_status = nullptr;
        modules.clear();
        vp.setViewedComponent(nullptr, false);
        view.setLookAndFeel(nullptr);
    }
    // the theme in force into everything that holds a colour or a size (also when another instance's editor changed it)
    void restyle()
    {
        dress();
        name_tabs();
        browser.search.setTextToShowWhenEmpty("Search", th::FAINT);
        browser.search.applyColourToAllText(th::TEXT);
        built.clear();                                 // (the page's controls hold their colour)
        view.sendLookAndFeelChange();
        browser.resized();
        layout();
        refresh();
        if (auto* w = view.findParentComponentOfClass<juce::ResizableWindow>()) w->setBackgroundColour(th::BG);
        view.repaint();
    }
    void dress()
    {
        worn = theme_choice::generation;
        th::use_theme(theme_choice::name(), proc.theme_folder());
        lnf.apply();
    }
    void name_tabs()                                   // the tabs' names and colours, which are the theme's
    {
        const auto accent = [](juce::Button& b, juce::Colour c) { b.getProperties().set("accent", juce::int64(c.getARGB())); };
        for (auto& b : upper_tabs) accent(*b, th::SAMPLE);
        for (size_t i = 0; i < page_tabs.size(); i++) {
            accent(*page_tabs[i], page_colour(PAGES[i].group));
            page_tabs[i]->setButtonText(th::style().short_names && PAGES[i].brief ? PAGES[i].brief : PAGES[i].title);
        }
    }
    void add_tab(std::vector<std::unique_ptr<juce::TextButton>>& to, const char* name, juce::Colour c, std::function<void()> fn)
    {
        auto b = std::make_unique<juce::TextButton>(name);
        b->getProperties().set("tab", true);
        b->getProperties().set("accent", juce::int64(c.getARGB()));
        b->onClick = std::move(fn);
        view.addAndMakeVisible(*b);
        to.push_back(std::move(b));
    }
    static const Page& page_of(const juce::String& title) { for (const auto& p : PAGES) if (title == p.title) return p; return PAGES[0]; }

    // ---- what is shown ----
    void set_upper(const juce::String& u)
    {
        upper = u;
        if (u == "Waveform" && !page_of(page).program) page = "Wave";
        layout();
        refresh();
    }
    void set_page(const juce::String& p)
    {
        const bool same = page == p;
        page = p;
        if (p == "Wave") upper = "Waveform";
        layout();
        refresh();
        if (!same) vp.setViewPosition(0, 0);
    }
    void open_program(const std::string& n)
    {
        { std::lock_guard<std::recursive_mutex> l(model.m); if (!model.programs.count(n)) return; }
        picked.clear();
        model.select_program(n);
        cued.clear();
        cue();
        refresh();
    }
    void step_program(int d)
    {
        std::string to;
        {
            std::lock_guard<std::recursive_mutex> l(model.m);
            const int now = juce::String(model.prog).getIntValue();
            for (int i = now + d; i >= 1 && i <= 128 && to.empty(); i += d) {
                const auto it = model.programs.find(juce::String(i).paddedLeft('0', 3).toStdString());
                if (it != model.programs.end() && !it->second.entries.empty()) to = it->first;
            }
        }
        if (!to.empty()) open_program(to);
    }
    void show_in_program(const std::string& name)      // a sample or bank clicked in the browser: its zones selected on the map
    {
        std::set<ZoneKey> k;
        for (const auto& z : model.zones(model.prog)) if (z.sample == name || z.bank == name) k.insert(key_of(z));
        if (!k.empty()) select(k, *k.begin());
    }
    void fit_zones()
    {
        int a = 127, b = 0;
        for (const auto& z : model.zones(model.prog)) { a = std::min(a, z.k0); b = std::max(b, z.k1); }
        if (a > b) return;
        axis.set(float(a) - 1, float(b - a + 3));
        axis_changed();
    }

    // ---- everything again from the model; the page's controls are made again only when they stand for something else ----
    void refresh()
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto zs = model.zones(model.prog);
        std::set<ZoneKey> there;
        for (const auto& z : zs) there.insert(key_of(z));
        if (!model.sel.sample.empty() && !there.count({model.sel.sample, model.sel.idx})) model.sel = {};
        if (!model.sel.sample.empty()) picked.insert({model.sel.sample, model.sel.idx});
        for (auto it = picked.begin(); it != picked.end();) it = there.count(*it) ? std::next(it) : picked.erase(it);
        browser.refresh();
        prog_box.clear(juce::dontSendNotification);
        for (const auto& [n, p] : model.programs)
            prog_box.addItem(juce::String(n) + "  " + (p.name.empty() ? juce::String(p.empty ? "empty" : "") : juce::String(p.name)), juce::String(n).getIntValue());
        prog_box.setTextWhenNothingSelected("No program");
        prog_box.setSelectedId(juce::String(model.prog).getIntValue(), juce::dontSendNotification);
        refresh_values();
        build_page();
    }
    void refresh_values()                              // the values, where they stand
    {
        map.refresh();
        if (table.isVisible()) table.refresh();
        if (wave.isVisible()) wave.refresh();
        keys.repaint();
        for (auto& m : modules) m->refresh();
        undo_b.setEnabled(history.can_undo());
        redo_b.setEnabled(history.can_redo());
        undo_b.setTooltip(history.can_undo() ? "Undo: " + juce::String(history.undo_label()) : juce::String());
        redo_b.setTooltip(history.can_redo() ? "Redo: " + juce::String(history.redo_label()) : juce::String());
        const Page& pg = page_of(page);
        const bool copies = !pg.program && EditorModel::group_copyable(pg.group);
        copy.setVisible(copies);
        paste.setVisible(copies);
        files.setVisible(copies);
        files.setEnabled(!model.sel.sample.empty());
        copy.setEnabled(!model.sel.sample.empty());
        paste.setEnabled(!model.sel.sample.empty() && clip.group == pg.group);
        view.repaint(r_zone);
    }
    std::vector<Zone> picked_zones()
    {
        std::vector<Zone> v;
        for (const auto& z : model.zones(model.prog)) if (picked.count(key_of(z))) v.push_back(z);
        return v;
    }
    std::optional<Zone> primary()
    {
        for (const auto& z : model.zones(model.prog)) if (key_of(z) == ZoneKey{model.sel.sample, model.sel.idx}) return z;
        return {};
    }

    // ---- edits: each a step to undo ----
    static juce::int64 gesture() { return juce::Desktop::getInstance().getMouseButtonClickCounter(); }
    void record(const std::string& id, const juce::String& label, edtools::History::Fn undo_fn, edtools::History::Fn redo_fn)
    {
        if (group) group->push_back({std::move(undo_fn), std::move(redo_fn)});
        else history.push(id, label.toStdString(), gesture(), std::move(undo_fn), std::move(redo_fn));
    }
    void as_one(const juce::String& label, const std::function<void()>& fn)
    {
        std::vector<std::pair<edtools::History::Fn, edtools::History::Fn>> steps;
        group = &steps;
        fn();
        group = nullptr;
        if (steps.empty()) return;
        static int n = 0;
        history.push("group" + std::to_string(++n), label.toStdString(), gesture(), [steps] { for (auto it = steps.rbegin(); it != steps.rend(); ++it) it->first(); },
                     [steps] { for (const auto& s : steps) s.second(); });
        refresh_values();
    }
    void undo() { if (history.can_undo()) { const juce::String t = history.undo_label(); history.undo(); refresh(); say("Undone: " + t); } }
    void redo() { if (history.can_redo()) { const juce::String t = history.redo_label(); history.redo(); refresh(); say("Redone: " + t); } }
    void say(const juce::String& t) { status_text = t; view.repaint(r_status); }

    int zone_value(const Zone& z, const SampleParam& p, bool* known = nullptr)
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto s = model.samples.find(z.sample);
        const auto b = z.bank.empty() ? model.banks.end() : model.banks.find(z.bank);
        const bool bank = b != model.banks.end() && model.bank_enabled(&b->second, p.p2);
        if (known) *known = bank || s != model.samples.end();
        if (!bank && s == model.samples.end()) return 0;
        return EditorModel::read_param(p, bank ? b->second.block : s->second.block);
    }
    bool from_bank(const Zone& z, const SampleParam& p)
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto b = z.bank.empty() ? model.banks.end() : model.banks.find(z.bank);
        return b != model.banks.end() && model.bank_enabled(&b->second, p.p2);
    }
    void edit_sample(const std::vector<Zone>& zs, const SampleParam& p, int v)
    {
        // the keys, velocities and root: as on the map (low stays below high, the program's limits follow)
        if (p.p2 == 6 || p.p2 == 10 || p.p2 == 11 || p.p2 == 37 || p.p2 == 38) {
            std::vector<std::pair<Zone, Range>> to;
            for (const auto& z : zs) {
                Range r{z.raw.kl, z.raw.kh, z.raw.vl, z.raw.vh, z.orig};
                for (const auto& now : model.zones(model.prog)) if (key_of(now) == key_of(z)) r = {now.raw.kl, now.raw.kh, now.raw.vl, now.raw.vh, now.orig};
                Zone cur = z;
                cur.raw = {r.kl, r.kh, r.vl, r.vh};
                cur.orig = r.orig;
                if (p.p2 == 6) r.orig = v;
                if (p.p2 == 10) r.kh = std::max(v, r.kl);
                if (p.p2 == 11) r.kl = std::min(v, r.kh);
                if (p.p2 == 37) r.vh = std::max(v, r.vl);
                if (p.p2 == 38) r.vl = std::min(v, r.vh);
                to.push_back({cur, r});
            }
            set_ranges(to, p.label);
            return;
        }
        std::vector<std::pair<Zone, int>> was;
        std::string id = "s" + std::to_string(p.p2) + "." + std::to_string(p.sub) + "." + std::to_string(p.sub2);
        std::set<std::string> seen;                    // (zones that share a bank or a sample share the value)
        for (const auto& z : zs) {
            const std::string t = from_bank(z, p) ? "b" + z.bank : "s" + z.sample;
            if (!seen.insert(t).second) continue;
            was.push_back({z, zone_value(z, p)});
            id += "/" + t;
        }
        const auto apply = [this, was, p](std::optional<int> x) { for (const auto& [z, old] : was) model.set_param(z, p, x.value_or(old)); };
        record(id, p.label, [apply] { apply({}); }, [apply, v] { apply(v); });
        apply(v);
        refresh_values();
    }
    void edit_easy(const std::vector<Zone>& zs, const EasyParam& p, int v)
    {
        const std::string pn = model.prog;
        std::vector<std::pair<int, int>> was;
        std::string id = "e" + pn + "." + std::to_string(p.p4);
        for (const auto& z : zs) {
            if (std::any_of(was.begin(), was.end(), [&](const auto& w) { return w.first == z.idx; })) continue;
            was.push_back({z.idx, easy_value(z, p)});
            id += "/" + std::to_string(z.idx);
        }
        const auto apply = [this, was, p, pn](std::optional<int> x) { for (const auto& [i, old] : was) model.set_easy(pn, i, p, x.value_or(old)); };
        record(id, p.label, [apply] { apply({}); }, [apply, v] { apply(v); });
        apply(v);
        refresh_values();
    }
    int easy_value(const Zone& z, const EasyParam& p)
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto it = model.programs.find(model.prog);
        if (it == model.programs.end() || z.idx < 0 || z.idx >= int(it->second.entries.size())) return 0;
        const auto& ee = it->second.entries[size_t(z.idx)].ee;
        if (size_t(p.off) >= ee.size()) return 0;
        const int raw = ee[size_t(p.off)];
        return p.min < 0 && raw > 127 ? raw - 256 : raw;
    }
    void set_ranges(const std::vector<std::pair<Zone, Range>>& to, const juce::String& what) override
    {
        const std::string pn = model.prog;
        struct One { Zone z; Range was, now; int lim[4]; bool alone; };
        std::vector<One> v;
        std::string id = "r" + what.toStdString();
        {
            std::lock_guard<std::recursive_mutex> l(model.m);
            const auto& es = model.programs[pn].entries;
            for (const auto& [z, r] : to) {
                One o{z, {z.raw.kl, z.raw.kh, z.raw.vl, z.raw.vh, z.orig}, r, {z.lim.kl, z.lim.kh, z.lim.vl, z.lim.vh}, z.idx >= 0 && z.idx < int(es.size()) && es[size_t(z.idx)].type == 16};
                v.push_back(o);
                id += "/" + z.sample + std::to_string(z.idx);
            }
        }
        const auto redo_fn = [this, v, pn] { for (const auto& o : v) model.set_zone_range(pn, o.z, o.now.kl, o.now.kh, o.now.vl, o.now.vh, o.now.orig); };
        const auto undo_fn = [this, v, pn] {
            const auto ez = [](int p4) { for (const auto& x : ed::easy_params()) if (x.p4 == p4) return x; return ed::easy_params()[0]; };
            for (const auto& o : v) {
                Zone z = o.z;                          // (from where it is now, back)
                z.raw = {o.now.kl, o.now.kh, o.now.vl, o.now.vh};
                z.orig = o.now.orig;
                model.set_zone_range(pn, z, o.was.kl, o.was.kh, o.was.vl, o.was.vh, o.was.orig);
                if (!o.alone) continue;
                if (o.now.kl < o.lim[0]) model.set_easy(pn, z.idx, ez(8), o.lim[0]);
                if (o.now.kh > o.lim[1]) model.set_easy(pn, z.idx, ez(7), o.lim[1]);
                if (o.now.vl < o.lim[2]) model.set_easy(pn, z.idx, ez(11), o.lim[2]);
                if (o.now.vh > o.lim[3]) model.set_easy(pn, z.idx, ez(10), o.lim[3]);
            }
        };
        record(id, what, undo_fn, redo_fn);
        redo_fn();
        refresh_values();
    }
    std::optional<int> prog_value(const std::vector<int>& at)
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto it = model.pparams.find(model.prog);
        if (it == model.pparams.end()) return {};
        const auto f = it->second.v.find(EditorModel::pkey(at));
        return f == it->second.v.end() ? std::nullopt : std::optional<int>(f->second);
    }
    void edit_prog(const std::vector<int>& at, const juce::String& label, int v)
    {
        const std::string pn = model.prog;
        const auto was = prog_value(at);
        if (was) record("p" + pn + EditorModel::pkey(at), label, [this, pn, at, o = *was] { model.set_prog_param(pn, at, o, 1); }, [this, pn, at, v] { model.set_prog_param(pn, at, v, 1); });
        model.set_prog_param(pn, at, v, 1);
        refresh_values();
    }
    std::optional<int> fx_value(int e, int k)
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        const auto it = model.pparams.find(model.prog);
        if (it == model.pparams.end() || e >= int(it->second.fx.size()) || k >= int(it->second.fx[size_t(e)].size()) || !it->second.fx_have[size_t(e)][size_t(k)]) return {};
        return it->second.fx[size_t(e)][size_t(k)];
    }
    void edit_fx(int e, int k, const juce::String& label, int v)
    {
        const std::string pn = model.prog;
        const auto was = fx_value(e, k);
        if (was) record("f" + pn + std::to_string(e) + "." + std::to_string(k), label, [this, pn, e, k, o = *was] { model.set_fx_param(pn, e, k, o); }, [this, pn, e, k, v] { model.set_fx_param(pn, e, k, v); });
        model.set_fx_param(pn, e, k, v);
        refresh_values();
    }
    void edit_fx_type(int e, int type)
    {
        const std::string pn = model.prog;
        const int was = prog_value({1, 21, e, 4, 0, 0}).value_or(0);
        std::vector<int> v;
        std::vector<bool> have;
        {
            std::lock_guard<std::recursive_mutex> l(model.m);
            const auto it = model.pparams.find(pn);
            if (it != model.pparams.end() && e < int(it->second.fx.size())) { v = it->second.fx[size_t(e)]; have = it->second.fx_have[size_t(e)]; }
        }
        record("t" + pn + std::to_string(e) + "." + std::to_string(type), "Effect " + juce::String(e + 1) + " type", [this, pn, e, was, v, have] { model.restore_fx(pn, e, was, v, have); },
               [this, pn, e, type] { model.set_fx_type(pn, e, type); });
        model.set_fx_type(pn, e, type);
        refresh_values();
    }

    // ---- parameters as the controls see them ----
    P sample_p(const SampleParam& s, const Zone& z, bool all)   // all: a change goes to every selected zone
    {
        auto p = std::make_shared<Param>();
        p->label = s.label;
        p->min = s.min;
        p->max = s.max;
        p->note = s.note != 0;
        p->show = ed::sample_show(s);
        p->bank = from_bank(z, s);
        p->neutral = s.p2 == 50 ? 64 : s.min < 0 && s.max > 0 ? 0 : s.min;
        p->resettable = s.p2 == 50 || (s.min < 0 && s.max > 0);
        p->get = [this, z, s]() -> std::optional<int> { bool known = false; const int v = zone_value(z, s, &known); return known ? std::optional<int>(v) : std::nullopt; };
        if (all) p->mixed = [this, z, s] { if (picked.size() < 2) return false; const int v = zone_value(z, s); for (const auto& q : picked_zones()) if (zone_value(q, s) != v) return true; return false; };
        p->set = [this, z, s, all](int v) { edit_sample(all && picked.size() > 1 ? picked_zones() : std::vector<Zone>{z}, s, v); };
        return p;
    }
    P easy_p(const EasyParam& e, const Zone& z, bool all)
    {
        auto p = std::make_shared<Param>();
        p->label = e.label;
        p->min = e.min;
        p->max = e.max;
        p->note = e.note != 0;
        p->show = ed::easy_show(e);
        p->neutral = e.min < -1 ? 0 : e.min;
        p->resettable = e.min < -1;
        p->get = [this, z, e]() -> std::optional<int> { return easy_value(z, e); };
        if (all) p->mixed = [this, z, e] { if (picked.size() < 2) return false; for (const auto& q : picked_zones()) if (easy_value(q, e) != easy_value(z, e)) return true; return false; };
        p->set = [this, z, e, all](int v) { edit_easy(all && picked.size() > 1 ? picked_zones() : std::vector<Zone>{z}, e, v); };
        return p;
    }
    P sample_param(const char* label, const Zone& z) override
    {
        for (const auto& s : ed::sample_params()) if (juce::String(label) == s.label) return sample_p(s, z, false);
        return nullptr;
    }
    P easy_param(const char* label, const Zone& z) override
    {
        for (const auto& e : ed::easy_params()) if (juce::String(label) == e.label) return easy_p(e, z, false);
        return nullptr;
    }
    static void centre(Param& p)                       // a range about a middle that reads as nothing: the arc from there
    {
        p.neutral = p.min < 0 && p.max > 0 ? 0 : p.min;
        p.resettable = p.neutral != p.min;
        if (p.resettable || p.min > 64 || p.max < 64 || !p.show.text) return;
        const juce::String t = p.text(64);
        if (t == "0" || t == "C" || t == "0 dB" || t == "0 cent" || t.contains("=")) { p.neutral = 64; p.resettable = true; }
    }
    P prog_p(const juce::String& label, const std::vector<int>& at, int min, int max, ed::Show show)
    {
        auto p = std::make_shared<Param>();
        p->label = label;
        p->min = min;
        p->max = max;
        p->show = std::move(show);
        centre(*p);
        p->get = [this, at] { return prog_value(at); };
        p->set = [this, at, label](int v) { edit_prog(at, label, v); };
        return p;
    }

    // ---- the page: modules of controls ----
    Module* module(const juce::String& title, juce::Colour c, int span = 1)
    {
        modules.push_back(std::make_unique<Module>(title, c, span));
        body.addAndMakeVisible(*modules.back());
        return modules.back().get();
    }
    std::string page_key()
    {
        const Page& pg = page_of(page);
        std::string k = page.toStdString() + "|" + model.prog + "|";
        if (pg.program) {
            const auto it = model.pparams.find(model.prog);
            k += it == model.pparams.end() ? "-" : model.a5000() ? "5" : "4";
            for (int e = 0; it != model.pparams.end() && e < model.nfx(); e++) k += "," + std::to_string(prog_value({1, 21, e, 4, 0, 0}).value_or(0));
            const auto p = model.programs.find(model.prog);
            return k + (p == model.programs.end() ? "" : p->second.name);
        }
        k += model.sel.sample + "/" + std::to_string(model.sel.idx) + "/" + (picked.size() > 1 ? "+" : "1") + std::to_string(picked.size());
        return k + (model.samples.count(model.sel.sample) ? "!" : "?");
    }
    void build_page()
    {
        const std::string k = page_key();
        for (size_t i = 0; i < page_tabs.size(); i++) { page_tabs[i]->getProperties().set("on", page == PAGES[i].title); page_tabs[i]->repaint(); }
        for (auto& b : upper_tabs) { b->getProperties().set("on", b->getButtonText() == upper); b->repaint(); }
        if (k == built) return;
        built = k;
        const auto at = vp.getViewPosition();
        modules.clear();
        const Page& pg = page_of(page);
        if (pg.program) build_program(pg.group);
        else if (const auto z = primary()) build_zone(pg.group, *z);
        else module(model.programs.empty() ? "Nothing read yet" : "No zone selected", th::DIM, 2)
                 ->add(std::make_unique<TextLine>(model.programs.empty() ? "Click Read memory at the top right to load the sampler's programs, samples and banks."
                                                                         : "Click a zone on the map to edit it. Shift-click or drag a rectangle to select several and edit them together.", 36));
        layout_page();
        vp.setViewPosition(at);
        for (auto& b : {&copy, &paste}) b->repaint();
    }
    // the parameters named, in this order, into a module; what a page's modules leave out goes into one at its end
    using Pick = std::function<P(const char*)>;
    void fill(Module* m, const Pick& pick, std::initializer_list<const char*> labels, juce::Colour c) { for (const char* l : labels) if (const P p = pick(l)) m->add(make_control(p, c)); }

    void build_zone(const juce::String& grp, const Zone& z)
    {
        const juce::Colour c = page_colour(grp);
        std::set<juce::String> used;
        if (grp == "In this program") {
            const Pick pick = [&](const char* l) -> P { used.insert(l); for (const auto& e : ed::easy_params()) if (juce::String(l) == e.label) return easy_p(e, z, true); return nullptr; };
            fill(module("Level and pitch", c), pick, {"Level offset", "Pan offset", "Coarse tune offset", "Fine tune offset", "Velocity sensitivity"}, c);
            fill(module("Limits", c), pick, {"Key limit low", "Key limit high", "Velocity limit low", "Velocity limit high", "Key shift"}, c);
            fill(module("Filter and envelope", c), pick, {"Cutoff offset", "Resonance offset", "AEG attack offset", "AEG decay offset", "AEG release offset"}, c);
            fill(module("Voice", c), pick, {"MIDI channel", "Alternate group"}, c);
            Module* rest = nullptr;
            for (const auto& e : ed::easy_params()) if (!used.count(e.label)) { if (!rest) rest = module("More", c); rest->add(make_control(easy_p(e, z, true), c)); }
            return;
        }
        std::map<juce::String, P> ps;
        std::vector<juce::String> order;
        for (const auto& s : ed::sample_params()) if (grp == s.group) { ps[s.label] = sample_p(s, z, true); order.push_back(s.label); }
        const Pick pick = [&](const char* l) -> P { used.insert(l); const auto it = ps.find(l); return it == ps.end() ? nullptr : it->second; };
        const auto envelope = [&](const char* title, const std::string& n, const juce::String& extra) {
            Module* m = module(title, c, 2);
            const auto q = [&](const char* w) { return pick((n + " " + w).c_str()); };
            const bool amp = n == "AEG";
            m->add(std::make_unique<EnvGraph>(EnvGraph::Refs{q("attack rate"), q("decay rate"), q("release rate"), amp ? nullptr : q("initial level"), amp ? nullptr : q("attack level"),
                                                             q("sustain level"), amp ? nullptr : q("release level")}, c));
            for (const auto& l : order) if (l.startsWith(juce::String(n) + " ") || l == extra) { used.insert(l); m->add(make_control(ps[l], c)); }
        };
        if (grp == "Mapping") {
            Module* nm = module("Sample name", c);
            auto line = std::make_unique<NameLine>(juce::String(z.sample), 16);
            line->on_run = [this, from = z.sample](const juce::String& t) { history.clear(); model.rename_sample(from, t.toStdString()); };
            nm->add(std::move(line));
            nm->add(std::make_unique<TextLine>("Up to 16 characters. Programs and banks that use the sample follow.", 18));
            if (!z.bank.empty()) {
                Module* bk = module("Bank " + juce::String(z.bank), c);
                auto bl = std::make_unique<ButtonLine>();
                bl->add("Take this sample out", [this, bank = z.bank, name = z.sample] { history.clear(); model.remove_from_bank(bank, name); });
                bl->add("Put a sample in" + ELLIPSIS, [this, bank = z.bank] { bank_menu(bank); });
                bk->add(std::move(bl));
                bk->add(std::make_unique<TextLine>("Taken out, it stays in memory as a sample of its own.", 18));
            }
            fill(module("Keys", c), pick, {"Key cross-fade", "Key low", "Key high", "Root key"}, c);
            fill(module("Velocity", c), pick, {"Velocity low", "Velocity high", "Velocity x-fade low", "Velocity x-fade high"}, c);
            fill(module("Voice", c), pick, {"Mono", "MIDI receive channel", "Alternate group"}, c);
            Module* arr = module("Arrange the selected zones", c);
            auto b = std::make_unique<ButtonLine>();
            const bool several = picked.size() > 1;
            b->add("One key each", [this] { arrange(10); }, several);
            b->add("Fill the gaps", [this] { arrange(11); }, several);
            b->add("Velocity layers", [this] { arrange(12); }, several);
            b->add("Root from the name", [this] { arrange(15); });
            arr->add(std::move(b));
        } else if (grp == "Pitch") {
            envelope("Pitch envelope", "PEG", {});
            fill(module("Tuning", c), pick, {"Fixed pitch", "Coarse tune", "Fine tune", "Random pitch", "Sampling rate"}, c);
            fill(module("Stereo and detune", c), pick, {"Detune", "Dephase", "Expand width"}, c);
            fill(module("Bend and portamento", c), pick, {"Pitch bend type", "Portamento type", "Pitch bend range", "Portamento rate", "Portamento time"}, c);
        } else if (grp == "Filter") {
            Module* f = module("Filter", c);
            f->add(std::make_unique<FilterGraph>(pick("Filter type"), pick("Cutoff"), pick("Resonance / width"), pick("Cutoff distance"), pick("Filter gain"), c));
            fill(f, pick, {"Filter type", "Cutoff", "Resonance / width", "Filter gain", "Cutoff distance", "Cutoff velocity", "Resonance velocity"}, c);
            envelope("Filter envelope", "FEG", {});
            Module* q = module("EQ", c);
            q->add(std::make_unique<EqGraph>(pick("EQ type"), pick("EQ frequency"), pick("EQ gain"), pick("EQ width"), c));
            fill(q, pick, {"EQ type", "EQ frequency", "EQ gain", "EQ width"}, c);
            Module* s = module("Cutoff over the keyboard", c);
            s->add(std::make_unique<ScaleGraph>(pick("Key scaling point 1"), pick("Key scaling point 2"), pick("Key scaling level 1"), pick("Key scaling level 2"), c));
            fill(s, pick, {"Key scaling point 1", "Key scaling level 1", "Key scaling point 2", "Key scaling level 2"}, c);
        } else if (grp == "Amplitude") {
            envelope("Amplitude envelope", "AEG", {});
            fill(module("Level", c), pick, {"Level", "Pan", "Velocity sensitivity", "Velocity low limit", "Velocity offset"}, c);
            Module* s = module("Level over the keyboard", c);
            s->add(std::make_unique<ScaleGraph>(pick("Level scaling point 1"), pick("Level scaling point 2"), pick("Level scaling level 1"), pick("Level scaling level 2"), c));
            fill(s, pick, {"Level scaling point 1", "Level scaling level 1", "Level scaling point 2", "Level scaling level 2"}, c);
        } else if (grp == "LFO") {
            Module* m = module("LFO", c);
            m->add(std::make_unique<LfoGraph>(pick("LFO wave"), pick("LFO speed"), pick("LFO delay"), c));
            fill(m, pick, {"LFO wave", "LFO key sync", "LFO speed", "LFO delay"}, c);
            fill(module("Depth", c), pick, {"Pitch phase invert", "Cutoff phase invert", "Pitch depth", "Cutoff depth", "Amplitude depth"}, c);
        } else if (grp == "Wave") {
            fill(module("Playback", c), pick, {"Loop mode", "Start", "End", "Loop start", "Loop end", "Loop tempo", "Start velocity"}, c);
            build_wave_tools(z, c);
        } else if (grp == "Output") {
            fill(module("Output 1", c), pick, {"Output 1", "Output 1 level"}, c);
            fill(module("Output 2", c), pick, {"Output 2", "Output 2 level"}, c);
        } else if (grp == "Controls") {
            Module* m = module("Controllers of this sample", c, 99);
            for (int i = 0; i < 6; i++) {
                const std::string n = "Control " + std::to_string(i + 1);
                m->add(std::make_unique<MatrixLine>(i, pick((n + " device").c_str()), pick((n + " function").c_str()), pick((n + " type").c_str()), pick((n + " range").c_str()), c));
            }
        }
        Module* rest = nullptr;
        for (const auto& l : order) if (!used.count(l)) { if (!rest) rest = module("More", c); rest->add(make_control(ps[l], c)); }
    }
    void build_wave_tools(const Zone& z, juce::Colour c)
    {
        static int trim_mode = 3, tempo = 0, variation = 0, remix_slices = 0, slice_mode = 0, none = 0;
        Module* w = module("Sample file", c);
        auto wb = std::make_unique<ButtonLine>();
        wb->add("Save as WAV" + ELLIPSIS, [this, name = z.sample] { export_wav(name); });
        w->add(std::move(wb));
        w->add(std::make_unique<TextLine>("16-bit, with its sampling rate, root key and loop.", 18));
        if (!z.bank.empty()) { module("Tools", c)->add(std::make_unique<TextLine>("This sample plays through the bank " + juce::String(z.bank) + ". Add the sample itself to a program to trim, remix or slice it.", 50)); return; }
        juce::StringArray tempos{"Find the tempo"};
        for (int b = 60; b <= 200; b++) tempos.add(juce::String(b) + " BPM");
        Module* t = module("Auto trim and loop", c);
        auto tl = std::make_unique<ToolLine>(juce::StringArray{"Trim the silence only", "Loop the whole (phrases)", "Find a sustain loop (tones)", "Loop whole bars (beats)"}, trim_mode, tempos, tempo, "Trim and loop");
        tl->on_run = [this, z](int mode, int bpm) { model.auto_trim_loop(z, mode, bpm > 0 ? 59 + bpm : 0); };
        t->add(std::move(tl));
        t->add(std::make_unique<TextLine>("Sets the start, end and loop, and makes a program with the sample. The tempo is for bars.", 34));
        Module* s = module("Slice to keys", c);
        auto sl = std::make_unique<ToolLine>(juce::StringArray{"At the hits", "4 slices", "8 slices", "16 slices", "32 slices", "64 slices"}, slice_mode, juce::StringArray{}, none, "Slice");
        sl->on_run = [this, z](int mode, int) { model.slice_to_keys(z, mode ? 2 << mode : 0, 36); };
        s->add(std::move(sl));
        s->add(std::make_unique<TextLine>("Each slice becomes a sample on its own key from C1 up, in a new program. This sample stays as it is.", 34));
        Module* r = module("Loop remix", c);
        auto rl = std::make_unique<ToolLine>(juce::StringArray{"Normal 1", "Normal 2", "Reverse 1", "Reverse 2", "Break", "LoFi", "Pitch", "Gate"}, variation, juce::StringArray{"8 slices", "16 slices"}, remix_slices, "Remix");
        rl->on_run = [this, z](int var, int n) { history.clear(); model.loop_remix(z, var, n == 1 ? 16 : 8); };
        r->add(std::move(rl));
        r->add(std::make_unique<TextLine>("Shuffles the loop into a new sample that takes this one's place in the program.", 34));
    }
    void build_program(const juce::String& grp)
    {
        const juce::Colour c = th::PROGRAM;
        const auto pit = model.programs.find(model.prog);
        if (pit == model.programs.end()) { module("Nothing read yet", th::DIM, 2)->add(std::make_unique<TextLine>("Click Read memory at the top right to load the sampler's programs, samples and banks.", 36)); return; }
        if (model.pparams.find(model.prog) == model.pparams.end()) {
            module("Reading the program's settings" + ELLIPSIS, th::DIM, 2);
            model.read_program_params(model.prog);
            return;
        }
        const bool a5 = model.a5000();
        std::vector<int> types;
        for (int e = 0; e < model.nfx(); e++) types.push_back(prog_value({1, 21, e, 4, 0, 0}).value_or(0));
        std::map<juce::String, P> ps;
        std::vector<std::pair<juce::String, P>> order;
        std::set<juce::String> used;
        for (const auto& q : ed::prog_params()) {
            if (q.a5000 && !a5) continue;
            const P p = prog_p(q.label, {1, q.p2, q.p3, q.p4, 0, 0}, q.min, q.pfunc ? (a5 ? 128 : 71) : q.max, ed::prog_show(q, types));
            ps[q.label] = p;
            if (grp == q.tab) order.push_back({q.label, p});
        }
        const Pick pick = [&](const char* l) -> P { used.insert(l); const auto it = ps.find(l); return it == ps.end() ? nullptr : it->second; };
        if (grp == "Program") {
            Module* nm = module("Program name", c);
            auto line = std::make_unique<NameLine>(juce::String(pit->second.name), 8);
            line->on_run = [this, pn = model.prog](const juce::String& t) { model.rename_program(pn, t.toStdString()); };
            nm->add(std::move(line));
            nm->add(std::make_unique<TextLine>("Up to 8 characters.", 18));
            fill(module("Level and pitch", c), pick, {"Program level", "Transpose", "S/H speed"}, c);
            fill(module("Portamento", c), pick, {"Portamento type", "Portamento rate", "Portamento time"}, c);
            used.insert("Effect 1-3 connection");
            used.insert("Effect 4-6 connection");      // (on the Effects page)
        } else if (grp == "Effects") {
            for (int i = 0; i < (a5 ? 2 : 1); i++) {
                const P conn = pick(i ? "Effect 4-6 connection" : "Effect 1-3 connection");
                if (!conn) continue;
                Module* m = module(i ? "Connection of effects 4 to 6" : "Connection of effects 1 to 3", c, a5 ? 1 : 99);
                m->add(std::make_unique<RouteView>(conn, i ? 4 : 1, c));
                m->add(std::make_unique<Choice>(conn));
            }
            for (int e = 0; e < model.nfx(); e++) {
                const FxTypeDef& t = ed::fx_type(types[size_t(e)]);
                Module* m = module("FX " + juce::String(e + 1) + "   " + t.name, c);
                m->add(std::make_unique<FxType>([this, e] { return prog_value({1, 21, e, 4, 0, 0}).value_or(0); }, [this, e](int type) { edit_fx_type(e, type); }));
                for (const auto& q : ed::fx_common()) {
                    const P p = prog_p(q.label, {1, 21, e, q.p4, 0, 0}, q.min, q.max, ed::fx_common_show(q));
                    if (q.p4 == 0) m->set_power(p); else m->add(make_control(p, th::DIM));
                }
                for (int k = 0; k < t.count; k++) {
                    const auto& q = ed::fx_param(t, k);
                    auto p = std::make_shared<Param>();
                    p->label = q.name;
                    p->min = q.min;
                    p->max = q.max;
                    p->show = ed::fx_show(q.name, q.min, q.max);
                    centre(*p);
                    p->get = [this, e, k] { return fx_value(e, k); };
                    p->set = [this, e, k, label = p->label](int v) { edit_fx(e, k, label, v); };
                    m->add(make_control(p, c));
                }
            }
        } else if (grp == "Program LFO") {
            Module* m = module("Program LFO", c, 2);
            m->add(std::make_unique<LfoGraph>(pick("LFO wave"), pick("LFO tempo"), nullptr, c));
            fill(m, pick, {"LFO wave", "LFO initial phase", "LFO sync", "LFO tempo", "LFO cycle", "LFO reset MIDI channel", "LFO reset note"}, c);
            Module* s = module("Step wave", c, 2);
            std::vector<P> steps;
            for (int i = 1; i <= 16; i++) if (const P p = pick(("Step " + std::to_string(i)).c_str())) steps.push_back(p);
            s->add(std::make_unique<StepBars>(steps, c));
            fill(s, pick, {"Step wave: total steps", "Step wave: slope"}, c);
        } else if (grp == "Program controls") {
            Module* m = module("Controllers of this program", c, 3);
            for (int i = 0; i < 4; i++) {
                const std::string n = "Control " + std::to_string(i + 1);
                m->add(std::make_unique<MatrixLine>(i, pick((n + " device").c_str()), pick((n + " function").c_str()), pick((n + " type").c_str()), pick((n + " range").c_str()), c));
            }
        } else if (grp == "AD input") {
            {
                Module* n = module("Live effects", c);
                n->add(std::make_unique<TextLine>("Makes a new program that plays the audio input through effects 1, 2 and 3.", 34));
                auto b = std::make_unique<ButtonLine>();
                b->add("New program" + ELLIPSIS, [this] { live_menu(); });
                n->add(std::move(b));
            }
            fill(module("Input", c), pick, {"AD input", "Source"}, c);
            fill(module("Left", c), pick, {"L output 1", "L output 2", "L pan", "L output 1 level", "L output 2 level"}, c);
            fill(module("Right", c), pick, {"R output 1", "R output 2", "R pan", "R output 1 level", "R output 2 level"}, c);
        } else if (grp == "MIDI") {
            Module* m = module("Per MIDI channel", c, 3);
            std::vector<P> cells;
            for (int row = 1; row <= 2; row++)
                for (const auto& q : ed::prog_params()) if (grp == q.tab && q.p2 == row && !(q.a5000 && !a5)) { cells.push_back(ps[q.label]); used.insert(q.label); }
            m->add(std::make_unique<ToggleGrid>(cells, juce::StringArray{"Program resets controllers", "Note-on toggles notes"}, c));
        }
        Module* rest = nullptr;
        for (const auto& [l, p] : order) if (!used.count(l)) { if (!rest) rest = module("More", c); rest->add(make_control(p, c)); }
    }

    // ---- what can be done to the selected zones ----
    void select(std::set<ZoneKey> k, const ZoneKey& prim) override
    {
        {
            std::lock_guard<std::recursive_mutex> l(model.m);
            picked = std::move(k);
            model.sel = {prim.first, prim.second};
            refresh_values();
            build_page();
        }
        map.repaint();
    }
    void select_all()
    {
        std::set<ZoneKey> k;
        for (const auto& z : model.zones(model.prog)) k.insert(key_of(z));
        if (!k.empty()) select(k, model.sel.sample.empty() ? *k.begin() : ZoneKey{model.sel.sample, model.sel.idx});
    }
    void arrange(int how)
    {
        auto zs = picked_zones();
        if (zs.empty()) return;
        if (how == 10 || how == 12) std::stable_sort(zs.begin(), zs.end(), [](const Zone& a, const Zone& b) { return a.sample < b.sample; });
        std::vector<Range> r;
        for (const auto& z : zs) r.push_back({z.raw.kl, z.raw.kh, z.raw.vl, z.raw.vh, z.orig});
        int low = 127, named = 0;
        for (const auto& x : r) low = std::min(low, x.kl);
        if (how == 10) edtools::chromatic(r, low ? low : 36);
        if (how == 11) edtools::fill_gaps(r);
        if (how == 12) edtools::velocity_layers(r);
        if (how == 13) for (auto& x : r) { x.kl = 0; x.kh = 127; }
        if (how == 14) for (auto& x : r) { x.vl = 0; x.vh = 127; }
        if (how == 15) for (size_t i = 0; i < r.size(); i++) if (const auto n = edtools::note_from_name(zs[i].sample)) { r[i].orig = *n; named++; }
        if (how == 15 && !named) { say("No note in the names of the selected samples (as in PIANO C3)."); return; }
        std::vector<std::pair<Zone, Range>> to;
        for (size_t i = 0; i < zs.size(); i++) to.push_back({zs[i], r[i]});
        static const std::map<int, const char*> t = {{10, "One key each"}, {11, "Fill the gaps"}, {12, "Velocity layers"}, {13, "Whole keyboard"}, {14, "Whole velocity range"}, {15, "Root from the name"}};
        as_one(t.at(how), [&] { set_ranges(to, t.at(how)); });
    }
    void nudge(int dk, int dv)
    {
        const auto zs = picked_zones();
        std::vector<Range> r;
        for (const auto& z : zs) r.push_back({z.raw.kl, z.raw.kh, z.raw.vl, z.raw.vh, z.orig});
        dk = edtools::clamp_shift(r, dk);
        dv = edtools::clamp_vel_shift(r, dv);
        if (zs.empty() || (!dk && !dv)) return;
        std::vector<std::pair<Zone, Range>> to;
        for (size_t i = 0; i < zs.size(); i++) to.push_back({zs[i], {r[i].kl + dk, r[i].kh + dk, r[i].vl + dv, r[i].vh + dv, std::clamp(r[i].orig + dk, 0, 127)}});
        as_one("Move zones", [&] { set_ranges(to, "Move zones"); });
    }
    void remove_selected()
    {
        const std::string pn = model.prog;
        std::vector<EditorModel::Entry> gone;
        {
            std::lock_guard<std::recursive_mutex> l(model.m);
            std::set<int> idx;
            for (const auto& z : picked_zones()) idx.insert(z.idx);
            for (int i : idx) gone.push_back(model.programs[pn].entries[size_t(i)]);
            picked.clear();
            model.sel = {};
        }
        if (gone.empty()) return;
        const auto redo_fn = [this, pn, gone] { for (const auto& e : gone) model.link(pn, e.name, e.type, false); };
        as_one(gone.size() == 1 ? "Remove " + juce::String(gone[0].name) : "Remove " + juce::String(int(gone.size())) + " entries",
               [&] { record("", "", [this, pn, gone] { for (const auto& e : gone) model.relink(pn, e); }, redo_fn); });
        redo_fn();
        refresh();
    }
    void zone_menu(int key) override
    {
        const int n = int(picked.size());
        const auto z = primary();
        juce::PopupMenu m;
        if (n) {
            m.addSectionHeader(n == 1 && z ? juce::String(z->sample) : juce::String(n) + " zones");
            m.addItem(1, "Play the root key");
            m.addSeparator();
            m.addItem(10, "One key each", n > 1);
            m.addItem(11, "Fill the gaps between roots", n > 1);
            m.addItem(12, "Stack as velocity layers", n > 1);
            m.addItem(13, "Whole keyboard");
            m.addItem(14, "Whole velocity range");
            m.addItem(15, "Root from the sample's name");
            m.addSeparator();
            m.addItem(20, "Edit the waveform");
            if (n == 1 && z) sample_items(m, z->sample);
            m.addSeparator();
            m.addItem(2, z && !z->bank.empty() ? "Remove the bank from the program" : "Remove from the program");
        } else {
            m.addItem(3, "Select all zones", !map.zones().empty());
            m.addItem(4, "Import files" + ELLIPSIS, !model.programs.empty());
        }
        m.showMenuAsync(juce::PopupMenu::Options(), [this, key, sample = z ? z->sample : std::string(), alive = juce::Component::SafePointer<EditorView>(&view)](int r) {
            if (!alive || !r) return;
            if (r == 1) audition(-1);
            else if (r == 2) remove_selected();
            else if (r == 3) select_all();
            else if (r == 4) browser.import.triggerClick();
            else if (r == 20) set_upper("Waveform");
            else if (r >= 100) sample_action(r, sample);
            else arrange(r);
        });
        juce::ignoreUnused(key);
    }
    // The sampler plays the program chosen on its panel (or by the host): the one shown here is chosen when it is opened, or when it is
    // first played from here.
    std::string cued;
    void cue()
    {
        if (cued == model.prog || model.prog.empty() || model.programs.empty()) return;
        cued = model.prog;
        proc.play_program(juce::String(cued).getIntValue() - 1);
    }
    void live_menu()                                   // a program for the audio input: which effects to begin with
    {
        juce::PopupMenu m;
        m.addSectionHeader("New live effects program");
        for (size_t i = 0; i < EditorModel::live_chains().size(); i++) m.addItem(int(i) + 1, EditorModel::live_chains()[i].title);
        m.showMenuAsync(juce::PopupMenu::Options(), [this, alive = juce::Component::SafePointer<EditorView>(&view)](int r) { if (alive && r) live_fx(r - 1); });
    }
    void live_fx(int chain)
    {
        model.make_live_fx(chain, [this, alive = juce::Component::SafePointer<EditorView>(&view)](const std::string&) {
            if (!alive) return;
            picked.clear();
            cued.clear();
            cue();                                     // the sampler plays it now
            set_page("Effects");
        });
    }
    void play(int key, bool on, int velocity) override { if (on) cue(); proc.play_note(key, on, velocity); }
    void audition(int key) override
    {
        const auto z = primary();
        if (key < 0) key = z ? z->orig : 60;
        if (z) key = std::clamp(key, z->k0, std::max(z->k0, z->k1));
        if (sounding) play(sounding->first, false, 0);
        play(key, true, z ? std::clamp(100, z->v0, std::max(z->v0, z->v1)) : 100);
        sounding = {key, juce::Time::currentTimeMillis() + 900};
    }
    void add_objects(int type, const juce::StringArray& names) override
    {
        const std::string pn = model.prog;
        if (model.programs.empty()) { say("Read the sampler's memory first."); return; }
        std::vector<std::pair<std::string, int>> in;
        std::set<std::string> banks_done;              // a sample that belongs to a bank goes in as its bank (once)
        for (const auto& n : names) {
            const std::string b = type == 16 ? model.bank_of_sample(n.toStdString()) : std::string();
            const std::string what = b.empty() ? n.toStdString() : b;
            const int t = b.empty() ? type : 17;
            if (!b.empty() && !banks_done.insert(b).second) continue;
            if (model.in_program(pn, what, t)) { say(juce::String(what) + " is in this program already."); continue; }
            model.link(pn, what, t, true, b.empty() ? "" : "Added the bank " + b + ": " + n.toStdString() + " belongs to it, and the sampler links the bank.");
            in.push_back({what, t});
        }
        if (in.empty()) return;
        as_one("Add " + (in.size() == 1 ? juce::String(in[0].first) : juce::String(int(in.size())) + " entries"), [&] {
            record("", "", [this, pn, in] { for (const auto& [n, t] : in) model.link(pn, n, t, false); }, [this, pn, in] { for (const auto& [n, t] : in) model.link(pn, n, t, true); });
        });
    }
    void import(const juce::StringArray& files, int key) override
    {
        if (model.programs.empty()) { say("Read the sampler's memory first."); return; }
        std::vector<juce::File> f;
        for (const auto& x : files) if (MapView::audio_file(x)) f.push_back(juce::File(x));
        if (f.empty()) { say("Only WAV and AIFF files can be imported."); return; }
        model.import_files(f, model.prog, key);
    }
    void copy_page()
    {
        const auto z = primary();
        if (!z) return;
        clip.group = page_of(page).group;
        clip.v.clear();
        const auto& sp = ed::sample_params();
        for (size_t i = 0; i < sp.size(); i++) if (clip.group == sp[i].group && EditorModel::param_copyable(sp[i])) clip.v.push_back({int(i), zone_value(*z, sp[i])});
        say("Copied the " + page + " page of " + juce::String(z->sample) + ".");
        refresh_values();
    }
    void paste_page()
    {
        if (clip.group != page_of(page).group) return;
        const auto zs = picked_zones();
        as_one("Paste the " + page + " page", [&] {
            for (const auto& [i, v] : clip.v) {
                const auto& p = ed::sample_params()[size_t(i)];
                if (std::any_of(zs.begin(), zs.end(), [&, val = v](const Zone& z) { return zone_value(z, p) != val; })) edit_sample(zs, p, v);
            }
        });
        say("Pasted onto " + juce::String(int(zs.size())) + (zs.size() == 1 ? " zone." : " zones."));
    }

    // ---- pages and samples to files, and what a bank holds ----
    static juce::File documents() { return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory); }
    void page_file_menu()
    {
        juce::PopupMenu m;
        m.addItem(1, "Save this page to a file" + ELLIPSIS);
        m.addItem(2, "Load a page from a file" + ELLIPSIS);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(files), [this, alive = juce::Component::SafePointer<EditorView>(&view)](int r) {
            if (!alive || !r) return;
            const auto z = primary();
            if (!z) return;
            if (r == 2) {
                chooser = std::make_unique<juce::FileChooser>("Load a page of settings", documents(), "*.txt");
                chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                     [this](const juce::FileChooser& c) { if (c.getResult() != juce::File()) load_page(c.getResult()); });
                return;
            }
            const std::string grp = page_of(page).group;
            chooser = std::make_unique<juce::FileChooser>("Save the " + page + " page", documents().getChildFile(juce::File::createLegalFileName(juce::String(z->sample) + " " + page + ".txt")), "*.txt");
            chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                 [this, z = *z, grp, title = page](const juce::FileChooser& c) {
                                     if (c.getResult() == juce::File()) return;
                                     std::string err;
                                     say(model.save_page_file(z, grp, c.getResult(), err) ? "Saved the " + title + " page in " + c.getResult().getFileName() + "." : juce::String(err));
                                 });
        });
    }
    bool load_page(const juce::File& f)                // onto the selected zones, as if it had been copied
    {
        std::string err;
        std::vector<std::pair<int, int>> v;
        const juce::String grp = EditorModel::load_page_file(f, v, err);
        if (grp.isEmpty()) { say(juce::String(err)); return false; }
        clip.group = grp;
        clip.v = std::move(v);
        for (const auto& p : PAGES) if (!p.program && grp == p.group && grp != page_of(page).group) { set_page(p.title); break; }
        paste_page();
        refresh_values();
        return true;
    }
    void export_wav(const std::string& sample)
    {
        chooser = std::make_unique<juce::FileChooser>("Save the sample as a WAV file", documents().getChildFile(juce::File::createLegalFileName(juce::String(sample) + ".wav")), "*.wav");
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                             [this, sample](const juce::FileChooser& c) { if (c.getResult() != juce::File()) model.export_sample(sample, c.getResult().withFileExtension("wav")); });
    }
    // Entries for one sample, from id 100 up; sample_action() does what was picked.  A sample is in one bank at most.
    void sample_items(juce::PopupMenu& m, const std::string& sample)
    {
        m.addItem(100, "Save as WAV" + ELLIPSIS);
        const std::string in = model.bank_of_sample(sample);
        if (!in.empty()) { m.addItem(101, "Take out of the bank " + juce::String(in)); return; }
        juce::PopupMenu b;
        const auto names = bank_names();
        for (size_t i = 0; i < names.size(); i++) b.addItem(1000 + int(i), juce::String(names[i]));
        m.addSubMenu("Put into a bank", b, !names.empty());
    }
    void sample_action(int r, const std::string& sample)
    {
        if (r == 100) { export_wav(sample); return; }
        const std::string in = model.bank_of_sample(sample);
        const auto names = bank_names();
        if (r == 101 && !in.empty()) { history.clear(); model.remove_from_bank(in, sample); }
        else if (r >= 1000 && r - 1000 < int(names.size())) { history.clear(); model.add_to_bank(names[size_t(r - 1000)], sample); }
    }
    void bank_menu(const std::string& bank)
    {
        const auto free = model.samples_in_no_bank();
        juce::PopupMenu m;
        if (free.empty()) m.addItem(1, "Every sample is in a bank already", false);
        for (size_t i = 0; i < free.size(); i++) m.addItem(int(i) + 2, juce::String(free[i]));
        m.showMenuAsync(juce::PopupMenu::Options(), [this, bank, free, alive = juce::Component::SafePointer<EditorView>(&view)](int r) {
            if (alive && r > 1) { history.clear(); model.add_to_bank(bank, free[size_t(r - 2)]); }
        });
    }
    std::vector<std::string> bank_names()
    {
        std::lock_guard<std::recursive_mutex> l(model.m);
        std::set<std::string> n;
        for (const auto& o : model.objects) if (o.type == 17) n.insert(o.name);
        return {n.begin(), n.end()};
    }

    // ---- hints, meters, the notes sounding ----
    void hint(const juce::String& t) override { if (t != hint_text) { hint_text = t; view.repaint(r_status); } }
    void axis_changed() override { map.repaint(); keys.repaint(); }
    void mouseEnter(const juce::MouseEvent& e) override
    {
        for (auto* c = e.eventComponent; c && c != &body; c = c->getParentComponent())
            if (auto* k = dynamic_cast<Control*>(c); k && k->param()) {
                hint(k->param()->bank ? k->param()->label + ": the bank's value, it changes for every sample in the bank"
                                      : k->param()->label + (k->knob() ? ": drag up or down, shift for fine steps, double-click to type" : juce::String()));
                return;
            }
        if (dynamic_cast<EnvGraph*>(e.eventComponent)) hint("Drag the points: across for the rate, up for the level");
        else if (dynamic_cast<FilterGraph*>(e.eventComponent)) hint("Drag: across for the cutoff, up for the resonance");
        else hint({});
    }
    void mouseExit(const juce::MouseEvent&) override { hint({}); }
    void timerCallback() override
    {
        if (worn != theme_choice::generation) restyle();
        std::array<uint32_t, 4> now{};
        for (int k = 0; k < 128; k++) if (proc.note_held(k)) now[size_t(k >> 5)] |= 1u << (k & 31);
        if (now != notes_seen) { notes_seen = now; keys.repaint(); if (map.isVisible()) map.repaint(); }
        if (sounding && juce::Time::currentTimeMillis() > sounding->second) { play(sounding->first, false, 0); sounding.reset(); }
        bool moved = false;
        for (int c = 0; c < 2; c++) {
            const float v = std::max(proc.take_peak(c), level[c] * 0.86f), to = v < 0.0005f ? 0 : v;
            moved = moved || to != level[c];
            level[c] = to;
        }
        if (moved) view.repaint(r_meter);
        if (busy && ++pulse % 12 == 0) view.repaint(r_status);
    }

    // ---- layout ----
    void layout()
    {
        auto r = view.getLocalBounds();
        const th::Theme& st = th::style();
        r_top = r.removeFromTop(st.marks_header ? 58 : 50);
        r_status = r.removeFromBottom(24);
        browser.setBounds(r.removeFromLeft(232));
        {
            auto t = st.marks_header ? r_top.withTrimmedTop(6).reduced(10, 11) : r_top.reduced(10, 10);
            title_w = 200;
            if (st.marks_header) {
                title_w = 90 + th::display(26).getStringWidth("PROGRAMS AND SAMPLES");
                if (title_w > view.getWidth() - (live.isVisible() ? 700 : 610)) title_w = 80;   // (no room: the three marks alone)
            }
            t.removeFromLeft(title_w - 10);
            prev.setBounds(t.removeFromLeft(28)); t.removeFromLeft(4);
            prog_box.setBounds(t.removeFromLeft(st.marks_header ? 170 : 200)); t.removeFromLeft(4);
            next.setBounds(t.removeFromLeft(28)); t.removeFromLeft(16);
            undo_b.setBounds(t.removeFromLeft(58)); t.removeFromLeft(4);
            redo_b.setBounds(t.removeFromLeft(58));
            if (live.isVisible()) { t.removeFromLeft(12); live.setBounds(t.removeFromLeft(76)); }
            read.setBounds(t.removeFromRight(120)); t.removeFromRight(8);
            size_box.setBounds(t.removeFromRight(100)); t.removeFromRight(14);
            r_meter = t.removeFromRight(std::min(120, std::max(0, t.getWidth() - 10)));
        }
        const int up = std::clamp(view.getHeight() * proc.ed_split.load() / 100, 230, std::max(230, view.getHeight() - 230)) - r_top.getBottom();
        auto u = r.removeFromTop(up);
        r_utabs = u.removeFromTop(st.underline_tabs ? 36 : 40);
        auto ut = r_utabs.reduced(8, 0);
        for (auto& b : upper_tabs) b->setBounds(ut.removeFromLeft(92).reduced(0, st.underline_tabs ? 0 : 4));
        auto tools = r_utabs.reduced(8, 5);
        zoom_zones.setBounds(tools.removeFromRight(84)); tools.removeFromRight(6);
        fit.setBounds(tools.removeFromRight(76));
        const bool m = upper == "Keymap", t = upper == "Zones", w = upper == "Waveform";
        fit.setVisible(!t);
        zoom_zones.setVisible(!t);
        r_zone = r_utabs.withTrimmedLeft(300).withTrimmedRight(t ? 10 : 184);
        keys.setBounds(u.removeFromBottom(64));
        u.removeFromBottom(1);
        map.setBounds(u);
        table.setBounds(u);
        wave.setBounds(u);
        map.setVisible(m);
        table.setVisible(t);
        wave.setVisible(w);
        split.setBounds(r.removeFromTop(9));
        tab_groups.clear();
        if (st.one_tab_row) {
            // the tabs' widths by their names; the program's pages on a second line when they do not fit
            const juce::Font f = th::ui(13, true);
            int need = 24 + 176 + 16;
            for (auto& b : page_tabs) need += f.getStringWidth(b->getButtonText()) + 16;
            const bool two = need > r.getWidth();
            r_ptabs = r.removeFromTop(two ? 62 : 34);
            int x = r_ptabs.getX() + 8, y = r_ptabs.getY();
            for (size_t i = 0; i < page_tabs.size(); i++) {
                if (i && PAGES[i].program != PAGES[i - 1].program) { if (two) { x = r_ptabs.getX() + 8; y += 31; } else x += 24; }
                const int bw = f.getStringWidth(page_tabs[i]->getButtonText()) + (two ? 20 : 16);
                page_tabs[i]->setBounds(x, y, bw, two ? 31 : 34);
                x += bw;
            }
            auto cp = r_ptabs.withHeight(34).reduced(8, 4);
            files.setBounds(cp.removeFromRight(48)); cp.removeFromRight(4);
            paste.setBounds(cp.removeFromRight(56)); cp.removeFromRight(4);
            copy.setBounds(cp.removeFromRight(56));
        } else {
        // the pages' tabs, as the page has them: a row for the sample's and one for the whole program's, each under its name; a row that
        // does not fit goes on to the next line, and copy / paste / file sit at the end of the last (or on their own)
            constexpr int TH = 34;
            const juce::Font f = th::ui(13, true);
            const int left = r.getX() + 8, right = r.getRight() - 8, top = r.getY() + 2;
            int x = left, y = top;
            for (size_t i = 0; i < page_tabs.size(); i++) {
                if (i == 0 || PAGES[i].program != PAGES[i - 1].program) {
                    if (i) { x = left; y += TH; }
                    const bool p = PAGES[i].program;
                    const juce::String name = p ? "Whole program" : "Sample";
                    const int gw = th::display(16).getStringWidth(name.toUpperCase()) + (p ? 26 : 14);
                    tab_groups.push_back({{x, y, gw, TH}, name});
                    x += gw;
                }
                const int bw = f.getStringWidth(page_tabs[i]->getButtonText()) + 24;
                if (x + bw > right) { x = left; y += TH; }
                page_tabs[i]->setBounds(x, y, bw, TH);
                x += bw;
            }
            constexpr int TOOLS = 56 + 4 + 56 + 4 + 56;
            if (x + 12 + TOOLS > right) y += TH;
            auto cp = juce::Rectangle<int>(right - TOOLS, y + 3, TOOLS, TH - 6);
            files.setBounds(cp.removeFromRight(56)); cp.removeFromRight(4);
            paste.setBounds(cp.removeFromRight(56)); cp.removeFromRight(4);
            copy.setBounds(cp.removeFromRight(56));
            r_ptabs = r.removeFromTop(y + TH + 6 - r.getY());
        }
        vp.setBounds(r);
        layout_page();
        view.repaint();
    }
    void layout_page()
    {
        constexpr int G = 10, COL = 366;
        const int W = std::max(300, vp.getWidth() - vp.getScrollBarThickness());
        const int cols = std::max(1, (W - G) / (COL + G)), cw = (W - G) / cols - G;
        std::vector<int> bottom(size_t(cols), G);
        std::vector<Module*> todo;
        for (auto& m : modules) todo.push_back(m.get());
        while (!todo.empty()) {
            int best = 0, by = 1 << 30, hole = 0, span = 1;
            const auto place = [&](const Module* m) {
                span = std::clamp(m->span, 1, cols);
                by = 1 << 30;
                for (int c = 0; c + span <= cols; c++) {
                    const auto [lo, hi] = std::minmax_element(bottom.begin() + c, bottom.begin() + c + span);
                    if (*hi < by) { by = *hi; best = c; hole = *hi - *lo; }
                }
            };
            auto it = todo.begin();
            place(*it);
            if (hole > 100)                            // a wide one that would leave a hole: a narrow one from further down fills it
                if (const auto n = std::find_if(it, todo.end(), [](const Module* m) { return m->span == 1; }); n != todo.end()) { it = n; place(*it); }
            Module* m = *it;
            todo.erase(it);
            const int h = m->layout(span * cw + (span - 1) * G);
            m->setTopLeftPosition(G + best * (cw + G), by);
            std::fill(bottom.begin() + best, bottom.begin() + best + span, by + h + G);
        }
        body.setSize(W, *std::max_element(bottom.begin(), bottom.end()));
    }

    void paint(juce::Graphics& g)
    {
        g.fillAll(th::BG);
        g.setColour(th::BAR);
        g.fillRect(r_top);
        g.fillRect(r_utabs);
        g.fillRect(r_ptabs);
        g.fillRect(r_status);
        if (!th::style().marks_header) {
            g.setColour(th::TEXT);
            g.setFont(th::ui(17, true));
            g.drawText("A-Series", 14, 0, 80, r_top.getHeight(), juce::Justification::centredLeft);
            g.setColour(th::DIM);
            g.setFont(th::ui(12.5f));
            g.drawText(proc.is_a5000() ? "A5005 editor" : "A4004 editor", 92, 1, 100, r_top.getHeight(), juce::Justification::centredLeft);
        } else {
        // the page's head: the ink bar, the three marks, the title
        g.setColour(th::TEXT);
        g.fillRect(0, 0, view.getWidth(), 6);
        const float cy = 6 + float(r_top.getHeight() - 6) / 2;
        g.setColour(juce::Colour(0xFFD52A1E));
        g.fillEllipse(14, cy - 7, 14, 14);
        g.setColour(juce::Colour(0xFF1E4FA3));
        g.fillRect(33.0f, cy - 7, 14.0f, 14.0f);
        juce::Path tri;
        tri.addTriangle(52, cy + 7, 68, cy + 7, 60, cy - 7);
        g.setColour(juce::Colour(0xFFF2BF1D));
        g.fillPath(tri);
        if (title_w > 100) {
            g.setColour(th::TEXT);
            g.setFont(th::display(26));
            g.drawText("PROGRAMS AND SAMPLES", 78, 6, title_w - 80, r_top.getHeight() - 6, juce::Justification::centredLeft);
        }
        }
        // the output's level, -48 dB to full
        for (int c = 0; c < 2; c++) {
            const auto r = r_meter.toFloat().withHeight(5).translated(0, float(r_meter.getHeight()) / 2 - 7 + 9 * float(c));
            const float db = level[c] > 0 ? 20 * std::log10(level[c]) : -100.0f, w = std::clamp((db + 48) / 48, 0.0f, 1.0f);
            g.setColour(th::METER);
            g.fillRoundedRectangle(r, 2);
            g.setColour(db > -0.5f ? th::WARN : th::AMP);
            g.fillRoundedRectangle(r.withWidth(r.getWidth() * w), 2);
        }
        // the zone shown below
        g.setFont(th::ui(12.5f));
        if (!model.sel.sample.empty())
            if (const auto z = primary()) {
                const juce::String t = (picked.size() > 1 ? juce::String(int(picked.size())) + " zones selected, showing " : juce::String()) + juce::String(z->sample) +
                                       (z->bank.empty() ? juce::String() : " in bank " + juce::String(z->bank)) + "   " + ed::note_name(z->k0) + juce::String::fromUTF8("–") + ed::note_name(z->k1) +
                                       "   root " + ed::note_name(z->orig);
                g.setColour(z->bank.empty() ? th::DIM : th::BANK_TEXT);
                g.drawFittedText(t, r_zone, juce::Justification::centredRight, 1, 0.85f);
            }
        // the tab rows' names, the whole program's marked red; the rules above and below
        for (const auto& [r, t] : tab_groups) {
            const bool p = t == "Whole program";
            if (p) { g.setColour(th::WARN); g.fillRect(r.getX(), r.getY(), 6, r.getHeight()); }
            g.setColour(th::DIM);
            g.setFont(th::display(16));
            g.drawText(t.toUpperCase(), r.withTrimmedLeft(p ? 12 : 0), juce::Justification::centredLeft);
        }
        if (th::style().one_tab_row) {                 // the two groups on one line: a rule between them
            for (size_t i = 1; i < page_tabs.size(); i++)
                if (PAGES[i].program != PAGES[i - 1].program && page_tabs[i]->getY() == page_tabs[i - 1]->getY()) {
                    g.setColour(th::LINE);
                    g.fillRect((page_tabs[i - 1]->getRight() + page_tabs[i]->getX()) / 2, r_ptabs.getY() + 8, 1, r_ptabs.getHeight() - 16);
                }
        } else {
            g.setColour(th::EDGE);
            g.fillRect(r_ptabs.getX(), r_ptabs.getBottom() - 2, r_ptabs.getWidth(), 2);
            g.fillRect(r_status.getX(), r_status.getY(), r_status.getWidth(), 1);
        }
        g.setFont(th::ui(12));
        auto s = r_status.reduced(12, 0);
        if (busy) {
            g.setColour(th::BANK.withAlpha(pulse / 12 % 2 ? 0.4f : 1.0f));
            g.fillEllipse(float(s.getX()), float(s.getCentreY()) - 4, 8, 8);
            s.removeFromLeft(16);
        }
        const int hw = hint_text.isEmpty() ? 0 : std::min(s.getWidth() / 2, th::ui(12).getStringWidth(hint_text) + 10);
        g.setColour(th::DIM);
        g.drawText(hint_text, s.removeFromRight(hw), juce::Justification::centredRight, true);
        g.setColour(th::TEXT);
        g.drawText(status_text, s, juce::Justification::centredLeft, true);
    }

    bool key(const juce::KeyPress& k)
    {
        const int c = k.getKeyCode();
        const auto mods = k.getModifiers();
        if (mods.isCommandDown() && (c == 'z' || c == 'Z')) { if (mods.isShiftDown()) redo(); else undo(); return true; }
        if (mods.isCommandDown() && (c == 'y' || c == 'Y')) { redo(); return true; }
        if (mods.isCommandDown() && (c == 'a' || c == 'A')) { select_all(); return true; }
        if (mods.isCommandDown() && (c == 'c' || c == 'C') && copy.isVisible() && copy.isEnabled()) { copy_page(); return true; }
        if (mods.isCommandDown() && (c == 'v' || c == 'V') && paste.isVisible() && paste.isEnabled()) { paste_page(); return true; }
        if (!map.hasKeyboardFocus(true) && !table.hasKeyboardFocus(true)) return false;
        if ((c == juce::KeyPress::deleteKey || c == juce::KeyPress::backspaceKey) && !picked.empty()) { remove_selected(); return true; }
        const int step = mods.isShiftDown() ? 12 : 1;
        if (c == juce::KeyPress::leftKey) { nudge(-step, 0); return true; }
        if (c == juce::KeyPress::rightKey) { nudge(step, 0); return true; }
        if (c == juce::KeyPress::upKey) { nudge(0, step); return true; }
        if (c == juce::KeyPress::downKey) { nudge(0, -step); return true; }
        return false;
    }
    static void collect(const juce::Component& c, std::vector<Control*>& out)
    {
        for (auto* x : c.getChildren()) { if (auto* k = dynamic_cast<Control*>(x); k && k->param()) out.push_back(k); collect(*x, out); }
    }
};

EditorView::EditorView(Processor& p)
{
    setWantsKeyboardFocus(true);
    m_ = std::make_unique<Impl>(*this, p);
}
EditorView::~EditorView() { m_.reset(); }
void EditorView::paint(juce::Graphics& g) { m_->paint(g); }
void EditorView::set_size_pct(int pct) { m_->size_box.setSelectedId(pct, juce::dontSendNotification); }
void EditorView::resized() { if (m_) m_->layout(); }
bool EditorView::keyPressed(const juce::KeyPress& k) { return m_->key(k); }

EditorModel& EditorView::model() { return m_->model; }
void EditorView::play(int key, bool on, int velocity) { m_->play(key, on, velocity); }
void EditorView::undo() { m_->undo(); }
void EditorView::redo() { m_->redo(); }
void EditorView::show(const juce::String& upper, const juce::String& page)
{
    if (page.isNotEmpty()) m_->set_page(page);
    if (upper.isNotEmpty()) { m_->upper = upper; m_->layout(); m_->refresh(); }
}
void EditorView::live_fx(int chain) { m_->live_fx(chain); }
bool EditorView::load_page(const juce::File& f) { return m_->load_page(f); }
void EditorView::select_zones(int first, int count)
{
    const auto zs = m_->model.zones(m_->model.prog);
    std::set<ZoneKey> k;
    for (int i = first; i < std::min(int(zs.size()), first + count); i++) k.insert(key_of(zs[size_t(i)]));
    if (!k.empty()) m_->select(k, key_of(zs[size_t(first)]));
}
juce::StringArray EditorView::shown_params() const
{
    std::vector<Control*> c;
    Impl::collect(m_->body, c);
    juce::StringArray s;
    for (auto* x : c) s.add(x->param()->label);
    return s;
}
bool EditorView::set_shown(const juce::String& label, int value)
{
    std::vector<Control*> c;
    Impl::collect(m_->body, c);
    for (auto* x : c) if (x->param()->label == label) { const P p = x->param(); p->put(value); return true; }
    return false;
}
juce::StringArray EditorView::pages() { juce::StringArray s; for (const auto& p : PAGES) s.add(p.title); return s; }

}  // namespace aseries
