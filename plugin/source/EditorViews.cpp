#include "EditorViews.h"

#include <algorithm>
#include <cmath>

#include "PluginProcessor.h"

namespace aseries {

using edtools::Range;

namespace {
bool black(int k) { const int n = k % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }
const juce::String DASH = juce::String::fromUTF8("–");
juce::String keys_text(const Range& r)
{
    return "keys " + ed::note_name(r.kl) + DASH + ed::note_name(r.kh) + ", velocity " + juce::String(r.vl) + DASH + juce::String(r.vh) + ", root " + ed::note_name(r.orig);
}
}  // namespace

// ==================================================================================================== the map
void MapView::refresh()
{
    if (grab_ && grab_ != 'L') return;                 // (a drag goes on; mouseUp refreshes)
    zs_ = h_.model.zones(h_.model.prog);
    hover_ = -1;
    repaint();
}

Range MapView::range(int i) const
{
    const auto it = std::find(dragged_.begin(), dragged_.end(), i);
    if (moved_ && it != dragged_.end()) return now_[size_t(it - dragged_.begin())];
    const auto& z = zs_[size_t(i)];
    return {z.raw.kl, z.raw.kh, z.raw.vl, z.raw.vh, z.orig};
}

juce::Rectangle<float> MapView::zone_rect(int i) const
{
    const auto& z = zs_[size_t(i)];
    const Range r = range(i);
    // the program's own limits cut a zone, except while its new range is being drawn (setting it widens them)
    const bool d = moved_ && std::find(dragged_.begin(), dragged_.end(), i) != dragged_.end() && z.bank.empty();
    const int a = d ? r.kl : std::max(r.kl, z.lim.kl), b = d ? r.kh : std::min(r.kh, z.lim.kh);
    const int lo = d ? r.vl : std::max(r.vl, z.lim.vl), hi = d ? r.vh : std::min(r.vh, z.lim.vh);
    if (b < a || hi < lo) return {};
    const float w = float(getWidth()), x0 = h_.axis.x(float(a), w), x1 = h_.axis.x(float(b + 1), w);
    return {x0, vy(float(hi + 1)), x1 - x0, vy(float(lo)) - vy(float(hi + 1))};
}

std::vector<int> MapView::under(juce::Point<float> p) const
{
    std::vector<int> v;
    if (p.x < KeyAxis::GUT) return v;
    for (int i = 0; i < int(zs_.size()); i++) {
        const auto r = zone_rect(i);
        if (!r.isEmpty() && (r.contains(p) || (h_.picked.count(key_of(zs_[size_t(i)])) && r.expanded(4).contains(p)))) v.push_back(i);
    }
    std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
        const bool sa = h_.picked.count(key_of(zs_[size_t(a)])) != 0, sb = h_.picked.count(key_of(zs_[size_t(b)])) != 0;
        if (sa != sb) return sa;
        const auto ra = zone_rect(a), rb = zone_rect(b);
        return ra.getWidth() * ra.getHeight() < rb.getWidth() * rb.getHeight();
    });
    return v;
}

char MapView::handle(int i, juce::Point<float> p) const
{
    if (!h_.picked.count(key_of(zs_[size_t(i)]))) return 'm';
    const auto r = zone_rect(i);
    const float rx = h_.axis.x(float(zs_[size_t(i)].orig) + 0.5f, float(getWidth()));
    if (std::abs(p.x - rx) <= 6 && r.getBottom() - p.y <= 12 && p.y <= r.getBottom()) return 'o';
    const float e = std::min(5.0f, r.getWidth() / 4);
    if (std::abs(p.x - r.getX()) <= e) return 'l';
    if (std::abs(p.x - r.getRight()) <= e) return 'r';
    if (std::abs(p.y - r.getY()) <= 5) return 't';
    if (std::abs(p.y - r.getBottom()) <= 5) return 'b';
    return 'm';
}

