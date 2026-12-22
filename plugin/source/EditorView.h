// EditorView: the editor's window (the EDITOR rocker).  A browser of the sampler's programs, samples and banks; the program's zones on a
// keyboard map, as a list, or the selected one's waveform, with a keyboard to play; and below them every parameter of the selected zones
// and of the program, with their curves.  EditorViews has the upper half, EditorWidgets the controls, EditorModel the sampler.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace aseries {

class Processor;
class EditorModel;

class EditorView : public juce::Component, public juce::DragAndDropContainer {
public:
    explicit EditorView(Processor& p);
    ~EditorView() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void set_size_pct(int pct);                        // the Size menu (% of the panel's scale), as RS7007's Piano Roll
    std::function<void(int)> on_size;

    // for the tests (plugin/tests/editor_view_test.cpp)
    EditorModel& model();
    void show(const juce::String& upper, const juce::String& page);   // "Keymap", "Zones", "Waveform"; a page's name ("" keeps what is shown)
    void select_zones(int first, int count);
    bool load_page(const juce::File& f);               // a page of settings from a file, onto the selected zones
    void live_fx(int chain);                           // a new program for the audio input (EditorModel::live_chains)
    void play(int key, bool on, int velocity);
    void undo();
    void redo();
    juce::StringArray shown_params() const;            // the parameters on the page now
    bool set_shown(const juce::String& label, int value);   // as if its control had been turned
    static juce::StringArray pages();

    struct Impl;

private:
    std::unique_ptr<Impl> m_;
};

}  // namespace aseries
