#include "EditorWidgets.h"

#include <algorithm>
#include <cmath>

namespace aseries {

// ==================================================================================================== the look
namespace th {

LnF::LnF() { apply(); }

void LnF::apply()
{
    setColourScheme(style().dark ? getDarkColourScheme() : getLightColourScheme());
    setColour(juce::ComboBox::backgroundColourId, RAISED);
    setColour(juce::ComboBox::outlineColourId, EDGE);
    setColour(juce::ComboBox::textColourId, TEXT);
    setColour(juce::ComboBox::arrowColourId, style().soft_buttons ? DIM : TEXT);
    setColour(juce::PopupMenu::backgroundColourId, RAISED);
    setColour(juce::PopupMenu::textColourId, TEXT);
    setColour(juce::PopupMenu::headerTextColourId, DIM);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, HOT);
    setColour(juce::PopupMenu::highlightedTextColourId, TEXT);
    setColour(juce::TextEditor::backgroundColourId, FIELD);
    setColour(juce::TextEditor::textColourId, TEXT);
    setColour(juce::TextEditor::outlineColourId, EDGE);
    setColour(juce::TextEditor::focusedOutlineColourId, SAMPLE);
    setColour(juce::TextEditor::highlightColourId, SAMPLE.withAlpha(0.3f));
    setColour(juce::TextEditor::highlightedTextColourId, TEXT);
    setColour(juce::CaretComponent::caretColourId, TEXT);
    setColour(juce::ScrollBar::thumbColourId, style().soft_buttons ? FAINT : TEXT.withAlpha(0.35f));
    setColour(juce::TextButton::textColourOffId, TEXT);
    setColour(juce::Label::textColourId, TEXT);
    setColour(juce::TooltipWindow::backgroundColourId, RAISED);
    setColour(juce::TooltipWindow::textColourId, TEXT);
    setColour(juce::TooltipWindow::outlineColourId, EDGE);
}

void LnF::drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    if (style().soft_buttons) {
        const auto r = juce::Rectangle<float>(0, 0, float(w), float(h)).reduced(0.5f);
        g.setColour(box.isMouseOver(true) ? RAISED.brighter(0.08f) : RAISED);
        g.fillRoundedRectangle(r, 4);
        g.setColour(box.hasKeyboardFocus(true) ? SAMPLE : LINE);
        g.drawRoundedRectangle(r, 4, 1);
        juce::Path v;
        const float vx = float(w) - 13, vy = float(h) * 0.5f;
        v.startNewSubPath(vx - 4, vy - 2);
        v.lineTo(vx, vy + 2);
        v.lineTo(vx + 4, vy - 2);
        g.setColour(DIM);
        g.strokePath(v, juce::PathStrokeType(1.5f));
        return;
    }
    g.setColour(RAISED);
    g.fillRect(0, 0, w, h);
    g.setColour(box.hasKeyboardFocus(true) ? SAMPLE : EDGE);
    g.drawRect(0, 0, w, h, 2);
    juce::Path a;
    const float ax = float(w) - 13, ay = float(h) * 0.5f;
    a.addTriangle(ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour(TEXT);
    g.fillPath(a);
}

void LnF::positionComboBoxText(juce::ComboBox& box, juce::Label& l)
{
    l.setBounds(4, 1, box.getWidth() - 24, box.getHeight() - 2);
    l.setFont(getComboBoxFont(box));
}

void LnF::drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto r = b.getLocalBounds();
    const auto& pr = b.getProperties();
    const auto rf = r.toFloat().reduced(0.5f);
    const juce::Colour accent = pr.contains("accent") ? juce::Colour(juce::uint32(juce::int64(pr["accent"]))) : SAMPLE;
    if (pr["tab"] ? style().underline_tabs : style().soft_buttons) {
        if (pr["tab"]) {
            if (over && !pr["on"]) { g.setColour(RAISED.withAlpha(0.6f)); g.fillRoundedRectangle(rf.reduced(1, 3), 4); }
            if (pr["on"]) { g.setColour(accent); g.fillRect(rf.getX() + 6, rf.getBottom() - 2, rf.getWidth() - 12, 2.0f); }
        } else if (pr["primary"]) {
            g.setColour(accent.withMultipliedBrightness(down ? 0.8f : over ? 1.1f : 1.0f).withAlpha(b.isEnabled() ? 1.0f : 0.4f));
            g.fillRoundedRectangle(rf, 4);
        } else if (!pr["quiet"] || over) {
            g.setColour(down ? LINE : over ? RAISED.brighter(0.08f) : RAISED);
            g.fillRoundedRectangle(rf, 4);
            if (!pr["quiet"]) { g.setColour(LINE); g.drawRoundedRectangle(rf, 4, 1); }
        }
        if (b.hasKeyboardFocus(false)) { g.setColour(accent); g.drawRoundedRectangle(rf, 4, 1); }
        return;
    }
    const bool filled = pr["tab"] ? bool(pr["on"]) : bool(pr["primary"]);
    const bool hot = b.isEnabled() && (over || down);
    if (pr["quiet"] && !hot) return;
    const float alpha = b.isEnabled() ? 1.0f : 0.35f;
    g.setColour(hot && !(pr["tab"] && filled) ? HOT : filled ? ON : BG);
    g.fillRect(r);
    g.setColour((b.hasKeyboardFocus(false) ? SAMPLE : filled ? ON : EDGE).withMultipliedAlpha(alpha));
    g.drawRect(r, 2);
}

void LnF::drawButtonText(juce::Graphics& g, juce::TextButton& b, bool over, bool down)
{
    const auto& pr = b.getProperties();
    if (pr["tab"] ? style().underline_tabs : style().soft_buttons) {
        g.setColour((pr["primary"] ? BG : pr["tab"] && !pr["on"] ? DIM : TEXT).withMultipliedAlpha(b.isEnabled() ? 1.0f : 0.4f));
        g.setFont(ui(13, pr["primary"] || pr["on"]));
        g.drawText(b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, false);
        return;
    }
    const bool filled = pr["tab"] ? bool(pr["on"]) : bool(pr["primary"]);
    const bool hot = b.isEnabled() && (over || down) && !(pr["tab"] && filled);
    g.setColour((filled && !hot ? ON_TEXT : TEXT).withMultipliedAlpha(b.isEnabled() ? 1.0f : 0.35f));
    g.setFont(ui(13, true));
    g.drawText(b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, false);
}

