// editor_tools_test: the editor's arithmetic (plugin/source/EditorTools.h): several zones mapped at once, slices, the undo history.
#include "EditorTools.h"

#include <cstdio>

using namespace aseries::edtools;

namespace {
int fails = 0;
void check(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}
}  // namespace

int main()
{
    const std::vector<Range> two{{10, 20, 0, 60, 15}, {100, 120, 40, 127, 110}};
    check(clamp_shift(two, 50) == 7 && clamp_shift(two, -50) == -10 && clamp_shift(two, 3) == 3, "zones move together, as far as every one can");
    check(clamp_vel_shift(two, 5) == 0 && clamp_vel_shift(two, -5) == 0, "a zone at the end of the velocities holds the others");

    auto r = two;
    chromatic(r, 36);
    check(r[0].kl == 36 && r[0].kh == 36 && r[0].orig == 36 && r[1].kl == 37 && r[1].orig == 37, "one key each");
    chromatic(r, 127);
    check(r[0].kl == 126 && r[1].kl == 127, "one key each stays on the keyboard");

    r = {{0, 0, 0, 127, 48}, {0, 0, 0, 127, 60}, {0, 0, 0, 63, 72}, {0, 0, 64, 127, 72}};
    fill_gaps(r);
    check(r[0].kl == 0 && r[0].kh == 54 && r[1].kl == 55 && r[1].kh == 66 && r[2].kl == 67 && r[2].kh == 127 && r[3].kl == 67 && r[3].kh == 127, "gaps filled, layers on one root kept together");

    velocity_layers(r);
    check(r[0].vl == 0 && r[0].vh == 31 && r[3].vl == 96 && r[3].vh == 127 && r[1].kl == 0 && r[1].kh == 127, "velocity layers");
    std::vector<Range> many(200, Range{0, 127, 0, 127, 60});
    velocity_layers(many);
    bool good = true;
    for (const auto& z : many) good = good && z.vl <= z.vh && z.vl >= 0 && z.vh <= 127;
    check(good, "more layers than velocities: still whole ranges");

    check(note_from_name("PIANO C3") == 60 && note_from_name("VLN_A#2") == 58 && note_from_name("Bass Eb1") == 39 && note_from_name("PAD C-2") == 0, "the note in a name (C3 = 60)");
    check(!note_from_name("SNARE") && !note_from_name("ABC123") && !note_from_name("D50 PAD"), "no note in a name");

    std::vector<int16_t> x(44100, 0);
    for (int h : {4410, 15000, 30000}) for (int i = 0; i < 4000; i++) x[size_t(h + i)] = int16_t((i % 100 < 50 ? 20000 : -20000) * (4000 - i) / 4000);
    const auto p = slice_points(x, 0, x.size(), 44100, 0);
    check(p.size() == 5 && p.front() == 0 && p.back() == 44100 && std::abs(int(p[1]) - 4410) < 250 && std::abs(int(p[2]) - 15000) < 250 && std::abs(int(p[3]) - 30000) < 250, "cut at the hits");
    const auto q = slice_points(x, 100, 1700, 44100, 4);
    check(q == std::vector<size_t>{100, 500, 900, 1300, 1700}, "equal slices");
    check(slice_points(x, 0, 100, 44100, 64).empty() && slice_points(x, 5, 5, 44100, 0).empty(), "too short to slice");

    History h;
    int v = 0;
    const auto set = [&](const char* id, int to, int gesture) { const int was = v; v = to; h.push(id, id, gesture, [&v, was] { v = was; }, [&v, to] { v = to; }); };
    set("a", 1, 1); set("a", 2, 1); set("a", 3, 1); set("a", 7, 2);
    h.undo();
    check(v == 3, "a drag is one step, a second drag another");
    h.undo();
    check(v == 0 && !h.can_undo(), "undone to the start");
    h.redo();
    check(v == 3 && h.can_redo(), "redone");
    set("b", 9, 3);
    check(!h.can_redo(), "a new change drops what was undone");
    for (int i = 0; i < 300; i++) set("c", i, 10 + i);
    int n = 0;
    while (h.can_undo()) { h.undo(); n++; }
    check(n == 200, "200 steps kept");

    if (fails) { std::fprintf(stderr, "editor_tools: %d FAILED\n", fails); return 1; }
    std::printf("editor_tools: ok\n");
    return 0;
}