static bool live_input(EditorModel& m)               // the program shown has its audio input on
{
    std::lock_guard<std::recursive_mutex> l(m.m);
    const auto it = m.pparams.find(m.prog);
    if (it == m.pparams.end()) return false;
    const auto v = it->second.v.find(EditorModel::pkey({1, 3, 0, 0, 0, 0}));
    return v != it->second.v.end() && v->second != 0;
}
void MapView::paint(juce::Graphics& g)
{
    const float w = float(getWidth()), h = float(getHeight()), gut = KeyAxis::GUT;
    const auto& ax = h_.axis;
    g.fillAll(th::MAP);
    g.saveState();
    g.reduceClipRegion(int(gut), 0, getWidth() - int(gut), getHeight());
    for (int k = int(ax.lo); k <= std::min(127, int(ax.lo + ax.n)); k++) {
        const float x0 = ax.x(float(k), w), x1 = ax.x(float(k + 1), w);
        if (h_.proc.note_held(k)) { g.setColour(th::TEXT.withAlpha(0.16f)); g.fillRect(x0, 0.0f, x1 - x0, h); }
        else if (black(k)) { g.setColour(th::BAR.withAlpha(0.8f)); g.fillRect(x0, 0.0f, x1 - x0, h); }
        if (k % 12 == 0) { g.setColour(th::LINE); g.fillRect(x0, 0.0f, 1.0f, h); }
    }
    g.setColour(th::LINE.withAlpha(0.7f));
    for (int v : {32, 64, 96}) g.drawHorizontalLine(int(vy(float(v))), gut, w);
    if (drop_ && drop_key_ >= 0) { g.setColour(th::MAP_SAMPLE.withAlpha(0.45f)); g.fillRect(ax.x(float(drop_key_), w), 0.0f, ax.x(float(drop_key_ + 1), w) - ax.x(float(drop_key_), w), h); }

    // the zones, the selected ones on top, the one shown below last
    std::vector<int> order;
    const ZoneKey prim{h_.model.sel.sample, h_.model.sel.idx};
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < int(zs_.size()); i++) {
            const ZoneKey k = key_of(zs_[size_t(i)]);
            if ((k == prim ? 2 : h_.picked.count(k) ? 1 : 0) == pass) order.push_back(i);
        }
    for (int i : order) {
        const auto& z = zs_[size_t(i)];
        const ZoneKey k = key_of(z);
        const auto r = zone_rect(i).reduced(0.5f);
        if (r.isEmpty()) continue;
        const bool sel = h_.picked.count(k) != 0;
        const juce::Colour c = z.bank.empty() ? th::MAP_SAMPLE : th::BANK;
        const int how = sel ? 0 : i == hover_ ? 1 : 2;
        g.setColour(c.withAlpha(z.bank.empty() ? th::SAMPLE_ALPHA[how] : th::BANK_ALPHA[how]));
        g.fillRect(r);
        if (th::style().filled_panels) {               // outlined in its own colour
            g.setColour(k == prim ? th::TEXT : c.withAlpha(sel ? 1.0f : 0.65f));
            g.drawRect(r, sel ? 1.6f : 1.0f);
        } else {
            g.setColour(k == prim ? th::WARN : sel ? th::WARN.withAlpha(0.7f) : th::EDGE);
            g.drawRect(r, sel ? 2.0f : 1.0f);
        }
        if (r.getWidth() > 26 && r.getHeight() > 14) {
            g.setFont(th::ui(11.5f, sel));
            g.setColour(sel ? th::TEXT : th::TEXT.withAlpha(0.75f));
            g.drawText(z.sample, r.reduced(5, 2).removeFromTop(16), juce::Justification::centredLeft, true);
        } else if (r.getHeight() > 60 && r.getWidth() >= 10) {   // a narrow one: its name upright
            g.saveState();
            g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi, r.getCentreX(), r.getCentreY()));
            g.setFont(th::ui(std::min(11.0f, r.getWidth() - 1)));
            g.setColour(th::TEXT.withAlpha(sel ? 1.0f : 0.7f));
            g.drawText(z.sample, juce::Rectangle<float>(r.getCentreX() - r.getHeight() / 2 + 4, r.getCentreY() - r.getWidth() / 2, r.getHeight() - 8, r.getWidth()),
                       juce::Justification::centredLeft, true);
            g.restoreState();
        }
        if (sel) {                                     // the root key
            const float x = ax.x(float(range(i).orig) + 0.5f, w);
            juce::Path p;
            p.addTriangle(x - 5, r.getBottom() - 1, x + 5, r.getBottom() - 1, x, r.getBottom() - 10);
            g.setColour(th::TEXT);
            g.fillPath(p);
        }
    }
    if (grab_ == 'L' && !lasso_.isEmpty()) {
        g.setColour(th::TEXT.withAlpha(0.12f));
        g.fillRect(lasso_);
        g.setColour(th::TEXT.withAlpha(0.7f));
        g.drawRect(lasso_, 1);
    }
    g.restoreState();
    // the velocity scale
    g.setColour(th::PANEL);
    g.fillRect(0.0f, 0.0f, gut, h);
    g.setFont(th::ui(10.5f));
    g.setColour(th::DIM);
    for (int v : {127, 96, 64, 32, 0}) {
        const float y = std::clamp(vy(float(v)) - 6, 1.0f, h - 13);
        g.drawText(juce::String(v), juce::Rectangle<float>(0, y, gut - 6, 12), juce::Justification::centredRight, false);
    }
    if (zs_.empty()) {
        g.setColour(th::DIM);
        g.setFont(th::ui(14));
        g.drawText(h_.model.programs.empty() ? "Click Read memory to load what is in the sampler." : (live_input(h_.model) ? "This program plays the audio input through its effects. Samples can be added too." : "This program is empty. Drag samples here from the list, or drop WAV or AIFF files."),
                   getLocalBounds().withTrimmedLeft(int(gut)), juce::Justification::centred);
    }
    if (drop_) { g.setColour(th::MAP_SAMPLE); g.drawRect(getLocalBounds().toFloat(), 2); }
}