void LnF::drawTextEditorOutline(juce::Graphics& g, int w, int h, juce::TextEditor& t)
{
    g.setColour(t.hasKeyboardFocus(true) ? SAMPLE : EDGE);
    if (style().soft_buttons) g.drawRoundedRectangle(juce::Rectangle<float>(0, 0, float(w), float(h)).reduced(0.5f), 3, 1);
    else g.drawRect(0, 0, w, h, 2);
}

void LnF::drawPopupMenuBackground(juce::Graphics& g, int w, int h)
{
    g.fillAll(RAISED);
    g.setColour(EDGE);
    g.drawRect(0, 0, w, h, style().soft_buttons ? 1 : 2);
}

void LnF::drawScrollbar(juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down)
{
    const auto r = vertical ? juce::Rectangle<int>(x, start, w, size) : juce::Rectangle<int>(start, y, size, h);
    if (style().soft_buttons) { g.setColour(over || down ? DIM : FAINT.withAlpha(0.7f)); g.fillRoundedRectangle(r.toFloat().reduced(2), 3); return; }
    g.setColour(TEXT.withAlpha(over || down ? 0.55f : 0.3f));
    g.fillRect(r.reduced(2));
}

}  // namespace th

// ==================================================================================================== a parameter
juce::String Param::text(int v) const
{
    if (note) return ed::note_name(v);
    if (show.labels)                                   // (the arrows in ASCII: the text font may have none)
        return v >= 0 && v < show.nlabels ? juce::String(juce::CharPointer_UTF8(show.labels[v])).replace(juce::String::fromUTF8("→"), ">").replace(juce::String::fromUTF8("←"), "<") : juce::String(v);
    if (show.text) return show.text(v);
    return juce::String(v);
}

juce::String Param::value_text() const
{
    const auto v = get ? get() : std::nullopt;
    return !v ? juce::String("?") : text(*v) + (mixed && mixed() ? " *" : "");
}

std::optional<int> Param::parse(const juce::String& in) const
{
    const juce::String t = in.trim().toLowerCase();
    if (t.isEmpty()) return {};
    const bool number = t.trimCharactersAtStart("+-").containsOnly("0123456789");
    if (note && !number) {
        for (int v = std::max(0, min); v <= std::min(127, max); v++) if (ed::note_name(v).toLowerCase() == t) return v;
        return {};
    }
    if (show.text && max - min <= 1000) {
        for (int v = min; v <= max; v++) if (text(v).toLowerCase() == t) return v;
        // "3" for "+3", "200" for "200Hz", "4" for "+4 dB"
        for (int v = min; v <= max; v++) {
            const juce::String s = text(v).toLowerCase().trimCharactersAtStart("+");
            const juce::String u = t.trimCharactersAtStart("+");
            if (s.startsWith(u) && !juce::CharacterFunctions::isDigit(s[u.length()]) && s[u.length()] != '.') return v;
        }
    }
    if (!number) return {};
    return std::clamp(t.getIntValue(), min, max);
}

void Param::put(int v) const
{
    v = std::clamp(v, min, max);
    const auto now = get ? get() : std::nullopt;
    if (set && (!now || *now != v || (mixed && mixed()))) set(v);
}

// ==================================================================================================== what the controls share
void Control::type_in(juce::Rectangle<int> where)
{
    ed_ = std::make_unique<juce::TextEditor>();
    ed_->setFont(th::ui(13));
    ed_->setJustification(juce::Justification::centred);
    ed_->setBounds(where);
    ed_->setText(p_->get && p_->get() ? p_->text(*p_->get()) : juce::String(), false);
    addAndMakeVisible(*ed_);
    ed_->selectAll();
    ed_->grabKeyboardFocus();
    // (the field goes after its own callback; and only once: hiding it loses the focus too)
    auto close = [this](bool take) {
        if (!ed_ || !ed_->isVisible()) return;
        const auto v = take ? p_->parse(ed_->getText()) : std::nullopt;
        ed_->setVisible(false);
        if (v) p_->put(*v);
        repaint();
    };
    ed_->onReturnKey = [close] { close(true); };
    ed_->onFocusLost = [close] { close(true); };
    ed_->onEscapeKey = [close] { close(false); };
}

void Control::menu()
{
    juce::PopupMenu m;
    m.addSectionHeader(p_->label);
    m.addItem(1, juce::String("Type a value") + juce::String::fromUTF8("…"));
    m.addItem(2, "Reset to " + p_->text(p_->neutral), p_->resettable);
    m.addSeparator();
    static std::optional<int> clip;
    m.addItem(3, "Copy the value");
    m.addItem(4, "Paste the value", clip.has_value());
    juce::Component::SafePointer<Control> self(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this), [self](int r) {
        if (!self) return;
        const P p = self->p_;
        if (r == 1) self->type_in(self->getLocalBounds().withTrimmedTop(std::max(0, self->getHeight() - 24)));
        else if (r == 2) p->put(p->neutral);
        else if (r == 3) clip = p->get();
        else if (r == 4 && clip) p->put(*clip);
    });
}

void Control::draw_label(juce::Graphics& g, juce::Rectangle<int> r, juce::Justification j)
{
    g.setFont(th::ui(12));
    g.setColour(p_->bank ? th::BANK_TEXT : th::LABEL);
    g.drawFittedText(p_->label, r, j, 1, 0.8f);
}

void Control::drag_start(const juce::MouseEvent& e)
{
    acc_ = p_->value(p_->neutral);
    last_y_ = e.position.y;
}

void Control::drag_move(const juce::MouseEvent& e, double range_px)
{
    const double per_px = std::max(double(p_->max - p_->min) / range_px, 0.02) * (e.mods.isShiftDown() ? 1.0 / 6 : 1.0);
    acc_ = std::clamp(acc_ + double(last_y_ - e.position.y) * per_px, double(p_->min), double(p_->max));
    last_y_ = e.position.y;
    p_->put(int(std::lround(acc_)));
}

