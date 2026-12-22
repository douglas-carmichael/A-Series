// The editor's colours, type and look: the page's graphic design (paper and ink, the three marks, square 2 px rules, Century Gothic with
// Bahnschrift headings), in two palettes: light (the original) and dark.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aseries::th {

// BG paper, BAR the bars, MAP the ground of the map and the graphs, RAISED a control's ground, LINE a thin rule, EDGE the 2 px borders,
// TEXT ink, ON / ON_TEXT a chosen tab or the main button, HOT under the mouse, BANK_TEXT the banks' colour where it must be read
inline juce::Colour BG, BAR, MAP, RAISED, LINE, EDGE, TEXT, DIM, FAINT, ON, ON_TEXT, HOT, SAMPLE, BANK, BANK_TEXT, PROGRAM, PITCH, FILTER, AMP, LFO, WAVE,
    WARN, KEY_WHITE, KEY_BLACK, KEY_NAME;
inline const juce::Colour MAP_BLUE(0xFF1E4FA3);       // the samples on the keyboard map and its keys: the page's blue in both palettes
inline bool dark_now = false;

inline void set_dark(bool d)                           // (message thread)
{
    const auto c = [d](juce::uint32 light, juce::uint32 dark) { return juce::Colour(d ? dark : light); };
    dark_now = d;
    BG = c(0xFFF7F7F4, 0xFF121417);       BAR = c(0xFFF7F7F4, 0xFF1A1D21);      MAP = c(0xFFFFFFFF, 0xFF121417);
    RAISED = c(0xFFFFFFFF, 0xFF2B3038);   LINE = c(0xFFD9D9D3, 0xFF383E47);     EDGE = c(0xFF141414, 0xFF6B7380);
    TEXT = c(0xFF141414, 0xFFE9EBEE);     DIM = c(0xFF6B6B66, 0xFF9AA3AF);      FAINT = c(0xFFA3A39C, 0xFF606975);
    ON = c(0xFF141414, 0xFFE9EBEE);       ON_TEXT = c(0xFFF7F7F4, 0xFF121417);  HOT = c(0xFFF2BF1D, 0xFF424A56);
    SAMPLE = c(0xFF1E4FA3, 0xFF1E4FA3);   BANK = c(0xFFF2BF1D, 0xFFF2BF1D);     BANK_TEXT = c(0xFF8A6A00, 0xFFF2BF1D);
    PROGRAM = c(0xFFD52A1E, 0xFFA393FF);  PITCH = c(0xFF1E4FA3, 0xFF62AEF7);    FILTER = c(0xFF1E4FA3, 0xFFF2BF1D);
    AMP = c(0xFF1E4FA3, 0xFF6ECC80);      LFO = c(0xFF1E4FA3, 0xFFCB90F2);      WAVE = c(0xFF1E4FA3, 0xFF1E4FA3);
    WARN = c(0xFFD52A1E, 0xFFD52A1E);     KEY_WHITE = c(0xFFFFFFFF, 0xFFD9DCE0); KEY_BLACK = c(0xFF141414, 0xFF23272D);
    KEY_NAME = c(0xFF6B6B66, 0xFF4A515B);
}

inline juce::Font ui(float h, bool bold = false) { return juce::Font("Century Gothic", h, bold ? juce::Font::bold : juce::Font::plain); }
inline juce::Font display(float h) { return juce::Font("Bahnschrift", h, juce::Font::plain); }   // (Staatliches on the page)

struct LnF : juce::LookAndFeel_V4 {
    LnF();
    void apply();                                      // the palette in force, into the colour ids
    juce::Font getComboBoxFont(juce::ComboBox&) override { return ui(13); }
    juce::Font getPopupMenuFont() override { return ui(13.5f); }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return ui(13); }
    void drawComboBox(juce::Graphics&, int w, int h, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    // a button's look by its properties: "primary" filled with ink; "tab" (with "on") a boxed tab, ink when chosen; "quiet" no box
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawTextEditorOutline(juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawPopupMenuBackground(juce::Graphics&, int w, int h) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down) override;
};

}  // namespace aseries::th