void MapView::mouseMove(const juce::MouseEvent& e)
{
    const auto u = under(e.position);
    const int i = u.empty() ? -1 : u[0];
    if (i != hover_) { hover_ = i; repaint(); }
    const char c = i < 0 ? 0 : handle(i, e.position);
    setMouseCursor(c == 'l' || c == 'r' || c == 'o' ? juce::MouseCursor::LeftRightResizeCursor
                   : c == 't' || c == 'b' ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    if (i >= 0) h_.hint(juce::String(zs_[size_t(i)].sample) + (zs_[size_t(i)].bank.empty() ? "" : " (bank " + juce::String(zs_[size_t(i)].bank) + ")") + ": " + keys_text(range(i)));
    else if (e.position.x >= KeyAxis::GUT) h_.hint(ed::note_name(h_.axis.key_at(e.position.x, float(getWidth()))) + ", velocity " + juce::String(vel_at(e.position.y)));
}
void MapView::mouseExit(const juce::MouseEvent&) { hover_ = -1; h_.hint({}); repaint(); }

void MapView::mouseDown(const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    from_ = e.position;
    moved_ = false;
    axis_ = 0;
    dragged_.clear();
    const auto u = under(e.position);
    down_ = u.empty() ? -1 : u[0];
    const bool add = e.mods.isShiftDown() || e.mods.isCommandDown();
    if (down_ < 0) {
        if (e.mods.isPopupMenu()) { h_.zone_menu(h_.axis.key_at(e.position.x, float(getWidth()))); return; }
        grab_ = 'L';
        lasso_ = {};
        if (!add) h_.select({}, {"", -1});
        return;
    }
    const ZoneKey k = key_of(zs_[size_t(down_)]);
    was_picked_ = h_.picked.count(k) != 0;
    grab_ = handle(down_, e.position);
    auto keys = h_.picked;
    if (add && was_picked_ && !e.mods.isPopupMenu()) {
        keys.erase(k);
        grab_ = 0;
        h_.select(keys, keys.empty() ? ZoneKey{"", -1} : *keys.begin());
        return;
    }
    if (!add && !was_picked_) keys.clear();
    keys.insert(k);
    h_.select(keys, k);
    if (e.mods.isPopupMenu()) { grab_ = 0; h_.zone_menu(h_.axis.key_at(e.position.x, float(getWidth()))); return; }
    before_.clear();
    for (int i = 0; i < int(zs_.size()); i++)
        if (h_.picked.count(key_of(zs_[size_t(i)]))) { dragged_.push_back(i); before_.push_back(range(i)); }
    now_ = before_;
}

void MapView::mouseDrag(const juce::MouseEvent& e)
{
    if (grab_ == 'L') {
        lasso_ = juce::Rectangle<float>(from_, e.position);
        std::set<ZoneKey> keys;
        if (e.mods.isShiftDown() || e.mods.isCommandDown()) keys = h_.picked;
        ZoneKey first{"", -1};
        for (int i = 0; i < int(zs_.size()); i++)
            if (zone_rect(i).intersects(lasso_)) { keys.insert(key_of(zs_[size_t(i)])); if (first.second < 0) first = key_of(zs_[size_t(i)]); }
        if (keys != h_.picked) h_.select(keys, first.second >= 0 ? first : keys.empty() ? first : *keys.begin());
        repaint();
        return;
    }
    if (!grab_ || dragged_.empty()) return;
    if (!moved_ && e.position.getDistanceFrom(from_) < 4) return;
    if (!axis_) axis_ = std::abs(e.position.x - from_.x) >= std::abs(e.position.y - from_.y) ? 'k' : 'v';
    moved_ = true;
    const float w = float(getWidth());
    int dk = h_.axis.key_at(e.position.x, w) - h_.axis.key_at(from_.x, w), dv = vel_at(e.position.y) - vel_at(from_.y);
    now_ = before_;
    if (grab_ == 'm' && axis_ == 'k') { dk = edtools::clamp_shift(before_, dk); for (auto& r : now_) { r.kl += dk; r.kh += dk; r.orig = std::clamp(r.orig + dk, 0, 127); } }
    if (grab_ == 'm' && axis_ == 'v') { dv = edtools::clamp_vel_shift(before_, dv); for (auto& r : now_) { r.vl += dv; r.vh += dv; } }
    for (auto& r : now_) {
        if (grab_ == 'l') r.kl = std::clamp(r.kl + dk, 0, r.kh);
        if (grab_ == 'r') r.kh = std::clamp(r.kh + dk, r.kl, 127);
        if (grab_ == 't') r.vh = std::clamp(r.vh + dv, r.vl, 127);
        if (grab_ == 'b') r.vl = std::clamp(r.vl + dv, 0, r.vh);
        if (grab_ == 'o') r.orig = std::clamp(r.orig + dk, 0, 127);
    }
    h_.hint(juce::String(zs_[size_t(down_)].sample) + ": " + keys_text(range(down_)));
    repaint();
}

void MapView::mouseUp(const juce::MouseEvent& e)
{
    const char g = grab_;
    grab_ = 0;
    lasso_ = {};
    if (g && g != 'L' && moved_) {
        std::vector<std::pair<EditorModel::Zone, Range>> to;
        for (size_t i = 0; i < dragged_.size(); i++) to.push_back({zs_[size_t(dragged_[i])], now_[i]});
        moved_ = false;
        dragged_.clear();
        h_.set_ranges(to, g == 'o' ? "Move the root" : g == 'm' ? "Move zones" : "Resize zones");
    } else if (g == 'm' && was_picked_ && down_ >= 0 && e.getNumberOfClicks() == 1 && !e.mods.isShiftDown() && !e.mods.isCommandDown()) {
        // a click on what is selected: the next zone under it
        const auto u = under(e.position);
        if (h_.picked.size() > 1 || u.size() < 2) h_.select({key_of(zs_[size_t(down_)])}, key_of(zs_[size_t(down_)]));
        else {
            std::vector<int> v = u;
            std::sort(v.begin(), v.end());
            const auto it = std::upper_bound(v.begin(), v.end(), down_);
            const auto& z = zs_[size_t(it == v.end() ? v[0] : *it)];
            h_.select({key_of(z)}, key_of(z));
        }
    }
    moved_ = false;
    dragged_.clear();
    down_ = -1;
    refresh();
}

void MapView::mouseDoubleClick(const juce::MouseEvent& e) { if (!under(e.position).empty()) h_.audition(h_.axis.key_at(e.position.x, float(getWidth()))); }

void MapView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    auto& ax = h_.axis;
    if (e.mods.isCommandDown() || e.mods.isAltDown()) ax.zoom(std::exp(-w.deltaY * 1.5f), ax.key(e.position.x, float(getWidth())));
    else ax.set(ax.lo - (std::abs(w.deltaX) > std::abs(w.deltaY) ? w.deltaX : w.deltaY) * ax.n * 0.6f, ax.n);
    h_.axis_changed();
}
void MapView::mouseMagnify(const juce::MouseEvent& e, float f)
{
    h_.axis.zoom(1 / std::max(0.2f, f), h_.axis.key(e.position.x, float(getWidth())));
    h_.axis_changed();
}