bool Control::nudge(const juce::KeyPress& k)
{
    const int c = k.getKeyCode(), big = std::max(1, std::min(12, (p_->max - p_->min) / 10));
    const int step = k.getModifiers().isShiftDown() ? big : 1;
    if (k.getModifiers().isCommandDown() || k.getModifiers().isAltDown()) return false;
    if (c == juce::KeyPress::upKey || c == juce::KeyPress::rightKey) { p_->put(p_->value() + step); return true; }
    if (c == juce::KeyPress::downKey || c == juce::KeyPress::leftKey) { p_->put(p_->value() - step); return true; }
    if (c == juce::KeyPress::returnKey) { type_in(getLocalBounds().withTrimmedTop(std::max(0, getHeight() - 24))); return true; }
    return false;
}

// ==================================================================================================== knob
void Knob::paint(juce::Graphics& g)
{
    const auto v = p_->get ? p_->get() : std::nullopt;
    const juce::Colour c = p_->bank ? th::BANK : c_;
    if (th::style().knobs) {
        const float kx = float(getWidth()) * 0.5f, ky = 40, rad = 19, a0 = -2.36f, a1 = 2.36f;
        const auto ang = [&](int x) { return a0 + (a1 - a0) * float(x - p_->min) / float(std::max(1, p_->max - p_->min)); };
        draw_label(g, {0, 0, getWidth(), 17}, juce::Justification::centred);
        juce::Path track;
        track.addCentredArc(kx, ky, rad, rad, 0, a0, a1, true);
        g.setColour(th::LINE);
        g.strokePath(track, juce::PathStrokeType(3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (v) {
            const float at = ang(std::clamp(*v, p_->min, p_->max)), from = ang(p_->neutral);
            juce::Path arc;
            arc.addCentredArc(kx, ky, rad, rad, 0, std::min(from, at), std::max(from, at) + 0.001f, true);
            g.setColour(c);
            g.strokePath(arc, juce::PathStrokeType(3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(isMouseOverOrDragging() ? th::RAISED.brighter(0.15f) : th::RAISED);
            g.fillEllipse(kx - 13, ky - 13, 26, 26);
            g.setColour(th::TEXT);
            g.drawLine({juce::Point<float>(kx, ky).getPointOnCircumference(5, at), juce::Point<float>(kx, ky).getPointOnCircumference(12, at)}, 2);
        }
        if (hasKeyboardFocus(false)) { g.setColour(c.withAlpha(0.7f)); g.drawEllipse(kx - 24, ky - 24, 48, 48, 1); }
        g.setFont(th::ui(12.5f));
        g.setColour(th::TEXT);
        g.drawFittedText(p_->value_text(), {0, getHeight() - 20, getWidth(), 18}, juce::Justification::centred, 1, 0.7f);
        return;
    }
    draw_label(g, {0, 0, getWidth() - 60, 17}, juce::Justification::centredLeft);
    g.setFont(th::ui(13));
    g.setColour(th::TEXT);
    g.drawFittedText(p_->value_text(), {getWidth() - 62, 0, 62, 17}, juce::Justification::centredRight, 1, 0.7f);
    const float x0 = TRACK_PAD, x1 = float(getWidth()) - TRACK_PAD, cy = 32;
    g.setColour(th::LINE);
    g.fillRoundedRectangle(x0, cy - 2, x1 - x0, 4, 2);
    if (!v) return;
    const float pos = x0 + (x1 - x0) * float(std::clamp(*v, p_->min, p_->max) - p_->min) / float(std::max(1, p_->max - p_->min));
    g.setColour(c);
    g.fillRoundedRectangle(x0, cy - 2, pos - x0, 4, 2);
    g.fillEllipse(pos - 7, cy - 7, 14, 14);
    if (hasKeyboardFocus(false)) g.drawEllipse(pos - 10, cy - 10, 20, 20, 2);
}
void Knob::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { menu(); return; }
    if (th::style().knobs) {                            // a knob: up and down
        drag_start(e);
        setMouseCursor(juce::MouseCursor::NoCursor);
        e.source.enableUnboundedMouseMovement(true);
        return;
    }
    acc_x_ = p_->value(p_->neutral);
    last_x_ = e.position.x;
    if (!e.mods.isShiftDown() && e.position.y > 20) {   // on the track: there at once
        const double at = std::clamp(double(e.position.x - TRACK_PAD) / std::max(1.0, double(getWidth() - 2 * TRACK_PAD)), 0.0, 1.0);
        acc_x_ = p_->min + at * (p_->max - p_->min);
        p_->put(int(std::lround(acc_x_)));
    }
}
void Knob::mouseDrag(const juce::MouseEvent& e)          // across; with shift a sixth of the speed
{
    if (e.mods.isPopupMenu()) return;
    if (th::style().knobs) { drag_move(e); return; }
    const double per_px = double(p_->max - p_->min) / std::max(1.0, double(getWidth() - 2 * TRACK_PAD)) * (e.mods.isShiftDown() ? 1.0 / 6 : 1.0);
    acc_x_ = std::clamp(acc_x_ + double(e.position.x - last_x_) * per_px, double(p_->min), double(p_->max));
    last_x_ = e.position.x;
    p_->put(int(std::lround(acc_x_)));
}
void Knob::mouseUp(const juce::MouseEvent&) { setMouseCursor(juce::MouseCursor::NormalCursor); }
void Knob::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() && p_->resettable) p_->put(p_->neutral);
    else if (th::style().knobs) type_in({2, getHeight() - 22, getWidth() - 4, 21});
    else type_in({getWidth() - 64, 0, 64, 21});
}
void Knob::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (!hasKeyboardFocus(false)) { juce::Component::mouseWheelMove(e, w); return; }   // (the page scrolls, unless the knob was clicked)
    wheel_ += double(w.deltaY) * std::max(8.0, double(p_->max - p_->min) / 8);
    const int d = int(wheel_);
    if (d) { wheel_ -= d; p_->put(p_->value() + d); }
}

