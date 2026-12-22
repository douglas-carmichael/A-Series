// The editor's controls.  Each shows and sets one Param; what a Param reads and does is the view's (EditorView.cpp).  A control keeps no
// value of its own: a set is in the model at once (EditorModel::edit_job), so get() is always what to draw.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "EditorModel.h"
#include "EditorTheme.h"

namespace aseries {

struct Param {
    juce::String label;
    int min = 0, max = 127;
    int neutral = 0;                                   // where a knob's arc starts, and what Reset gives when resettable
    bool resettable = false;
    bool note = false;                                 // a key: C3 ...
    bool bank = false;                                 // (the value is the sample bank's)
    ed::Show show;
    std::function<std::optional<int>()> get;
    std::function<bool()> mixed;                       // the zones selected differ
    std::function<void(int)> set;

    juce::String text(int v) const;
    juce::String value_text() const;
    std::optional<int> parse(const juce::String& t) const;   // what was typed: a shown value, a note, a number
    int value(int otherwise = 0) const { const auto v = get ? get() : std::nullopt; return v.value_or(otherwise); }
    void put(int v) const;                             // clamped; only when it changes something
};
using P = std::shared_ptr<Param>;

class Control : public juce::Component {
public:
    explicit Control(P p) : p_(std::move(p)) { if (p_) setTitle(p_->label); }
    virtual int want_w() const = 0;
    virtual int want_h() const = 0;
    virtual bool knob() const { return false; }        // (the knobs of a module go under its other controls)
    virtual void refresh() { repaint(); }
    const P& param() const { return p_; }

protected:
    void type_in(juce::Rectangle<int> where);          // a text field over the value
    void menu();
    void draw_label(juce::Graphics& g, juce::Rectangle<int> r, juce::Justification j);
    // a vertical drag, by the pixel: the whole range in 200 pixels (with shift: a sixth of that speed)
    void drag_start(const juce::MouseEvent& e);
    void drag_move(const juce::MouseEvent& e, double range_px = 200);
    bool nudge(const juce::KeyPress& k);
    P p_;

private:
    std::unique_ptr<juce::TextEditor> ed_;
    double acc_ = 0;
    float last_y_ = 0;
};

class Knob : public Control {
public:
    Knob(P p, juce::Colour c) : Control(std::move(p)), c_(c) { setWantsKeyboardFocus(true); setRepaintsOnMouseActivity(true); }
    int want_w() const override { return th::style().knobs ? 78 : 166; }
    int want_h() const override { return th::style().knobs ? 84 : 48; }
    bool knob() const override { return true; }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress& k) override { return nudge(k); }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }

private:
    static constexpr float TRACK_PAD = 9;
    double acc_x_ = 0;
    float last_x_ = 0;
    juce::Colour c_;
    double wheel_ = 0;
};

class Choice : public Control {
public:
    explicit Choice(P p, bool label = true);
    int want_w() const override { return 166; }
    int want_h() const override { return 48; }
    void refresh() override;
    void resized() override;
    void paint(juce::Graphics&) override;

private:
    juce::ComboBox box_;
    bool label_;
};

class Switch : public Control {
public:
    Switch(P p, juce::Colour c) : Control(std::move(p)), c_(c) { setWantsKeyboardFocus(true); setRepaintsOnMouseActivity(true); }
    int want_w() const override { return 166; }
    int want_h() const override { return 48; }
    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    juce::Colour c_;
};

// a number to drag or type: a position in the wave; with label false a cell of a table
class Number : public Control {
public:
    Number(P p, bool label = true) : Control(std::move(p)), label_(label) { setWantsKeyboardFocus(true); setRepaintsOnMouseActivity(true); }
    int want_w() const override { return 118; }
    int want_h() const override { return 48; }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress& k) override { return nudge(k); }

private:
    juce::Rectangle<int> box() const { return label_ ? getLocalBounds().withTrimmedTop(18).withHeight(26) : getLocalBounds(); }
    bool label_;
};

class Bar : public Control {                           // a horizontal slider: a modulation's range
public:
    Bar(P p, juce::Colour c) : Control(std::move(p)), c_(c) { setWantsKeyboardFocus(true); setRepaintsOnMouseActivity(true); }
    int want_w() const override { return 160; }
    int want_h() const override { return 28; }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress& k) override { return nudge(k); }

private:
    juce::Colour c_;
};

// ---- pictures of several parameters, most of them to drag in ----
class Graph : public Control {
public:
    explicit Graph(juce::Colour c) : Control(nullptr), c_(c) { setRepaintsOnMouseActivity(true); }
    int want_w() const override { return 10000; }      // (the whole width)
    int want_h() const override { return 118; }

protected:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced(3.5f); }   // (the 2 px outline and 1.5 px)
    void back(juce::Graphics& g) const;
    void fill_line(juce::Graphics& g, const juce::Path& line, float base) const;
    void dot(juce::Graphics& g, juce::Point<float> p, bool hot) const;
    juce::Colour c_;
};