void MapView::itemDropped(const SourceDetails& d)
{
    drop_ = false;
    repaint();
    const juce::String s = d.description.toString().fromFirstOccurrenceOf("a5k:", false, false);
    juce::StringArray names;
    names.addLines(s.fromFirstOccurrenceOf(":", false, false));
    names.removeEmptyStrings();
    h_.add_objects(s.upToFirstOccurrenceOf(":", false, false).getIntValue(), names);
}
bool MapView::audio_file(const juce::String& f) { return juce::File(f).hasFileExtension("wav;wave;aif;aiff;aifc"); }
bool MapView::isInterestedInFileDrag(const juce::StringArray& files) { for (auto& f : files) if (audio_file(f)) return true; return false; }
void MapView::fileDragMove(const juce::StringArray&, int x, int) { drop_key_ = h_.axis.key_at(float(x), float(getWidth())); h_.hint("Root key " + ed::note_name(drop_key_)); repaint(); }
void MapView::filesDropped(const juce::StringArray& files, int x, int)
{
    drop_ = false;
    drop_key_ = -1;
    repaint();
    h_.import(files, h_.axis.key_at(float(x), float(getWidth())));
}

// ==================================================================================================== the keyboard
juce::Rectangle<float> KeysView::key_rect(int k) const
{
    // the columns of the map; a white key also has the halves of the black ones beside it, below them
    const float w = float(getWidth());
    float a = h_.axis.x(float(k), w), b = h_.axis.x(float(k + 1), w);
    if (!black(k)) {
        if (k > 0 && black(k - 1)) a = h_.axis.x(float(k) - 0.5f, w);
        if (k < 127 && black(k + 1)) b = h_.axis.x(float(k) + 1.5f, w);
    }
    return {a, 0, b - a, black(k) ? float(getHeight()) * 0.6f : float(getHeight())};
}
int KeysView::key_at(juce::Point<float> p) const
{
    const int k = h_.axis.key_at(p.x, float(getWidth()));
    if (!black(k) || p.y <= float(getHeight()) * 0.6f) return k;
    return key_rect(k - 1).contains(p) ? k - 1 : k + 1;
}
void KeysView::paint(juce::Graphics& g)
{
    g.fillAll(th::KEY_GROUND);
    std::optional<EditorModel::Zone> sel;
    {
        std::lock_guard<std::recursive_mutex> l(h_.model.m);
        for (const auto& z : h_.model.zones(h_.model.prog)) if (key_of(z) == ZoneKey{h_.model.sel.sample, h_.model.sel.idx}) sel = z;
    }
    g.saveState();
    g.reduceClipRegion(int(KeyAxis::GUT), 0, getWidth(), getHeight());
    for (int pass = 0; pass < 2; pass++)
        for (int k = std::max(0, int(h_.axis.lo) - 1); k <= std::min(127, int(h_.axis.lo + h_.axis.n) + 1); k++) {
            if (black(k) != (pass == 1)) continue;
            const auto r = key_rect(k);
            const bool on = h_.proc.note_held(k), in = sel && k >= sel->k0 && k <= sel->k1;
            const juce::Colour base = black(k) ? th::KEY_BLACK : th::KEY_WHITE, tint = sel && !sel->bank.empty() ? th::BANK : th::MAP_SAMPLE;
            g.setColour(on ? tint : in ? base.interpolatedWith(tint, th::KEY_TINT) : base);
            g.fillRect(r.withTrimmedRight(1));
            if (sel && k == sel->orig) { g.setColour(th::WARN); g.fillEllipse(r.getCentreX() - 3, r.getBottom() - 10, 6, 6); }
        }
    for (int k = 0; k < 128; k += 12)                  // (after the keys: a name may reach over the next one)
        {
            const auto r = key_rect(k);
            if (r.getWidth() > 9 && r.getRight() > KeyAxis::GUT) {
                // the name in a white box, so the lines between the keys do not run through it.  Box and name are placed by the letters'
                // own outlines: a font's line height puts them off centre, by a different amount in each font
                juce::GlyphArrangement glyphs;
                glyphs.addLineOfText(th::ui(9.5f), ed::note_name(k), 0, 0);
                juce::Path name;
                glyphs.createPath(name);
                const auto ink = name.getBounds();
                const float bw = std::ceil(ink.getWidth()) + 4, bh = std::ceil(ink.getHeight()) + 4;
                const float mid = r.getHeight() - (sel && k == sel->orig ? 18.0f : 8.0f);
                const juce::Rectangle<float> t(std::max(KeyAxis::GUT + 1, std::round(r.getCentreX() - bw / 2)), std::round(mid - bh / 2), bw, bh);
                g.setColour(th::KEY_WHITE.withAlpha(0.8f));
                g.fillRect(t);
                g.setColour(th::KEY_NAME);
                g.fillPath(name, juce::AffineTransform::translation(t.getCentreX() - ink.getCentreX(), t.getCentreY() - ink.getCentreY()));
            }
        }
    g.restoreState();
    g.setColour(th::WHEEL_GUTTER);
    g.fillRect(0.0f, 0.0f, KeyAxis::GUT, float(getHeight()));
    const bool round = th::style().filled_panels;
    for (int i = 0; i < 2; i++) {
        const auto r = wheel(i);
        g.setColour(th::WHEEL);                         // the wheel's slot, darker than what is around it
        g.fillRoundedRectangle(r, round ? 3.0f : 0.0f);
        g.setColour(i == wheel_ ? th::TEXT : th::DIM);
        g.fillRoundedRectangle(r.getX() + 2, r.getBottom() - 9 - value_[i] * (r.getHeight() - 14), r.getWidth() - 4, 5, round ? 2.0f : 0.0f);
    }
}
void KeysView::turn(float y)
{
    const auto r = wheel(wheel_);
    float& v = value_[wheel_];
    v = std::clamp((r.getBottom() - y) / r.getHeight(), 0.0f, 1.0f);
    if (wheel_ == 0) { const int b = std::clamp(int(v * 16384), 0, 16383); h_.proc.ed_send({0xE0, uint8_t(b & 127), uint8_t(b >> 7)}); }
    else h_.proc.ed_send({0xB0, 1, uint8_t(std::lround(v * 127))});
    repaint();
}
void KeysView::let_go()
{
    if (held_ >= 0) h_.play(held_, false, 0);
    held_ = -1;
}
void KeysView::mouseDown(const juce::MouseEvent& e)
{
    for (int i = 0; i < 2; i++) if (wheel(i).expanded(2).contains(e.position)) { wheel_ = i; turn(e.position.y); return; }
    if (e.position.x < KeyAxis::GUT) return;
    held_ = key_at(e.position);
    h_.play(held_, true, velocity(e.position));
    h_.hint(ed::note_name(held_) + ", velocity " + juce::String(velocity(e.position)));
    repaint();
}
void KeysView::mouseDrag(const juce::MouseEvent& e)
{
    if (wheel_ >= 0) { turn(e.position.y); return; }
    if (held_ < 0 || e.position.x < KeyAxis::GUT) return;
    if (const int k = key_at(e.position); k != held_) { let_go(); held_ = k; h_.play(k, true, velocity(e.position)); repaint(); }
}
void KeysView::mouseUp(const juce::MouseEvent&)
{
    if (wheel_ == 0) turn(wheel(0).getCentreY());      // (the bender springs back)
    wheel_ = -1;
    let_go();
    repaint();
}
void KeysView::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    h_.axis.set(h_.axis.lo - (std::abs(w.deltaX) > std::abs(w.deltaY) ? w.deltaX : w.deltaY) * h_.axis.n * 0.6f, h_.axis.n);
    h_.axis_changed();
}