// ==================================================================================================== choice, switch, number, bar
Choice::Choice(P p, bool label) : Control(std::move(p)), label_(label)
{
    for (int v = p_->min; v <= p_->max; v++) box_.addItem(p_->text(v).isEmpty() ? juce::String(v) : p_->text(v), v - p_->min + 1);
    box_.onChange = [this] { const int id = box_.getSelectedId(); if (id > 0) p_->put(id - 1 + p_->min); };
    box_.setTitle(p_->label);
    addAndMakeVisible(box_);
    refresh();
}
void Choice::refresh()
{
    const auto v = p_->get ? p_->get() : std::nullopt;
    if (v && *v >= p_->min && *v <= p_->max) box_.setSelectedId(*v - p_->min + 1, juce::dontSendNotification);
    else { box_.setSelectedId(0, juce::dontSendNotification); box_.setText(v ? juce::String(*v) : juce::String("?"), juce::dontSendNotification); }
    repaint();
}
void Choice::resized() { box_.setBounds(label_ ? getLocalBounds().withTrimmedTop(18).withHeight(26) : getLocalBounds()); }
void Choice::paint(juce::Graphics& g) { if (label_) draw_label(g, {0, 0, getWidth(), 16}, juce::Justification::centredLeft); }

void Switch::paint(juce::Graphics& g)
{
    const bool on = p_->value() != 0;
    const juce::Rectangle<float> r(1, 23, 18, 18);
    draw_label(g, {0, 0, getWidth(), 16}, juce::Justification::centredLeft);
    if (th::style().pills) {
        const juce::Rectangle<float> t(0, 22, 34, 18);
        g.setColour(on ? (p_->bank ? th::BANK : c_) : th::RAISED);
        g.fillRoundedRectangle(t, 9);
        g.setColour(isMouseOver() || hasKeyboardFocus(false) ? th::DIM : th::LINE);
        g.drawRoundedRectangle(t.reduced(0.5f), 9, 1);
        g.setColour(on ? th::BG : th::DIM);
        g.fillEllipse(on ? t.getRight() - 16 : t.getX() + 2, t.getY() + 2, 14, 14);
        g.setColour(th::TEXT);
        g.setFont(th::ui(12.5f));
        g.drawText(on ? "On" : "Off", 42, 22, 60, 18, juce::Justification::centredLeft);
        return;
    }
    g.setColour(on ? th::WARN : th::RAISED);
    g.fillRoundedRectangle(r, 2);
    g.setColour(hasKeyboardFocus(false) ? th::SAMPLE : on ? th::WARN : th::EDGE.withAlpha(isMouseOver() ? 1.0f : 0.6f));
    g.drawRoundedRectangle(r, 2, 1.5f);
    if (on) {
        juce::Path p;
        p.startNewSubPath(r.getX() + 4, r.getY() + 9.5f);
        p.lineTo(r.getX() + 7.5f, r.getY() + 13);
        p.lineTo(r.getX() + 14, r.getY() + 5.5f);
        g.setColour(juce::Colours::white);
        g.strokePath(p, juce::PathStrokeType(2));
    }
    g.setColour(th::TEXT);
    g.setFont(th::ui(13));
    g.drawText(on ? "On" : "Off", 28, 23, 60, 18, juce::Justification::centredLeft);
}
void Switch::mouseUp(const juce::MouseEvent& e) { if (e.mouseWasClicked() && !e.mods.isPopupMenu()) p_->put(p_->value() ? 0 : 1); }
bool Switch::keyPressed(const juce::KeyPress& k)
{
    if (k.getKeyCode() != juce::KeyPress::spaceKey && k.getKeyCode() != juce::KeyPress::returnKey) return false;
    p_->put(p_->value() ? 0 : 1);
    return true;
}

void Number::paint(juce::Graphics& g)
{
    if (label_) draw_label(g, {0, 0, getWidth(), 16}, juce::Justification::centredLeft);
    const auto r = box().toFloat().reduced(0.5f);
    if (label_ || isMouseOverOrDragging() || hasKeyboardFocus(false)) {
        const float round = th::style().soft_buttons ? 4.0f : 0.0f;
        g.setColour(th::RAISED);
        g.fillRoundedRectangle(r, round);
        g.setColour(hasKeyboardFocus(false) ? th::SAMPLE : th::EDGE);
        g.drawRoundedRectangle(r, round, label_ && !round ? 2.0f : 1.0f);
    }
    g.setColour(!label_ && p_->bank ? th::BANK_TEXT : th::TEXT);
    g.setFont(th::ui(13));
    g.drawFittedText(p_->value_text(), box().reduced(6, 0), juce::Justification::centredLeft, 1, 0.75f);
}
void Number::mouseDown(const juce::MouseEvent& e) { if (e.mods.isPopupMenu()) menu(); else drag_start(e); }
void Number::mouseDrag(const juce::MouseEvent& e)
{
    // a long range (a place in the wave) goes by the word, with cmd / ctrl by 100
    const double range = double(p_->max - p_->min);
    if (!e.mods.isPopupMenu()) drag_move(e, range > 4000 ? range / (e.mods.isCommandDown() ? 100.0 : 1.0) : 260);
}
void Number::mouseDoubleClick(const juce::MouseEvent&) { type_in(box()); }

void Bar::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced(0, 4);
    const auto x = [&](int v) { return r.getX() + r.getWidth() * float(v - p_->min) / float(p_->max - p_->min); };
    const float a = x(p_->neutral), b = x(p_->value(p_->neutral));
    const bool soft = th::style().soft_buttons;
    g.setColour(th::RAISED);
    g.fillRoundedRectangle(r, soft ? 3.0f : 0.0f);
    g.setColour(c_.withAlpha(soft ? 0.75f : 0.35f));
    g.fillRect(std::min(a, b), r.getY(), std::abs(b - a), r.getHeight());
    g.setColour(th::DIM);
    g.fillRect(a - 0.5f, r.getY(), 1.0f, 4.0f);
    g.fillRect(a - 0.5f, r.getBottom() - 4, 1.0f, 4.0f);
    g.setColour(hasKeyboardFocus(false) ? c_ : th::EDGE);
    if (!soft) g.drawRect(r, 1.0f);
    else if (hasKeyboardFocus(false)) g.drawRoundedRectangle(r.reduced(0.5f), 3, 1);
    g.setColour(th::TEXT);
    g.setFont(th::ui(12.5f));
    g.drawText(p_->value_text(), r, juce::Justification::centred, false);
}
void Bar::mouseDown(const juce::MouseEvent& e) { if (e.mods.isPopupMenu()) menu(); else mouseDrag(e); }
void Bar::mouseDrag(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu()) p_->put(p_->min + int(std::lround(double(e.position.x) / std::max(1, getWidth()) * (p_->max - p_->min))));
}
void Bar::mouseDoubleClick(const juce::MouseEvent&) { type_in(getLocalBounds()); }

