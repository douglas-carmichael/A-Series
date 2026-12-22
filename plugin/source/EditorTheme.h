// The editor's themes.  A theme is a set of colours and fonts plus a choice, for each part of the editor, between the ways it can draw and
// lay that part out.  A user's theme is a text file that starts from a built-in one and changes any of those.  Three are built in: Bauhaus Light (the page's graphic design: paper and ink, the three marks, square 2 px rules),
// Bauhaus Dark, and Modern (dark and flat, knobs, one row of underlined tabs).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <utility>
#include <vector>

namespace aseries::th {

struct Theme {
    juce::String name;
    bool dark;
    // the choices
    bool knobs;                  // controls = knobs (else sliders)
    bool pills;                  // switches = pill (else tick box)
    bool underline_tabs;         // tabs = underline (else boxed)
    bool one_tab_row;            // tab rows = one (else a named row for the sample's pages and one for the program's)
    bool short_names;            // page names = short (else as on the page)
    bool marks_header;           // header = marks and title (else the plug-in's name)
    bool filled_panels;          // panels = filled and rounded (else a heading over a 2 px rule)
    bool soft_buttons;           // buttons = soft, rounded, filled with the accent when primary (else boxed, filled with ink)
    juce::String ui_face;        // "": the system's
    juce::String display_face;
};
inline const Theme THEMES[] = {
    {"Bauhaus Light", false, false, false, false, false, false, true, false, false, "Century Gothic", "Bahnschrift"},
    {"Bauhaus Dark", true, false, false, false, false, false, true, false, false, "Century Gothic", "Bahnschrift"},
    {"Modern", true, true, true, true, true, true, false, true, true, "", ""},
};
inline constexpr int NTHEMES = int(sizeof(THEMES) / sizeof(THEMES[0]));
enum { BAUHAUS_LIGHT, BAUHAUS_DARK, MODERN };

// BG the page, BAR the bars, PANEL a module or a head, MAP the ground of the map and the graphs, RAISED a control's ground, FIELD a text
// field's, LINE a thin rule, EDGE an outline, TEXT ink, LABEL a control's name, ON / ON_TEXT a chosen tab or the main button, HOT under
// the mouse, BANK_TEXT the banks' colour where it must be read, MAP_SAMPLE the samples on the keyboard map and its keys
inline juce::Colour BG, BAR, PANEL, MAP, RAISED, FIELD, LINE, EDGE, TEXT, LABEL, DIM, FAINT, ON, ON_TEXT, HOT, SAMPLE, MAP_SAMPLE, BANK, BANK_TEXT, PROGRAM,
    PITCH, FILTER, AMP, LFO, WAVE, WARN, KEY_WHITE, KEY_BLACK, KEY_NAME, KEY_GROUND, METER, WHEEL, WHEEL_GUTTER, LIST_SELECTED;
inline float SAMPLE_ALPHA[3], BANK_ALPHA[3], KEY_TINT;   // a zone on the map: selected, under the mouse, otherwise
inline int current = 0;                                  // the built-in theme those start from
inline Theme active = THEMES[0];                         // the theme in force
inline const Theme& style() { return active; }

inline void set_builtin(int t)                           // (message thread)
{
    current = juce::jlimit(0, NTHEMES - 1, t);
    active = THEMES[current];
    const auto c = [](juce::uint32 v) { return juce::Colour(v); };
    const auto alphas = [](float (&a)[3], float sel, float over, float rest) { a[0] = sel; a[1] = over; a[2] = rest; };
    if (current == MODERN) {
        BG = c(0xFF121417);       BAR = c(0xFF1A1D21);       PANEL = c(0xFF1F2328);     MAP = BG;                  RAISED = c(0xFF2B3038);
        FIELD = BG;               LINE = c(0xFF383E47);      EDGE = LINE;               TEXT = c(0xFFE9EBEE);      DIM = c(0xFF9AA3AF);
        LABEL = DIM;              FAINT = c(0xFF606975);     SAMPLE = c(0xFF45B8CC);    MAP_SAMPLE = SAMPLE;       BANK = c(0xFFE6A83C);
        BANK_TEXT = BANK;         PROGRAM = c(0xFFA393FF);   PITCH = c(0xFF62AEF7);     FILTER = c(0xFFF28C4E);    AMP = c(0xFF6ECC80);
        LFO = c(0xFFCB90F2);      WAVE = SAMPLE;             WARN = c(0xFFF26A60);      KEY_WHITE = c(0xFFD9DCE0); KEY_BLACK = c(0xFF23272D);
        KEY_NAME = c(0xFF4A515B); KEY_GROUND = BG;           ON = SAMPLE;               ON_TEXT = BG;              HOT = SAMPLE.withAlpha(0.35f);
        METER = RAISED;
        LIST_SELECTED = PROGRAM.withAlpha(0.26f);
        WHEEL = BG;               WHEEL_GUTTER = PANEL;
        alphas(SAMPLE_ALPHA, 0.42f, 0.26f, 0.17f);
        alphas(BANK_ALPHA, 0.42f, 0.26f, 0.17f);
        KEY_TINT = 0.28f;
        return;
    }
    const bool d = current == BAUHAUS_DARK;
    const auto of = [&](juce::uint32 light, juce::uint32 dark) { return c(d ? dark : light); };
    BG = of(0xFFF7F7F4, 0xFF121417);       BAR = of(0xFFF7F7F4, 0xFF1A1D21);      PANEL = BG;                            MAP = of(0xFFFFFFFF, 0xFF121417);
    RAISED = of(0xFFFFFFFF, 0xFF2B3038);   FIELD = RAISED;                        LINE = of(0xFFD9D9D3, 0xFF383E47);     EDGE = of(0xFF141414, 0xFF6B7380);
    TEXT = of(0xFF141414, 0xFFE9EBEE);     LABEL = TEXT;                          DIM = of(0xFF6B6B66, 0xFF9AA3AF);      FAINT = of(0xFFA3A39C, 0xFF606975);
    ON = of(0xFF141414, 0xFFE9EBEE);       ON_TEXT = of(0xFFF7F7F4, 0xFF121417);  HOT = of(0xFFF2BF1D, 0xFF424A56);
    SAMPLE = c(0xFF1E4FA3);                MAP_SAMPLE = SAMPLE;                   BANK = c(0xFFF2BF1D);                  BANK_TEXT = of(0xFF8A6A00, 0xFFF2BF1D);
    PROGRAM = of(0xFFD52A1E, 0xFFA393FF);  PITCH = of(0xFF1E4FA3, 0xFF62AEF7);    FILTER = of(0xFF1E4FA3, 0xFFF2BF1D);
    AMP = of(0xFF1E4FA3, 0xFF6ECC80);      LFO = of(0xFF1E4FA3, 0xFFCB90F2);      WAVE = SAMPLE;
    WARN = c(0xFFD52A1E);                  KEY_WHITE = of(0xFFFFFFFF, 0xFFD9DCE0); KEY_BLACK = of(0xFF141414, 0xFF23272D);
    KEY_NAME = of(0xFF6B6B66, 0xFF4A515B); KEY_GROUND = EDGE;                     METER = LINE;
    WHEEL = of(0xFFD9D9D3, 0xFF07080A);    WHEEL_GUTTER = of(0xFFF7F7F4, 0xFF1F2328);
    LIST_SELECTED = of(0xFFF3E3A6, 0x4DA393FF);
    // (on the dark ground the blue is nearly solid, or it would not read as that blue; yellow stays thin under its light names)
    if (d) { alphas(SAMPLE_ALPHA, 1.0f, 0.85f, 0.7f); alphas(BANK_ALPHA, 0.36f, 0.29f, 0.22f); }
    else { alphas(SAMPLE_ALPHA, 0.45f, 0.36f, 0.28f); alphas(BANK_ALPHA, 0.45f, 0.36f, 0.28f); }
    KEY_TINT = d ? 0.45f : 0.28f;
}

inline juce::Font ui(float h, bool bold = false)
{
#if JUCE_MAC
    static const juce::String system = "Helvetica Neue";
#elif JUCE_WINDOWS
    static const juce::String system = "Segoe UI";
#else
    static const juce::String system = juce::Font::getDefaultSansSerifFontName();
#endif
    return juce::Font(style().ui_face.isNotEmpty() ? style().ui_face : system, h, bold ? juce::Font::bold : juce::Font::plain);
}
inline juce::Font display(float h)                       // headings (Staatliches on the page)
{
    return style().display_face.isNotEmpty() ? juce::Font(style().display_face, h, juce::Font::plain) : ui(h, true);
}

// ---- the user's themes: files of "key = value" lines in the theme folder, named after the theme ------------------------------------------
inline const char* const FILE_END = ".a5ktheme";

// the colours a theme file can set, by name
inline const std::vector<std::pair<const char*, juce::Colour*>>& colour_keys()
{
    static const std::vector<std::pair<const char*, juce::Colour*>> k = {
        {"background", &BG}, {"bar", &BAR}, {"panel", &PANEL}, {"map", &MAP}, {"control", &RAISED}, {"field", &FIELD}, {"line", &LINE}, {"edge", &EDGE},
        {"text", &TEXT}, {"label", &LABEL}, {"dim", &DIM}, {"faint", &FAINT}, {"chosen", &ON}, {"chosen_text", &ON_TEXT}, {"hover", &HOT},
        {"list_selected", &LIST_SELECTED}, {"sample", &SAMPLE}, {"map_sample", &MAP_SAMPLE}, {"wave", &WAVE}, {"bank", &BANK}, {"bank_text", &BANK_TEXT},
        {"program", &PROGRAM}, {"pitch", &PITCH}, {"filter", &FILTER}, {"amp", &AMP}, {"lfo", &LFO}, {"warning", &WARN}, {"white_key", &KEY_WHITE},
        {"black_key", &KEY_BLACK}, {"key_name", &KEY_NAME}, {"keyboard_ground", &KEY_GROUND}, {"meter", &METER}, {"wheel", &WHEEL},
        {"wheel_surround", &WHEEL_GUTTER}};
    return k;
}

// the choices a theme file can make: the key, its two values (the first is "true")
struct Choice_ { const char* key; const char* yes; const char* no; bool Theme::* flag; };
inline const Choice_ CHOICES[] = {
    {"controls", "knobs", "sliders", &Theme::knobs},           {"switches", "pills", "tickboxes", &Theme::pills},
    {"tabs", "underline", "boxed", &Theme::underline_tabs},    {"tab_rows", "one", "two", &Theme::one_tab_row},
    {"page_names", "short", "full", &Theme::short_names},      {"header", "marks", "plain", &Theme::marks_header},
    {"panels", "filled", "ruled", &Theme::filled_panels},      {"buttons", "soft", "boxed", &Theme::soft_buttons},
    {"dark", "yes", "no", &Theme::dark}};

inline int builtin_index(const juce::String& name)
{
    for (int i = 0; i < NTHEMES; i++) if (name.equalsIgnoreCase(THEMES[i].name)) return i;
    return -1;
}

// the built-in themes, then the folder's
inline juce::StringArray theme_names(const juce::File& folder)
{
    juce::StringArray n, own;
    for (const auto& t : THEMES) n.add(t.name);
    for (const auto& f : folder.findChildFiles(juce::File::findFiles, false, juce::String("*") + FILE_END))
        if (builtin_index(f.getFileNameWithoutExtension()) < 0) own.add(f.getFileNameWithoutExtension());
    own.sortNatural();
    n.addArray(own);
    return n;
}

inline bool parse_colour(juce::String v, juce::Colour& out)
{
    if (!v.startsWithChar('#')) return false;
    v = v.substring(1);
    if ((v.length() != 6 && v.length() != 8) || !v.containsOnly("0123456789abcdefABCDEF")) return false;
    out = juce::Colour(juce::uint32(v.getHexValue64()) | (v.length() == 6 ? 0xFF000000u : 0u));
    return true;
}

// Dress in the theme of that name; what could not be read of its file is returned (and left as the theme it starts from has it).
inline juce::StringArray use_theme(const juce::String& name, const juce::File& folder)
{
    juce::StringArray wrong;
    if (const int i = builtin_index(name); i >= 0) { set_builtin(i); return wrong; }
    const juce::File f = folder.getChildFile(juce::File::createLegalFileName(name) + FILE_END);
    if (!f.existsAsFile() || f.getSize() > 65536) {
        set_builtin(BAUHAUS_LIGHT);
        wrong.add("theme \"" + name + "\" is not in the theme folder");
        return wrong;
    }
    juce::StringPairArray keys;
    for (const auto& line : juce::StringArray::fromLines(f.loadFileAsString())) {
        const juce::String t = line.upToFirstOccurrenceOf(";", false, false).trim();
        if (t.isEmpty() || t.startsWithChar('#')) continue;
        if (!t.containsChar('=')) { wrong.add("not \"key = value\": " + t); continue; }
        keys.set(t.upToFirstOccurrenceOf("=", false, false).trim().toLowerCase(), t.fromFirstOccurrenceOf("=", false, false).trim());
    }
    const juce::String base = keys.getValue("base", "Bauhaus Light");
    const int b = builtin_index(base);
    if (b < 0) wrong.add("no built-in theme \"" + base + "\"");
    set_builtin(b < 0 ? int(BAUHAUS_LIGHT) : b);
    active.name = name;
    // "sample" alone also colours the map's zones and the wave; their own keys, below, still win
    if (juce::Colour c; parse_colour(keys.getValue("sample", {}), c)) MAP_SAMPLE = WAVE = c;
    for (const auto& key : keys.getAllKeys()) {
        const juce::String v = keys[key];
        bool known = key == "base";
        if (key == "font") { active.ui_face = v; known = true; }
        if (key == "heading_font") { active.display_face = v; known = true; }
        for (const auto& c : CHOICES)
            if (key == c.key) {
                known = true;
                if (v.equalsIgnoreCase(c.yes)) active.*c.flag = true;
                else if (v.equalsIgnoreCase(c.no)) active.*c.flag = false;
                else wrong.add(key + " is " + c.yes + " or " + c.no);
            }
        for (const auto& [n, colour] : colour_keys())
            if (key == n) {
                known = true;
                if (!parse_colour(v, *colour)) wrong.add(key + " wants #RRGGBB or #AARRGGBB");
            }
        if (!known) wrong.add("unknown key: " + key);
    }
    return wrong;
}

// the theme in force, written out in full: what a user's theme starts as
inline juce::String theme_text()
{
    juce::String s = "; An A-Series editor theme.  The file's name is the theme's name.  A line left out keeps what \"base\" has.\n"
                     "; Colours are #RRGGBB, or #AARRGGBB with the first pair for opacity.  Choose it (or Reload) in Settings.\n\n";
    s << "base = " << THEMES[current].name << "\n\n";
    for (const auto& c : CHOICES) s << juce::String(c.key).paddedRight(' ', 16) << "= " << (active.*c.flag ? c.yes : c.no) << "   ; " << c.yes << " or " << c.no << "\n";
    s << "\n; fonts installed on this computer (empty: the system's)\n";
    s << "font            = " << active.ui_face << "\nheading_font    = " << active.display_face << "\n\n";
    for (const auto& [n, colour] : colour_keys())
        s << juce::String(n).paddedRight(' ', 16) << "= #" << colour->toDisplayString(!colour->isOpaque()) << "\n";
    return s;
}

struct LnF : juce::LookAndFeel_V4 {
    LnF();
    void apply();                                      // the theme in force, into the colour ids
    juce::Font getComboBoxFont(juce::ComboBox&) override { return ui(13); }
    juce::Font getPopupMenuFont() override { return ui(13.5f); }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return ui(13); }
    void drawComboBox(juce::Graphics&, int w, int h, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    // a button's look by its properties: "primary" the main one; "tab" (with "on") a tab; "quiet" no box
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawTextEditorOutline(juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawPopupMenuBackground(juce::Graphics&, int w, int h) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down) override;
};

}  // namespace aseries::th