// ==================================================================================================== the zones as a list
namespace {
struct Column { const char* title; const char* param; bool easy; int w; };
// (the levels and tunings are the sample's own; the offsets are this program's)
const Column COLUMNS[] = {{"Root", "Root key", false, 56}, {"Low", "Key low", false, 56}, {"High", "Key high", false, 56}, {"Vel lo", "Velocity low", false, 56},
    {"Vel hi", "Velocity high", false, 56}, {"Level", "Level", false, 56}, {"Pan", "Pan", false, 56}, {"Coarse", "Coarse tune", false, 60}, {"Fine", "Fine tune", false, 56},
    {"Level +/-", "Level offset", true, 72}, {"Pan +/-", "Pan offset", true, 64}, {"Channel", "MIDI channel", true, 72}};
constexpr int NAME_W = 220, ROW_H = 26, HEAD_H = 24;
}  // namespace

struct ZoneTable::Rows : juce::Component {
    ZoneTable& t;
    std::vector<ZoneKey> built;
    std::vector<std::unique_ptr<Number>> cells;
    explicit Rows(ZoneTable& tt) : t(tt) {}
    void build()
    {
        std::vector<ZoneKey> now;
        for (const auto& z : t.zs_) now.push_back(key_of(z));
        if (now == built) { for (auto& c : cells) c->refresh(); repaint(); return; }
        built = now;
        cells.clear();
        int x_end = NAME_W;
        for (size_t i = 0; i < t.zs_.size(); i++) {
            int x = NAME_W;
            for (const auto& c : COLUMNS) {
                if (const P p = c.easy ? t.h_.easy_param(c.param, t.zs_[i]) : t.h_.sample_param(c.param, t.zs_[i])) {
                    cells.push_back(std::make_unique<Number>(p, false));
                    cells.back()->setBounds(x, int(i) * ROW_H + 1, c.w - 2, ROW_H - 2);
                    addAndMakeVisible(*cells.back());
                }
                x += c.w;
            }
            x_end = x;
        }
        setSize(std::max(x_end, t.vp_.getMaximumVisibleWidth()), int(t.zs_.size()) * ROW_H);
        repaint();
    }
    void paint(juce::Graphics& g) override
    {
        for (int i = 0; i < int(t.zs_.size()); i++) {
            const auto& z = t.zs_[size_t(i)];
            const juce::Rectangle<int> r(0, i * ROW_H, getWidth(), ROW_H);
            if (t.h_.picked.count(key_of(z))) { g.setColour(th::SAMPLE.withAlpha(0.22f)); g.fillRect(r); }
            else if (i % 2) { g.setColour(th::BAR.withAlpha(0.7f)); g.fillRect(r); }
            g.setColour(z.bank.empty() ? th::SAMPLE : th::BANK);
            g.fillRect(8, r.getY() + 9, 8, 8);
            g.setColour(th::TEXT);
            g.setFont(th::ui(13));
            g.drawText(z.sample, 24, r.getY(), NAME_W - 28, ROW_H, juce::Justification::centredLeft, true);
        }
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        const int i = e.y / ROW_H;
        if (i < 0 || i >= int(t.zs_.size())) return;
        const ZoneKey k = key_of(t.zs_[size_t(i)]);
        std::set<ZoneKey> keys;
        if (e.mods.isCommandDown() || e.mods.isShiftDown() || (e.mods.isPopupMenu() && t.h_.picked.count(k))) keys = t.h_.picked;
        if (e.mods.isCommandDown() && keys.count(k) && !e.mods.isPopupMenu()) keys.erase(k); else keys.insert(k);
        t.h_.select(keys, keys.count(k) ? k : keys.empty() ? ZoneKey{"", -1} : *keys.begin());
        if (e.mods.isPopupMenu()) t.h_.zone_menu(t.zs_[size_t(i)].orig);
    }
};