// ==================================================================================================== graphs
void Graph::back(juce::Graphics& g) const
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(th::MAP);
    if (th::style().filled_panels) g.fillRoundedRectangle(r, 4);
    else { g.fillRect(r); g.setColour(th::EDGE); g.drawRect(r, 2.0f); }
    g.reduceClipRegion(getLocalBounds().reduced(2));   // (nothing drawn after this can reach the outline)
}
void Graph::fill_line(juce::Graphics& g, const juce::Path& line, float base) const
{
    juce::Path f = line;
    const auto b = line.getBounds();
    f.lineTo(b.getRight(), base);
    f.lineTo(b.getX(), base);
    f.closeSubPath();
    g.setColour(c_.withAlpha(0.18f));
    g.fillPath(f);
    g.setColour(c_);
    g.strokePath(line, juce::PathStrokeType(2, juce::PathStrokeType::curved));
}
void Graph::dot(juce::Graphics& g, juce::Point<float> p, bool hot) const
{
    const float r = hot ? 6.0f : 4.5f;
    const auto in = getLocalBounds().toFloat().reduced(2 + r);
    p = {std::clamp(p.x, in.getX(), in.getRight()), std::clamp(p.y, in.getY(), in.getBottom())};   // (a dot at an end stays whole)
    g.setColour(th::MAP);
    g.fillEllipse(p.x - r - 1, p.y - r - 1, 2 * r + 2, 2 * r + 2);
    g.setColour(hot ? th::TEXT : c_);
    g.fillEllipse(p.x - r, p.y - r, 2 * r, 2 * r);
}

// a rate of 127 is the fastest (no width), 0 the slowest (the whole segment)
float EnvGraph::level_y(const P& p, float otherwise) const
{
    const auto a = area();
    const float v = p ? float(p->value() - p->min) / float(p->max - p->min) : otherwise;
    return a.getBottom() - v * a.getHeight();
}
EnvGraph::Points EnvGraph::points() const
{
    const auto a = area();
    const auto w = [&](const P& p) { return seg() * (1.0f - float(p->value(127)) / 127.0f); };
    Points q;
    q.init = {a.getX(), level_y(r_.il, 0)};
    q.attack = {q.init.x + w(r_.ar), level_y(r_.al, 1)};
    q.sustain = {q.attack.x + w(r_.dr), level_y(r_.sl, 1)};
    q.hold = {std::max(q.sustain.x + 14, a.getX() + a.getWidth() * 0.66f), q.sustain.y};
    q.release = {std::min(a.getRight(), q.hold.x + w(r_.rr)), level_y(r_.rl, 0)};
    return q;
}
int EnvGraph::rate_at(float dx) const { return std::clamp(int(std::lround(127 * (1 - dx / seg()))), 0, 127); }
int EnvGraph::level_at(const P& p, float y) const
{
    const auto a = area();
    return p->min + int(std::lround((a.getBottom() - y) / a.getHeight() * float(p->max - p->min)));
}
void EnvGraph::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const auto q = points();
    const float zero = r_.sl && r_.sl->min < 0 ? a.getCentreY() : a.getBottom();
    g.setColour(th::LINE);
    g.drawHorizontalLine(int(zero), a.getX(), a.getRight());
    const float dash[2] = {3, 3};
    g.drawDashedLine({q.hold.x, a.getY(), q.hold.x, a.getBottom()}, dash, 2);
    juce::Path l;
    l.startNewSubPath(q.init);
    l.lineTo(q.attack);
    // (the level moves in dB: a decay looks curved)
    l.quadraticTo(q.attack.x + (q.sustain.x - q.attack.x) * 0.25f, q.sustain.y + (q.attack.y - q.sustain.y) * 0.3f, q.sustain.x, q.sustain.y);
    l.lineTo(q.hold);
    l.quadraticTo(q.hold.x + (q.release.x - q.hold.x) * 0.25f, q.release.y + (q.hold.y - q.release.y) * 0.3f, q.release.x, q.release.y);
    fill_line(g, l, zero);
    if (r_.il) dot(g, q.init, hot_ == 0);
    dot(g, q.attack, hot_ == 1);
    dot(g, q.sustain, hot_ == 2);
    dot(g, q.release, hot_ == 3);
    static const char* const names[] = {"Start", "Attack", "Decay / sustain", "Release"};
    if (hot_ >= 0) { g.setColour(th::DIM); g.setFont(th::ui(11.5f)); g.drawText(names[hot_], a.reduced(4, 1), juce::Justification::topRight, false); }
}
int EnvGraph::hit(juce::Point<float> p) const
{
    const auto q = points();
    const juce::Point<float> d[4] = {q.init, q.attack, q.sustain, q.release};
    int best = -1;
    float bd = 16;
    for (int i = r_.il ? 0 : 1; i < 4; i++) { const float x = d[i].getDistanceFrom(p); if (x < bd) { bd = x; best = i; } }
    return best;
}
void EnvGraph::mouseMove(const juce::MouseEvent& e) { const int h = hit(e.position); if (h != hot_) { hot_ = h; repaint(); } }
void EnvGraph::mouseDown(const juce::MouseEvent& e) { hot_ = hit(e.position); repaint(); }
void EnvGraph::mouseDrag(const juce::MouseEvent& e)
{
    const auto q = points();
    if (hot_ == 0 && r_.il) r_.il->put(level_at(r_.il, e.position.y));
    if (hot_ == 1) { r_.ar->put(rate_at(e.position.x - q.init.x)); if (r_.al) r_.al->put(level_at(r_.al, e.position.y)); }
    if (hot_ == 2) { r_.dr->put(rate_at(e.position.x - q.attack.x)); if (r_.sl) r_.sl->put(level_at(r_.sl, e.position.y)); }
    if (hot_ == 3) { r_.rr->put(rate_at(e.position.x - q.hold.x)); if (r_.rl) r_.rl->put(level_at(r_.rl, e.position.y)); }
}

