// The editor's colours, type and look: dark, flat, one accent colour for each kind of thing.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aseries::th {

inline const juce::Colour BG(0xFF121417), BAR(0xFF1A1D21), PANEL(0xFF1F2328), RAISED(0xFF2B3038), LINE(0xFF383E47), TEXT(0xFFE9EBEE), DIM(0xFF9AA3AF),
    FAINT(0xFF606975), SAMPLE(0xFF45B8CC), BANK(0xFFE6A83C), PROGRAM(0xFFA393FF), PITCH(0xFF62AEF7), FILTER(0xFFF28C4E), AMP(0xFF6ECC80), LFO(0xFFCB90F2),
    WAVE(0xFF45B8CC), WARN(0xFFF26A60);

inline juce::Font ui(float h, bool bold = false)
{
#if JUCE_MAC
    static const juce::String face = "Helvetica Neue";
#elif JUCE_WINDOWS
    static const juce::String face = "Segoe UI";
#else
    static const juce::String face = juce::Font::getDefaultSansSerifFontName();
#endif
    return juce::Font(face, h, bold ? juce::Font::bold : juce::Font::plain);
}

struct LnF : juce::LookAndFeel_V4 {
    LnF();
    juce::Font getComboBoxFont(juce::ComboBox&) override { return ui(13); }
    juce::Font getPopupMenuFont() override { return ui(13.5f); }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return ui(13); }
    void drawComboBox(juce::Graphics&, int w, int h, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    // a button's look by its properties: "primary" filled with the accent; "tab" (with "on") an underlined tab; "quiet" no box
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawTextEditorOutline(juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawPopupMenuBackground(juce::Graphics&, int w, int h) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down) override;
};

}  // namespace aseries::th