ZoneTable::ZoneTable(EditorHost& h) : h_(h), body_(std::make_unique<Rows>(*this))
{
    vp_.setViewedComponent(body_.get(), false);
    vp_.setScrollBarThickness(9);
    addAndMakeVisible(vp_);
}
ZoneTable::~ZoneTable() { vp_.setViewedComponent(nullptr, false); }
void ZoneTable::refresh() { zs_ = h_.model.zones(h_.model.prog); body_->build(); repaint(); }
void ZoneTable::resized() { vp_.setBounds(getLocalBounds().withTrimmedTop(HEAD_H)); body_->setSize(std::max(body_->getWidth(), vp_.getMaximumVisibleWidth()), body_->getHeight()); }
void ZoneTable::paint(juce::Graphics& g)
{
    g.fillAll(th::BG);
    g.setColour(th::PANEL);
    g.fillRect(0, 0, getWidth(), HEAD_H);
    g.setFont(th::ui(11.5f));
    g.setColour(th::DIM);
    g.drawText("Zone", 24, 0, 100, HEAD_H, juce::Justification::centredLeft);
    int x = NAME_W - vp_.getViewPositionX();
    for (const auto& c : COLUMNS) { if (x > 60) g.drawText(c.title, x + 6, 0, c.w - 6, HEAD_H, juce::Justification::centredLeft); x += c.w; }
    if (zs_.empty()) { g.setFont(th::ui(14)); g.drawText("No zones in this program.", getLocalBounds(), juce::Justification::centred); }
}

// ==================================================================================================== the waveform
namespace {
std::vector<std::pair<int8_t, int8_t>> peaks_of(const std::vector<int16_t>& w)
{
    std::vector<std::pair<int8_t, int8_t>> p((w.size() + 255) / 256);
    for (size_t i = 0; i < p.size(); i++) {
        int lo = 32767, hi = -32768;
        for (size_t k = i * 256; k < std::min(w.size(), (i + 1) * 256); k++) { lo = std::min(lo, int(w[k])); hi = std::max(hi, int(w[k])); }
        p[i] = {int8_t(lo >> 8), int8_t(hi >> 8)};
    }
    return p;
}
}  // namespace

WaveView::WaveView(EditorHost& h) : h_(h)
{
    setTitle("Waveform");
    snap_.setClickingTogglesState(true);
    snap_.setToggleState(true, juce::dontSendNotification);
    snap_.getProperties().set("tab", true);
    snap_.getProperties().set("on", true);
    snap_.onClick = [this] { snap_.getProperties().set("on", snap_.getToggleState()); snap_.repaint(); };
    all_.onClick = [this] { view(0, total()); };
    loop_.onClick = [this] { if (ls_ && le_) { const double a = ls_->value(), b = le_->value(), m = std::max(64.0, (b - a) * 0.08); view(a - m, b - a + 2 * m); } };
    play_.onClick = [this] { if (z_) h_.audition(z_->orig); };
    for (auto* b : {&all_, &loop_, &snap_, &play_}) addAndMakeVisible(b);
}

juce::Rectangle<float> WaveView::join_area() const
{
    auto r = getLocalBounds().toFloat().withTrimmedTop(float(BAR));
    return loops() && r.getWidth() > 640 ? r.removeFromRight(float(JOIN)).withTrimmedLeft(8) : juce::Rectangle<float>();
}
juce::Rectangle<float> WaveView::over_area() const
{
    auto r = getLocalBounds().toFloat().withTrimmedTop(float(BAR)).withTrimmedRight(join_area().isEmpty() ? 0.0f : float(JOIN));
    return r.removeFromBottom(float(OVER)).withTrimmedTop(4);
}
juce::Rectangle<float> WaveView::wave_area() const
{
    return getLocalBounds().toFloat().withTrimmedTop(float(BAR)).withTrimmedBottom(float(OVER)).withTrimmedRight(join_area().isEmpty() ? 0.0f : float(JOIN));
}
bool WaveView::loops() const { const int m = mode_ ? mode_->value() : 0; return m == 1 || m == 2; }

void WaveView::view(double lo, double n)
{
    const double t = std::max(1, total());
    n_ = std::clamp(n, std::min(t, 32.0), t);
    lo_ = std::clamp(lo, 0.0, t - n_);
    repaint();
}

void WaveView::refresh()
{
    std::lock_guard<std::recursive_mutex> l(h_.model.m);
    std::optional<EditorModel::Zone> z;
    for (const auto& q : h_.model.zones(h_.model.prog)) if (key_of(q) == ZoneKey{h_.model.sel.sample, h_.model.sel.idx}) z = q;
    const bool other = z.has_value() != z_.has_value() || (z && z->sample != z_->sample);
    z_ = z;
    EditorModel::Wave wl, wr;
    if (z) {
        start_ = h_.sample_param("Start", *z);
        end_ = h_.sample_param("End", *z);
        ls_ = h_.sample_param("Loop start", *z);
        le_ = h_.sample_param("Loop end", *z);
        mode_ = h_.sample_param("Loop mode", *z);
        const auto it = h_.model.samples.find(z->sample);
        if (it != h_.model.samples.end()) {
            wl = h_.model.wave(it->second.wave);
            if (!it->second.wave_r.empty()) wr = h_.model.wave(it->second.wave_r);
        }
        if (!wl && isVisible() && !h_.model.wave_failed(z->sample)) h_.model.load_wave(z->sample);
    } else start_ = end_ = ls_ = le_ = mode_ = nullptr;
    if (wl != l_ || wr != r_ || other) {
        const bool fresh = wl != l_;
        l_ = wl;
        r_ = wr;
        pl_ = l_ ? peaks_of(*l_) : decltype(pl_)();
        pr_ = r_ ? peaks_of(*r_) : decltype(pr_)();
        if (fresh || other) view(0, total());
    }
    for (auto* b : {&all_, &loop_, &snap_}) b->setEnabled(l_ != nullptr);
    loop_.setEnabled(l_ != nullptr && loops());
    play_.setEnabled(z_.has_value());
    repaint();
}