double FilterGraph::response_db(int type, double x, double cutoff, double reso, double dist, double gain)
{
    // ten octaves across; a two-pole shape at each corner
    const double q = 0.7 * std::pow(18.0, reso);
    const auto lp = [&](double c, double qq) { const double w = std::exp2((x - c) * 10); return -10 * std::log10((1 - w * w) * (1 - w * w) + w * w / (qq * qq)); };
    const auto hp = [&](double c, double qq) { const double w = std::exp2((c - x) * 10); return -10 * std::log10((1 - w * w) * (1 - w * w) + w * w / (qq * qq)); };
    const auto bump = [&](double c, double db) { const double o = (x - c) * 10; return db * std::exp(-o * o / (0.15 + 1.5 * (1 - reso))); };
    const double c2 = cutoff + dist * 0.5;
    switch (type) {
    case 1: case 2: case 3: return lp(cutoff, q);
    case 4: case 5: return hp(cutoff, q);
    case 6: return bump(cutoff, 30) - 30 + 6 * reso;
    case 7: return bump(cutoff, -36);
    case 8: case 9: return bump(cutoff, 6 + 18 * std::max(0.0, gain));
    case 10: return bump(cutoff, 15) + bump(c2, 15);
    case 11: return bump(cutoff, -24) + bump(c2, -24);
    case 12: return std::max(lp(cutoff, q), lp(c2, q) - 6);
    case 13: return lp(cutoff, 0.7) + bump(c2, 15);
    case 14: return std::max(hp(cutoff, q), hp(c2, q) - 6);
    case 15: return hp(cutoff, 0.7) + bump(c2, 15);
    case 16: return lp(std::max(cutoff, c2), q) + hp(std::min(cutoff, c2), 0.7);
    default: return 0;
    }
}
void FilterGraph::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const int type = type_->value();
    const double c = cutoff_->value(127) / 127.0, r = reso_->value() / 31.0, d = dist_->value() / 63.0, gn = gain_->value() / 31.0;
    const auto y = [&](double db) { return a.getY() + a.getHeight() * float(std::clamp((24 - db) / 66, 0.0, 1.0)); };
    g.setColour(th::LINE);
    g.drawHorizontalLine(int(y(0)), a.getX(), a.getRight());
    juce::Path l;
    for (int i = 0; i <= int(a.getWidth()); i += 2) {
        const float py = y(response_db(type, double(i) / a.getWidth(), c, r, d, gn));
        if (i) l.lineTo(a.getX() + float(i), py); else l.startNewSubPath(a.getX(), py);
    }
    fill_line(g, l, a.getBottom());
    g.setFont(th::ui(11.5f));
    g.setColour(th::DIM);
    if (type) dot(g, {a.getX() + float(c) * a.getWidth(), y(response_db(type, c, c, r, d, gn))}, isMouseOverOrDragging());
    g.drawText(type ? type_->text(type) + ": shape for orientation" : juce::String("Filter bypassed"), a.reduced(4, 1), juce::Justification::topRight, false);
}
void FilterGraph::mouseDrag(const juce::MouseEvent& e)
{
    if (!type_->value()) return;
    const auto a = area();
    cutoff_->put(int(std::lround((e.position.x - a.getX()) / a.getWidth() * 127)));
    if (e.getDistanceFromDragStartY() != 0 || !e.mouseWasClicked()) reso_->put(int(std::lround((a.getBottom() - e.position.y) / a.getHeight() * 31)));
}

double EqGraph::hz(int v) const
{
    const juce::String t = freq_->text(v);
    return t.getDoubleValue() * (t.contains("k") ? 1000 : 1);
}
void EqGraph::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const double f0 = std::max(20.0, hz(freq_->value(30))), db = gain_->value(64) - 64, q = std::max(0.1, width_->value(10) / 10.0);
    const int type = type_->value();
    const auto y = [&](double v) { return std::clamp(a.getCentreY() - float(v / 15) * a.getHeight() * 0.5f, a.getY(), a.getBottom()); };
    g.setFont(th::ui(10.5f));
    for (const auto& [f, t] : {std::pair<double, const char*>{100, "100"}, {1000, "1k"}, {10000, "10k"}}) {
        const float x = a.getX() + float(std::log10(f / 20) / 3) * a.getWidth();
        g.setColour(th::LINE.withAlpha(0.6f));
        g.drawVerticalLine(int(x), a.getY(), a.getBottom());
        g.setColour(th::FAINT);
        g.drawText(t, int(x) + 3, int(a.getBottom()) - 12, 30, 12, juce::Justification::centredLeft, false);
    }
    g.setColour(th::LINE);
    g.drawHorizontalLine(int(y(0)), a.getX(), a.getRight());
    juce::Path l;
    for (int i = 0; i <= int(a.getWidth()); i += 2) {
        const double f = 20 * std::pow(1000.0, double(i) / a.getWidth()), o = std::log2(f / f0);
        const double v = type == 1 ? db / (1 + std::pow(f / f0, 2)) : type == 2 ? db / (1 + std::pow(f0 / f, 2)) : db / (1 + std::pow(2 * q * std::sinh(o * 0.5 * std::log(2.0)), 2));
        if (i) l.lineTo(a.getX() + float(i), y(v)); else l.startNewSubPath(a.getX(), y(v));
    }
    fill_line(g, l, y(0));
    dot(g, {a.getX() + float(std::log10(f0 / 20) / 3) * a.getWidth(), y(type ? db / 2 : db)}, isMouseOverOrDragging());
}
void EqGraph::mouseDrag(const juce::MouseEvent& e)
{
    const auto a = area();
    const double f = 20 * std::pow(1000.0, std::clamp(double(e.position.x - a.getX()) / a.getWidth(), 0.0, 1.0));
    int best = freq_->min;
    for (int v = freq_->min; v <= freq_->max; v++) if (std::abs(std::log(hz(v) / f)) < std::abs(std::log(hz(best) / f))) best = v;
    freq_->put(best);
    if (e.getDistanceFromDragStartY() != 0 || !e.mouseWasClicked())
        gain_->put(64 + int(std::lround((a.getCentreY() - e.position.y) / (a.getHeight() * 0.5f) * 15 * (type_->value() ? 2 : 1))));
}

