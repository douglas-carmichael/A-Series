// The editor's arithmetic, with nothing of JUCE or the sampler in it (tests/editor_tools_test.cpp): mapping several zones at once, the
// cut points of a sliced sample, and the undo history.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

namespace aseries::edtools {

struct Range { int kl, kh, vl, vh, orig; };

// several zones moved together: by the most every one of them can go
inline int clamp_shift(const std::vector<Range>& r, int d)
{
    for (const auto& z : r) d = std::clamp(d, -z.kl, 127 - z.kh);
    return d;
}
inline int clamp_vel_shift(const std::vector<Range>& r, int d)
{
    for (const auto& z : r) d = std::clamp(d, -z.vl, 127 - z.vh);
    return d;
}

// one key each, from "from" up, its root there
inline void chromatic(std::vector<Range>& r, int from)
{
    from = std::clamp(from, 0, std::max(0, 128 - int(r.size())));
    for (size_t i = 0; i < r.size(); i++) r[i].kl = r[i].kh = r[i].orig = std::min(127, from + int(i));
}

// each zone reaches halfway to the next root, the outer ones to the ends of the keyboard; zones on the same root share its keys
inline void fill_gaps(std::vector<Range>& r)
{
    std::vector<int> roots;
    for (const auto& z : r) roots.push_back(z.orig);
    std::sort(roots.begin(), roots.end());
    roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
    for (auto& z : r) {
        const auto it = std::lower_bound(roots.begin(), roots.end(), z.orig);
        z.kl = it == roots.begin() ? 0 : (*(it - 1) + *it) / 2 + 1;
        z.kh = it + 1 == roots.end() ? 127 : (*it + *(it + 1)) / 2;
    }
}

// velocity 0-127 shared out evenly, the first zone the softest; all on the keys of all of them
inline void velocity_layers(std::vector<Range>& r)
{
    if (r.empty()) return;
    int kl = 127, kh = 0;
    for (const auto& z : r) { kl = std::min(kl, z.kl); kh = std::max(kh, z.kh); }
    const int n = int(r.size());
    for (int i = 0; i < n; i++) { r[size_t(i)].vl = i * 128 / n; r[size_t(i)].vh = std::max(i * 128 / n, (i + 1) * 128 / n - 1); r[size_t(i)].kl = kl; r[size_t(i)].kh = kh; }
}

// the last note in a sample's name, "PIANO C#3" or "VLN_A2" (Yamaha's numbering: C3 = 60)
inline std::optional<int> note_from_name(const std::string& s)
{
    static const int semi[7] = {9, 11, 0, 2, 4, 5, 7};    // A..G
    std::optional<int> found;
    for (size_t i = 0; i < s.size(); i++) {
        const char c = char(std::toupper(uint8_t(s[i])));
        if (c < 'A' || c > 'G' || (i && std::isalnum(uint8_t(s[i - 1])))) continue;
        size_t k = i + 1;
        int n = semi[c - 'A'];
        if (k < s.size() && s[k] == '#') { n++; k++; }
        else if (k + 1 < s.size() && s[k] == 'b' && (std::isdigit(uint8_t(s[k + 1])) || s[k + 1] == '-')) { n--; k++; }
        const bool neg = k < s.size() && s[k] == '-';
        if (neg) k++;
        if (k >= s.size() || !std::isdigit(uint8_t(s[k])) || (k + 1 < s.size() && std::isalnum(uint8_t(s[k + 1])))) continue;
        const int key = (neg ? -(s[k] - '0') : s[k] - '0') * 12 + 24 + n;
        if (key >= 0 && key <= 127) found = key;
    }
    return found;
}

// Where to cut a..b into slices: "slices" equal pieces, or at its hits (0): where the level in 5 ms steps jumps to 2.5 times what it was
// over the 30 ms before, at least 60 ms after the last hit, and is not far below the loudest.  At most 64 pieces.  a and b are included.
inline std::vector<size_t> slice_points(const std::vector<int16_t>& x, size_t a, size_t b, int rate, int slices)
{
    std::vector<size_t> out;
    b = std::min(b, x.size());
    if (b <= a) return out;
    if (slices > 0) {
        slices = std::min(slices, 64);
        if ((b - a) / size_t(slices) < 64) return out;
        for (int i = 0; i <= slices; i++) out.push_back(a + (b - a) * size_t(i) / size_t(slices));
        return out;
    }
    const size_t hop = std::max<size_t>(16, size_t(rate) / 200), n = (b - a) / hop;
    std::vector<double> lv(n);
    double top = 0;
    for (size_t k = 0; k < n; k++) {
        double q = 0;
        for (size_t j = 0; j < hop; j++) { const double v = x[a + k * hop + j]; q += v * v; }
        lv[k] = std::sqrt(q / double(hop));
        top = std::max(top, lv[k]);
    }
    out.push_back(a);
    size_t last = 0;
    for (size_t k = 1; k < n && out.size() < 64; k++) {
        double before = 0;
        const size_t from = k >= 6 ? k - 6 : 0;
        for (size_t j = from; j < k; j++) before = std::max(before, lv[j]);
        if (lv[k] < top * 0.08 || lv[k] < before * 2.5 || k - last < 12) continue;
        // back to the zero crossing in front of the hit
        size_t at = a + k * hop;
        for (size_t j = 0; j < hop && at > a + 1 && x[at] != 0 && (x[at - 1] < 0) == (x[at] < 0); j++) at--;
        if (at > out.back() + 64) { out.push_back(at); last = k; }
    }
    out.push_back(b);
    return out;
}

// What can be undone.  Changes of one thing within one gesture (a knob dragged) are one step.
class History {
public:
    using Fn = std::function<void()>;
    void push(const std::string& id, const std::string& label, int64_t gesture, Fn undo, Fn redo)
    {
        done_.resize(pos_);
        if (!done_.empty() && done_.back().id == id && done_.back().gesture == gesture) { done_.back().redo = std::move(redo); return; }
        done_.push_back({id, label, gesture, std::move(undo), std::move(redo)});
        if (done_.size() > 200) done_.erase(done_.begin());
        pos_ = done_.size();
    }
    bool can_undo() const { return pos_ > 0; }
    bool can_redo() const { return pos_ < done_.size(); }
    std::string undo_label() const { return can_undo() ? done_[pos_ - 1].label : std::string(); }
    std::string redo_label() const { return can_redo() ? done_[pos_].label : std::string(); }
    void undo() { if (can_undo()) { const Fn f = done_[--pos_].undo; f(); } }
    void redo() { if (can_redo()) { const Fn f = done_[pos_++].redo; f(); } }
    void clear() { done_.clear(); pos_ = 0; }

private:
    struct Step { std::string id, label; int64_t gesture; Fn undo, redo; };
    std::vector<Step> done_;
    size_t pos_ = 0;
};

}  // namespace aseries::edtools