// attack, decay, sustain and release: a dot sets a rate across and a level up.  Without init / peak / rel levels (the amplitude): 0, full, 0
class EnvGraph : public Graph {
public:
    struct Refs { P ar, dr, rr, il, al, sl, rl; };
    EnvGraph(Refs r, juce::Colour c) : Graph(c), r_(std::move(r)) {}
    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override { hot_ = -1; repaint(); }
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;

    struct Points { juce::Point<float> init, attack, sustain, hold, release; };
    Points points() const;

private:
    int hit(juce::Point<float> p) const;
    float level_y(const P& p, float otherwise) const;
    float seg() const { return area().getWidth() * 0.27f; }
    int rate_at(float dx) const;
    int level_at(const P& p, float y) const;
    Refs r_;
    int hot_ = -1;
};

class FilterGraph : public Graph {                     // the shape of the filter type: indicative, not measured
public:
    FilterGraph(P type, P cutoff, P reso, P dist, P gain, juce::Colour c)
        : Graph(c), type_(std::move(type)), cutoff_(std::move(cutoff)), reso_(std::move(reso)), dist_(std::move(dist)), gain_(std::move(gain)) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent& e) override { mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent&) override;
    static double response_db(int type, double x, double cutoff, double reso, double dist, double gain);   // x, cutoff 0-1; reso 0-1; dist, gain -1..1

private:
    P type_, cutoff_, reso_, dist_, gain_;
};

class EqGraph : public Graph {
public:
    EqGraph(P type, P freq, P gain, P width, juce::Colour c) : Graph(c), type_(std::move(type)), freq_(std::move(freq)), gain_(std::move(gain)), width_(std::move(width)) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent& e) override { mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent&) override;

private:
    double hz(int v) const;
    P type_, freq_, gain_, width_;
};

class ScaleGraph : public Graph {                      // two keys and a value at each
public:
    ScaleGraph(P k1, P k2, P v1, P v2, juce::Colour c) : Graph(c), k_{std::move(k1), std::move(k2)}, v_{std::move(v1), std::move(v2)} {}
    int want_h() const override { return 84; }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;

private:
    juce::Point<float> at(int i) const;
    P k_[2], v_[2];
    int drag_ = 0;
};

class LfoGraph : public Graph {                        // the wave with its delay
public:
    LfoGraph(P wave, P speed, P delay, juce::Colour c) : Graph(c), wave_(std::move(wave)), speed_(std::move(speed)), delay_(std::move(delay)) {}
    int want_h() const override { return 84; }
    void paint(juce::Graphics&) override;

private:
    P wave_, speed_, delay_;
};

class StepBars : public Graph {                        // drawn with the mouse
public:
    StepBars(std::vector<P> s, juce::Colour c) : Graph(c), s_(std::move(s)) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent& e) override { mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent&) override;

private:
    std::vector<P> s_;
};

class RouteView : public Graph {                       // how effects 1-3 (or 4-6) are connected
public:
    RouteView(P conn, int first, juce::Colour c) : Graph(c), conn_(std::move(conn)), first_(first) {}
    int want_h() const override { return 92; }
    void paint(juce::Graphics&) override;

private:
    P conn_;
    int first_;
};

class ToggleGrid : public Graph {                      // a switch per MIDI channel
public:
    ToggleGrid(std::vector<P> cells, juce::StringArray rows, juce::Colour c) : Graph(c), cells_(std::move(cells)), rows_(std::move(rows)) {}
    int want_h() const override { return 34 + 34 * rows_.size(); }
    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    int cols() const { return rows_.isEmpty() ? 1 : std::max(1, int(cells_.size()) / rows_.size()); }
    juce::Rectangle<float> cell(int row, int col) const;
    std::vector<P> cells_;                             // row by row
    juce::StringArray rows_;
};

// a titled box of controls, laid out for the width it is given
class Module : public juce::Component {
public:
    Module(juce::String title, juce::Colour c, int span = 1) : span(span), title_(std::move(title)), c_(c) {}
    template <class T> T* add(std::unique_ptr<T> c)
    {
        T* t = c.get();
        addAndMakeVisible(*t);
        items_.push_back(std::move(c));
        return t;
    }
    void set_power(P p) { power_ = std::move(p); }     // a switch in the title: an effect on or off
    void set_title(juce::String t) { title_ = std::move(t); repaint(); }
    int layout(int w);                                 // -> its height
    void refresh();
    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    const juce::String& title() const { return title_; }
    int span;                                          // how many columns it likes

private:
    juce::Rectangle<int> power_box() const { return {10, 8, 16, 16}; }
    juce::String title_;
    juce::Colour c_;
    P power_;
    std::vector<std::unique_ptr<Control>> items_;
};

}  // namespace aseries