juce::Point<float> ScaleGraph::at(int i) const
{
    const auto a = area();
    return {a.getX() + a.getWidth() * float(k_[i]->value()) / 127.0f, a.getBottom() - a.getHeight() * float(v_[i]->value() - v_[i]->min) / float(v_[i]->max - v_[i]->min)};
}
void ScaleGraph::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const float zero = v_[0]->min < 0 ? a.getCentreY() : a.getBottom();
    g.setColour(th::LINE);
    g.drawHorizontalLine(int(zero), a.getX(), a.getRight());
    const auto p = at(0), q = at(1);
    juce::Path l;
    l.startNewSubPath(a.getX(), p.x <= q.x ? p.y : q.y);
    if (p.x <= q.x) { l.lineTo(p); l.lineTo(q); } else { l.lineTo(q); l.lineTo(p); }
    l.lineTo(a.getRight(), p.x <= q.x ? q.y : p.y);
    fill_line(g, l, zero);
    dot(g, p, isMouseOverOrDragging() && drag_ == 0);
    dot(g, q, isMouseOverOrDragging() && drag_ == 1);
}
void ScaleGraph::mouseDown(const juce::MouseEvent& e) { drag_ = at(0).getDistanceFrom(e.position) <= at(1).getDistanceFrom(e.position) ? 0 : 1; }
void ScaleGraph::mouseDrag(const juce::MouseEvent& e)
{
    const auto a = area();
    k_[drag_]->put(int(std::lround((e.position.x - a.getX()) / a.getWidth() * 127)));
    v_[drag_]->put(v_[drag_]->min + int(std::lround((a.getBottom() - e.position.y) / a.getHeight() * float(v_[drag_]->max - v_[drag_]->min))));
}

void LfoGraph::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const juce::String w = wave_->text(wave_->value());
    const double cycles = 1.5 + 10.5 * speed_->value() / 127.0, delay = delay_ ? 0.6 * delay_->value() / 127.0 : 0.0;
    static const float rnd[16] = {0.3f, -0.7f, 0.9f, -0.2f, 0.5f, -0.95f, 0.1f, 0.75f, -0.4f, 0.6f, -0.8f, 0.2f, -0.1f, 0.85f, -0.55f, 0.4f};
    juce::Path l;
    for (int i = 0; i <= int(a.getWidth()); i++) {
        const double x = double(i) / a.getWidth(), ph = x * cycles, f = ph - std::floor(ph);
        const double v = w == "Saw" ? 1 - 2 * f : w == "Square" ? (f < 0.5 ? 1 : -1) : w == "S/H" || w == "Step wave" ? rnd[int(ph * 2) & 15]
                       : w == "Sine" ? std::sin(f * 6.283185) : (f < 0.25 ? 4 * f : f < 0.75 ? 2 - 4 * f : 4 * f - 4);
        const double fade = delay <= 0 ? 1 : std::clamp((x - delay) / 0.1 + 0.5, 0.0, 1.0);
        const float y = a.getCentreY() - float(v * fade) * a.getHeight() * 0.42f;
        if (i) l.lineTo(a.getX() + float(i), y); else l.startNewSubPath(a.getX(), y);
    }
    g.setColour(th::LINE);
    g.drawHorizontalLine(int(a.getCentreY()), a.getX(), a.getRight());
    g.setColour(c_);
    g.strokePath(l, juce::PathStrokeType(1.8f));
}

void StepBars::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const float w = a.getWidth() / float(std::max<size_t>(1, s_.size()));
    g.setFont(th::ui(10.5f));
    for (size_t i = 0; i < s_.size(); i++) {
        const float h = (a.getHeight() - 14) * float(s_[i]->value()) / 127.0f, x = a.getX() + w * float(i);
        g.setColour(th::RAISED.withAlpha(0.6f));
        g.fillRect(x + 1.5f, a.getY(), w - 3, a.getHeight() - 14);
        g.setColour(c_);
        g.fillRect(x + 1.5f, a.getBottom() - 14 - h, w - 3, h);
        g.setColour(th::FAINT);
        g.drawText(juce::String(int(i) + 1), juce::Rectangle<float>(x, a.getBottom() - 12, w, 12), juce::Justification::centred, false);
    }
}
void StepBars::mouseDrag(const juce::MouseEvent& e)
{
    const auto a = area();
    if (s_.empty()) return;
    const int i = std::clamp(int((e.position.x - a.getX()) / a.getWidth() * float(s_.size())), 0, int(s_.size()) - 1);
    s_[size_t(i)]->put(int(std::lround((a.getBottom() - 14 - e.position.y) / (a.getHeight() - 14) * 127)));
}

// connection 0-4: 1 / 2 / 3, 1>2 / 3, 1>2>3, 1 / 2>3, 1>2<3
void RouteView::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    const int c = conn_->value();
    const float bw = 58, bh = 20, x[3] = {a.getX() + a.getWidth() * 0.12f, a.getX() + a.getWidth() * 0.42f, a.getX() + a.getWidth() * 0.72f};
    const float mid = a.getCentreY();
    juce::Rectangle<float> b[3];
    for (int i = 0; i < 3; i++) b[i] = {x[i], mid - bh / 2, bw, bh};
    if (c == 0) for (int i = 0; i < 3; i++) b[i] = {x[1], a.getY() + float(i) * (bh + 7), bw, bh};
    if (c == 1) { b[0] = {x[0], mid - bh - 4, bw, bh}; b[1] = {x[1], mid - bh - 4, bw, bh}; b[2] = {x[1], mid + 6, bw, bh}; }
    if (c == 3) { b[0] = {x[1], mid - bh - 4, bw, bh}; b[1] = {x[0], mid + 6, bw, bh}; b[2] = {x[1], mid + 6, bw, bh}; }
    if (c == 4) { b[0] = {x[0], mid - bh - 4, bw, bh}; b[2] = {x[0], mid + 6, bw, bh}; b[1] = {x[1], mid - bh / 2, bw, bh}; }
    const auto arrow = [&](juce::Point<float> p, juce::Point<float> q) {
        g.setColour(th::DIM);
        juce::Path l;
        const float mx = (p.x + q.x) / 2;
        l.startNewSubPath(p); l.lineTo(mx, p.y); l.lineTo(mx, q.y); l.lineTo(q.x - 5, q.y);
        g.strokePath(l, juce::PathStrokeType(1.5f));
        juce::Path t;
        t.addTriangle(q.x, q.y, q.x - 6, q.y - 3.5f, q.x - 6, q.y + 3.5f);
        g.fillPath(t);
    };
    const auto in = [&](int i) { return juce::Point<float>(b[i].getX(), b[i].getCentreY()); };
    const auto out = [&](int i) { return juce::Point<float>(b[i].getRight(), b[i].getCentreY()); };
    const auto to_out = [&](int i) { arrow(out(i), {a.getRight(), out(i).y}); };
    if (c == 1 || c == 2 || c == 4) arrow(out(0), in(1)); else to_out(0);
    if (c == 2 || c == 3) arrow(out(1), in(2)); else to_out(1);
    if (c == 4) arrow(out(2), in(1)); else to_out(2);
    g.setFont(th::ui(12, true));
    for (int i = 0; i < 3; i++) {
        g.setColour(c_.withAlpha(0.25f));
        g.fillRoundedRectangle(b[i], 3);
        g.setColour(c_);
        g.drawRoundedRectangle(b[i], 3, 1);
        g.setColour(th::TEXT);
        g.drawText("FX " + juce::String(first_ + i), b[i], juce::Justification::centred, false);
    }
}