void WaveView::resized()
{
    auto r = getLocalBounds().removeFromTop(BAR).reduced(0, 4);
    snap_.setBounds(r.removeFromRight(104));
    r.removeFromRight(6);
    loop_.setBounds(r.removeFromRight(86));
    r.removeFromRight(6);
    all_.setBounds(r.removeFromRight(80));
    r.removeFromRight(6);
    play_.setBounds(r.removeFromRight(60));
}

void WaveView::draw_wave(juce::Graphics& g, juce::Rectangle<float> r, const std::vector<int16_t>& w, const std::vector<std::pair<int8_t, int8_t>>& pk, double lo, double n) const
{
    const float mid = r.getCentreY(), amp = r.getHeight() * 0.48f / 32768.0f;
    const double per = n / r.getWidth();
    if (per < 2) {                                     // the words themselves
        juce::Path p;
        bool first = true;
        for (int i = std::max(0, int(lo) - 1); i < std::min(int(w.size()), int(lo + n) + 2); i++) {
            const float px = r.getX() + float((i - lo) / n) * r.getWidth(), py = mid - float(w[size_t(i)]) * amp;
            if (first) p.startNewSubPath(px, py); else p.lineTo(px, py);
            first = false;
        }
        g.strokePath(p, juce::PathStrokeType(1.4f));
        return;
    }
    for (int i = 0; i < int(r.getWidth()); i++) {
        const size_t a = size_t(std::max(0.0, lo + i * per)), b = std::min(w.size(), size_t(lo + (i + 1) * per) + 1);
        int mn = 32767, mx = -32768;
        if (per >= 512) for (size_t k = a / 256; k <= (b - 1) / 256 && k < pk.size(); k++) { mn = std::min(mn, pk[k].first * 256); mx = std::max(mx, pk[k].second * 256 + 255); }
        else for (size_t k = a; k < b; k++) { mn = std::min(mn, int(w[k])); mx = std::max(mx, int(w[k])); }
        if (mx < mn) continue;
        const float y0 = mid - float(mx) * amp, y1 = mid - float(mn) * amp;
        g.fillRect(r.getX() + float(i), y0, 1.0f, std::max(1.0f, y1 - y0));
    }
}

void WaveView::paint(juce::Graphics& g)
{
    g.fillAll(th::MAP);
    g.setColour(th::PANEL);
    g.fillRect(0, 0, getWidth(), BAR);
    g.setFont(th::ui(13, true));
    g.setColour(th::TEXT);
    const auto a = wave_area();
    const juce::String wait = !z_ ? juce::String("Select a zone to see its waveform.")
        : !l_ ? (h_.model.wave_failed(z_->sample) ? juce::String("The waveform could not be read. Select the zone again to retry.") : juce::String::fromUTF8("Reading the waveform…")) : juce::String();
    if (z_) {
        g.drawText(juce::String(z_->sample), 10, 0, 200, BAR, juce::Justification::centredLeft, true);
        g.setColour(th::DIM);
        g.setFont(th::ui(12));
        if (l_) {
            const P rate = h_.sample_param("Sampling rate", *z_);
            const int hz = std::max(1, rate ? rate->value(44100) : 44100);
            g.drawText(juce::String(total()) + " words, " + juce::String(double(total()) / hz, 2) + " s at " + juce::String(hz) + " Hz" + (r_ ? ", stereo" : ", mono"), 214, 0,
                       std::max(0, play_.getX() - 224), BAR, juce::Justification::centredLeft, true);
        }
    }
    if (wait.isNotEmpty()) { g.setColour(th::DIM); g.setFont(th::ui(14)); g.drawText(wait, a, juce::Justification::centred); return; }
    const bool lp = loops();
    const float xs = x(start_->value()), xe = x(end_->value()), l0 = x(ls_->value()), l1 = x(le_->value());
    g.saveState();
    g.reduceClipRegion(a.toNearestInt());
    if (lp) { g.setColour(th::AMP.withAlpha(0.13f)); g.fillRect(juce::Rectangle<float>(l0, a.getY(), l1 - l0, a.getHeight())); }
    g.setColour(th::WAVE);
    if (r_) {
        g.setColour(th::LINE);
        g.drawHorizontalLine(int(a.getCentreY()), a.getX(), a.getRight());
        g.setColour(th::WAVE);
        draw_wave(g, a.withHeight(a.getHeight() / 2), *l_, pl_, lo_, n_);
        draw_wave(g, a.withTrimmedTop(a.getHeight() / 2), *r_, pr_, lo_, n_);
    } else draw_wave(g, a, *l_, pl_, lo_, n_);
    g.setColour(th::BG.withAlpha(0.65f));              // what does not play
    g.fillRect(juce::Rectangle<float>(a.getX(), a.getY(), std::max(0.0f, xs - a.getX()), a.getHeight()));
    g.fillRect(juce::Rectangle<float>(xe, a.getY(), std::max(0.0f, a.getRight() - xe), a.getHeight()));
    const auto flag = [&](float px, const char* t, juce::Colour c, bool top, bool right) {
        g.setColour(c);
        g.fillRect(px - 0.75f, a.getY(), 1.5f, a.getHeight());
        const juce::Rectangle<float> r(right ? px : px - 42, top ? a.getY() : a.getBottom() - 16, 42, 16);
        g.fillRect(r);
        g.setColour(th::BG);
        g.setFont(th::ui(10.5f, true));
        g.drawText(t, r, juce::Justification::centred, false);
    };
    flag(xs, "START", th::TEXT, true, true);
    flag(xe, "END", th::TEXT, true, false);
    if (lp) { flag(l0, "LOOP", th::AMP, false, true); flag(l1, "LOOP", th::AMP, false, false); }
    g.restoreState();
    const auto o = over_area();
    g.setColour(th::PANEL);
    g.fillRect(o);
    g.setColour(th::FAINT);
    draw_wave(g, o, *l_, pl_, 0, total());
    g.setColour(th::TEXT.withAlpha(0.16f));
    g.fillRect(o.getX() + float(lo_ / total()) * o.getWidth(), o.getY(), std::max(3.0f, float(n_ / total()) * o.getWidth()), o.getHeight());
    if (const auto j = join_area(); !j.isEmpty()) {     // the end of the loop and what follows it: its start
        constexpr int H = 120;
        g.setColour(th::PANEL);
        g.fillRect(j);
        g.setColour(th::DIM);
        g.setFont(th::ui(11));
        g.drawText("Loop end | loop start", j.withHeight(18), juce::Justification::centred, false);
        const int e = std::min(le_->value(), total()), s = ls_->value();
        const auto q = j.withTrimmedTop(18).reduced(4);
        juce::Path p;
        bool first = true;
        for (int i = -H; i < H; i++) {
            const int k = i < 0 ? e + i : s + i;
            if (k < 0 || k >= total()) continue;
            const float px = q.getX() + float(i + H) / float(2 * H) * q.getWidth(), py = q.getCentreY() - float((*l_)[size_t(k)]) / 32768.0f * q.getHeight() * 0.48f;
            if (first) p.startNewSubPath(px, py); else p.lineTo(px, py);
            first = false;
        }
        g.setColour(th::LINE);
        g.drawVerticalLine(int(q.getCentreX()), q.getY(), q.getBottom());
        g.setColour(th::AMP);
        g.strokePath(p, juce::PathStrokeType(1.4f));
    }
}

