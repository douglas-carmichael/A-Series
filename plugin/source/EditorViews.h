// The editor's upper half: the keyboard map, the keyboard under it, the list of zones and the waveform.  What they change goes through
// EditorHost (EditorView.cpp), which knows the selection and the undo history.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <set>
#include <utility>
#include <vector>

#include "EditorModel.h"
#include "EditorTheme.h"
#include "EditorTools.h"
#include "EditorWidgets.h"

namespace aseries {

class Processor;

using ZoneKey = std::pair<std::string, int>;           // a sample and its entry in the program
inline ZoneKey key_of(const EditorModel::Zone& z) { return {z.sample, z.idx}; }

// the keys in view: the map, the keyboard and the notes on them share it
struct KeyAxis {
    static constexpr float GUT = 52;                   // left of the keys: the velocity scale, the wheels
    float lo = 0, n = 128;
    float x(float key, float w) const { return GUT + (key - lo) / n * (w - GUT); }
    float key(float px, float w) const { return lo + (px - GUT) / std::max(1.0f, w - GUT) * n; }
    int key_at(float px, float w) const { return std::clamp(int(std::floor(key(px, w))), 0, 127); }
    void set(float new_lo, float new_n) { n = std::clamp(new_n, 12.0f, 128.0f); lo = std::clamp(new_lo, 0.0f, 128.0f - n); }
    void zoom(float factor, float around) { const float m = std::clamp(n * factor, 12.0f, 128.0f); set(around - (around - lo) * m / n, m); }
};

struct EditorHost {
    explicit EditorHost(Processor& p) : proc(p), model(p) {}
    virtual ~EditorHost() = default;
    Processor& proc;
    EditorModel model;
    KeyAxis axis;
    std::set<ZoneKey> picked;                          // the zones selected; model.sel is the one shown below

    virtual void select(std::set<ZoneKey> keys, const ZoneKey& primary) = 0;
    virtual void set_ranges(const std::vector<std::pair<EditorModel::Zone, edtools::Range>>& to, const juce::String& what) = 0;
    virtual void zone_menu(int key) = 0;
    virtual void audition(int key) = 0;
    virtual void play(int key, bool on, int velocity) = 0;   // in the program shown
    virtual void add_objects(int type, const juce::StringArray& names) = 0;
    virtual void import(const juce::StringArray& files, int key) = 0;
    virtual void hint(const juce::String& t) = 0;      // the line at the bottom
    virtual void axis_changed() = 0;
    virtual P sample_param(const char* label, const EditorModel::Zone& z) = 0;   // nullptr: no such parameter
    virtual P easy_param(const char* label, const EditorModel::Zone& z) = 0;
};

class MapView : public juce::Component, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget {
public:
    explicit MapView(EditorHost& h) : h_(h) { setTitle("Keyboard map"); setWantsKeyboardFocus(true); }
    void refresh();
    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float) override;
    bool isInterestedInDragSource(const SourceDetails& d) override { return d.description.toString().startsWith("a5k:"); }
    void itemDragEnter(const SourceDetails&) override { drop_ = true; repaint(); }
    void itemDragExit(const SourceDetails&) override { drop_ = false; repaint(); }
    void itemDropped(const SourceDetails&) override;
    static bool audio_file(const juce::String& f);
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { drop_ = true; repaint(); }
    void fileDragMove(const juce::StringArray&, int x, int) override;
    void fileDragExit(const juce::StringArray&) override { drop_ = false; drop_key_ = -1; repaint(); }
    void filesDropped(const juce::StringArray&, int, int) override;
    juce::Rectangle<float> zone_rect(int i) const;     // (tests)
    const std::vector<EditorModel::Zone>& zones() const { return zs_; }

private:
    float vy(float v) const { return (1 - v / 128.0f) * float(getHeight()); }
    int vel_at(float y) const { return std::clamp(int((1 - y / float(getHeight())) * 128), 0, 127); }
    std::vector<int> under(juce::Point<float> p) const;   // the zones there, the selected and the smaller ones first
    char handle(int i, juce::Point<float> p) const;
    edtools::Range range(int i) const;                 // (with the drag under way)
    EditorHost& h_;
    std::vector<EditorModel::Zone> zs_;
    int hover_ = -1, down_ = -1;
    char grab_ = 0;                                    // l r t b: an edge; o: the root; m: moved; L: a rectangle; 0: nothing
    char axis_ = 0;                                    // a move goes across (k) or up and down (v), whichever came first
    bool was_picked_ = false, moved_ = false, drop_ = false;
    int drop_key_ = -1;
    juce::Point<float> from_;
    juce::Rectangle<float> lasso_;
    std::vector<int> dragged_;
    std::vector<edtools::Range> before_, now_;
};

class KeysView : public juce::Component {
public:
    explicit KeysView(EditorHost& h) : h_(h) { setTitle("Keyboard: click to play"); }
    ~KeysView() override { let_go(); }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::Rectangle<float> key_rect(int k) const;
    int key_at(juce::Point<float> p) const;
    int velocity(juce::Point<float> p) const { return std::clamp(int(30 + 97 * p.y / float(std::max(1, getHeight()))), 1, 127); }
    juce::Rectangle<float> wheel(int i) const { return {6.0f + 21.0f * float(i), 6, 17, float(getHeight()) - 12}; }
    void turn(float y);
    void let_go();
    EditorHost& h_;
    int held_ = -1, wheel_ = -1;
    float value_[2] = {0.5f, 0};                       // pitch bend, modulation
};

// every zone of the program in a line: the values can be dragged or typed
class ZoneTable : public juce::Component {
public:
    explicit ZoneTable(EditorHost& h);
    ~ZoneTable() override;
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    int rows() const { return int(zs_.size()); }

private:
    struct Rows;
    EditorHost& h_;
    std::vector<EditorModel::Zone> zs_;
    std::unique_ptr<Rows> body_;
    juce::Viewport vp_;
    friend struct Rows;
};

class WaveView : public juce::Component {
public:
    explicit WaveView(EditorHost& h);
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override { grab_ = 0; }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float) override;

private:
    static constexpr int BAR = 34, OVER = 26, JOIN = 190;
    juce::Rectangle<float> wave_area() const;
    juce::Rectangle<float> over_area() const;
    juce::Rectangle<float> join_area() const;
    double at(float x) const { const auto a = wave_area(); return lo_ + (x - a.getX()) / a.getWidth() * n_; }
    float x(double word) const { const auto a = wave_area(); return a.getX() + float((word - lo_) / n_) * a.getWidth(); }
    void view(double lo, double n);
    int total() const { return l_ ? int(l_->size()) : 0; }
    bool loops() const;
    void draw_wave(juce::Graphics& g, juce::Rectangle<float> r, const std::vector<int16_t>& w, const std::vector<std::pair<int8_t, int8_t>>& peaks, double lo, double n) const;
    char marker(juce::Point<float> p) const;           // S E: start, end; l e: loop start, end
    void put(char which, int word);
    EditorHost& h_;
    std::optional<EditorModel::Zone> z_;
    EditorModel::Wave l_, r_;
    std::vector<std::pair<int8_t, int8_t>> pl_, pr_;   // min and max of every 256 words
    P start_, end_, ls_, le_, mode_;
    double lo_ = 0, n_ = 1;
    char grab_ = 0;
    juce::TextButton all_{"Show all"}, loop_{"Show loop"}, snap_{"Snap to zero"}, play_{"Play"};
};

}  // namespace aseries