juce::Rectangle<float> ToggleGrid::cell(int row, int col) const
{
    const auto a = area();
    const float lw = 150, w = (a.getWidth() - lw) / float(cols());
    return {a.getX() + lw + w * float(col) + 1, a.getY() + 18 + float(row) * 34, w - 2, 26};
}
void ToggleGrid::paint(juce::Graphics& g)
{
    back(g);
    const auto a = area();
    for (int c = 0; c < cols(); c++) {
        g.setColour(th::DIM);
        g.setFont(th::ui(10.5f));
        g.drawText((c < 16 ? "A" : "B") + juce::String(c % 16 + 1), cell(0, c).withY(a.getY()).withHeight(16), juce::Justification::centred, false);
        for (int r = 0; r < rows_.size(); r++) {
            const size_t i = size_t(r * cols() + c);
            const bool on = i < cells_.size() && cells_[i]->value() != 0;
            g.setColour(on ? c_ : th::RAISED);
            g.fillRoundedRectangle(cell(r, c), 3);
        }
    }
    g.setFont(th::ui(12.5f));
    g.setColour(th::TEXT);
    for (int r = 0; r < rows_.size(); r++) g.drawText(rows_[r], juce::Rectangle<float>(a.getX() + (th::style().filled_panels ? 0 : 6), cell(r, 0).getY(), 140, 26), juce::Justification::centredLeft, true);
}
void ToggleGrid::mouseUp(const juce::MouseEvent& e)
{
    for (int r = 0; r < rows_.size(); r++)
        for (int c = 0; c < cols(); c++)
            if (const size_t i = size_t(r * cols() + c); i < cells_.size() && cell(r, c).contains(e.position)) { cells_[i]->put(cells_[i]->value() ? 0 : 1); return; }
}

// ==================================================================================================== a module
int Module::layout(int w)
{
    constexpr int PAD = 12, GAP = 8;
    const int HEAD = th::style().filled_panels ? 32 : 38;
    int y = HEAD;
    const int iw = w - 2 * PAD;
    const auto flow = [&](bool knobs) {
        int x = 0, h = 0;
        for (auto& c : items_) {
            if (c->knob() != knobs || c->want_w() >= 10000) continue;
            const int cw = std::min(iw, c->want_w());
            if (x && x + cw > iw) { y += h + GAP; x = 0; h = 0; }
            c->setBounds(PAD + x, y, cw, c->want_h());
            x += cw + (!knobs ? 12 : th::style().knobs ? 4 : 14);
            h = std::max(h, c->want_h());
        }
        if (h) y += h + GAP;
    };
    for (auto& c : items_)
        if (c->want_w() >= 10000) { c->setBounds(PAD, y, iw, c->want_h()); y += c->want_h() + GAP; }
    flow(false);
    flow(true);
    setSize(w, y + PAD - GAP);
    return getHeight();
}
void Module::refresh() { for (auto& c : items_) c->refresh(); repaint(); }
void Module::paint(juce::Graphics& g)
{
    int x = 12;
    if (th::style().filled_panels) {
        g.setColour(th::PANEL);
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 6);
        if (power_) {
            const bool on = power_->value() != 0;
            g.setColour(on ? c_ : th::FAINT);
            g.drawEllipse(power_box().toFloat().reduced(1.5f), 1.6f);
            if (on) g.fillEllipse(power_box().toFloat().reduced(5));
            x = 34;
        }
        g.setColour(power_ && !power_->value() ? th::DIM : c_);
        g.setFont(th::ui(13, true));
        g.drawText(title_, x, 6, getWidth() - x - 10, 20, juce::Justification::centredLeft, true);
        return;
    }
    if (power_) {
        const bool on = power_->value() != 0;
        const auto b = power_box().toFloat();
        g.setColour(on ? th::WARN : th::RAISED);
        g.fillRoundedRectangle(b, 2);
        g.setColour(on ? th::WARN : th::EDGE.withAlpha(0.6f));
        g.drawRoundedRectangle(b, 2, 1.5f);
        if (on) {
            juce::Path p;
            p.startNewSubPath(b.getX() + 3.5f, b.getY() + 8.5f);
            p.lineTo(b.getX() + 6.5f, b.getY() + 11.5f);
            p.lineTo(b.getX() + 12.5f, b.getY() + 5);
            g.setColour(juce::Colours::white);
            g.strokePath(p, juce::PathStrokeType(2));
        }
        x = 34;
    } else {
        g.setColour(c_);
        g.fillRect(12, 11, 10, 10);
        x = 30;
    }
    g.setColour(power_ && !power_->value() ? th::DIM : th::TEXT);
    g.setFont(th::display(18));
    g.drawText(title_.toUpperCase(), x, 5, getWidth() - x - 10, 22, juce::Justification::centredLeft, true);
    g.setColour(th::EDGE);
    g.fillRect(12, 29, getWidth() - 24, 2);
}
void Module::mouseUp(const juce::MouseEvent& e)
{
    if (power_ && e.mouseWasClicked() && power_box().expanded(6).contains(e.getPosition())) power_->put(power_->value() ? 0 : 1);
}

}  // namespace aseries