char WaveView::marker(juce::Point<float> p) const
{
    if (!l_ || !start_) return 0;
    const auto a = wave_area();
    if (!a.contains(p)) return 0;
    // the flags first (they reach to one side), then the lines; the loop's in the lower half, the start and end in the upper
    const bool low = p.y > a.getCentreY();
    const float xs = x(start_->value()), xe = x(end_->value());
    if (loops() && low) {
        const float l0 = x(ls_->value()), l1 = x(le_->value());
        if (p.y > a.getBottom() - 16) { if (p.x >= l0 && p.x <= l0 + 42) return 'l'; if (p.x <= l1 && p.x >= l1 - 42) return 'e'; }
        if (std::abs(p.x - l1) <= 5) return 'e';
        if (std::abs(p.x - l0) <= 5) return 'l';
    }
    if (p.y < a.getY() + 16) { if (p.x >= xs && p.x <= xs + 42) return 'S'; if (p.x <= xe && p.x >= xe - 42) return 'E'; }
    if (std::abs(p.x - xs) <= 5) return 'S';
    if (std::abs(p.x - xe) <= 5) return 'E';
    return 0;
}

// The sampler ignores a place outside its range, so every marker stays between its neighbours.
void WaveView::put(char which, int word)
{
    const bool lp = loops();
    if (snap_.getToggleState() && word > 0 && word < total()) {
        const int range = std::clamp(int(n_ / wave_area().getWidth() * 8), 16, 2048);
        for (int d = 0; d <= range; d++) {
            const auto zero = [&](int i) { return i > 0 && i < total() && (*l_)[size_t(i - 1)] < 0 && (*l_)[size_t(i)] >= 0; };
            if (zero(word - d)) { word -= d; break; }
            if (zero(word + d)) { word += d; break; }
        }
    }
    const int s = start_->value(), e = end_->value(), l0 = ls_->value(), l1 = le_->value();
    if (which == 'S') start_->put(std::clamp(word, 0, std::max(0, (lp ? std::min(e, l0) : e - 1))));
    if (which == 'E') end_->put(std::clamp(word, std::min(total(), lp ? std::max(s, l1) : s + 1), total()));
    if (which == 'l') ls_->put(std::clamp(word, s, std::max(s, l1 - 1)));
    if (which == 'e') le_->put(std::clamp(word, std::min(l0 + 1, e), std::min(e, total())));
}

void WaveView::mouseMove(const juce::MouseEvent& e)
{
    const char m = marker(e.position);
    setMouseCursor(m ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    if (l_ && wave_area().contains(e.position)) h_.hint("Word " + juce::String(int(at(e.position.x))) + ". Scroll to move, cmd / ctrl-scroll or pinch to zoom.");
}
void WaveView::mouseDown(const juce::MouseEvent& e)
{
    if (!l_) { if (z_ && h_.model.wave_failed(z_->sample)) h_.model.load_wave(z_->sample); return; }
    grab_ = over_area().contains(e.position) ? 'o' : marker(e.position);
    mouseDrag(e);
}
void WaveView::mouseDrag(const juce::MouseEvent& e)
{
    if (!l_ || !grab_) return;
    if (grab_ == 'o') { const auto o = over_area(); view((e.position.x - o.getX()) / o.getWidth() * total() - n_ / 2, n_); return; }
    if (e.getDistanceFromDragStart() < 2) return;
    put(grab_, int(std::lround(at(e.position.x))));
    const P p = grab_ == 'S' ? start_ : grab_ == 'E' ? end_ : grab_ == 'l' ? ls_ : le_;
    h_.hint(p->label + ": word " + juce::String(p->value()));
}
void WaveView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (!l_) return;
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { const double c = at(e.position.x), f = std::exp(-double(w.deltaY) * 2); const double n = std::clamp(n_ * f, 32.0, double(total())); view(c - (c - lo_) * n / n_, n); }
    else view(lo_ - double(std::abs(w.deltaX) > std::abs(w.deltaY) ? w.deltaX : w.deltaY) * n_ * 0.6, n_);
}
void WaveView::mouseMagnify(const juce::MouseEvent& e, float f)
{
    if (!l_) return;
    const double c = at(e.position.x), n = std::clamp(n_ / std::max(0.2f, f), 32.0, double(total()));
    view(c - (c - lo_) * n / n_, n);
}

}  // namespace aseries
