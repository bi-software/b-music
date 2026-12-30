#include "ui/imgui/screens/lyrics/TaskbarCue.h"
#include "ui/imgui/screens/lyrics/TaskbarLayout.h"

#include <cassert>

int main() {
    TaskbarLyrics::Timeline timeline;
    std::vector<Lyrics::Line> lines{
            {0, 500, ""}, {500, 0, "first"}, {1000, 0, "second"}, {2000, 500, "third"}, {2500, 500, ""},
            {3000, 500, "source", "translation"}, {3500, 500, "new verse"}, {0, 0, "credit"}};
    lines[0].interlude = lines[4].interlude = true;
    lines.back().credit = true;
    assert(!timeline.at(1, 0, {}, 0).line);
    auto cueAt = [&](double ms) { return timeline.at(1, 1, lines, ms); };
    assert(cueAt(0).line == &lines[1] && cueAt(499).preview == &lines[2]);
    auto first = cueAt(500);
    assert(first.line == &lines[1] && first.preview == &lines[2] && first.span == 500);
    auto second = cueAt(1000);
    assert(second.line == first.preview && second.preview == &lines[3] && second.span == 1000);
    assert(cueAt(2000).line == second.preview && cueAt(2000).preview == &lines[5]);
    assert(cueAt(2500).line == &lines[3] && cueAt(2999).preview == &lines[5]);
    auto translated = cueAt(3000);
    assert(translated.line->translation == "translation" && !translated.preview);
    assert(cueAt(3500).line == &lines[6] && !cueAt(3500).preview);
    assert(cueAt(15000).line == &lines[6]);
    assert(cueAt(1200).line == &lines[2]);

    std::vector<Lyrics::Line> silent{lines[0], {1000, 200, "   "}, lines.back()};
    assert(!timeline.at(2, 1, silent, 6000).line);
    assert(timeline.at(2, 2, lines, 2700).line == &lines[3]);

#if defined(_WIN32)
    using TaskbarLayout::leftSlot;
    RECT bar = {0, 1392, 2560, 1440};
    RECT widgets = {6, 1392, 158, 1440};
    RECT apps = {1104, 1392, 1457, 1440};
    RECT tray = {2015, 1392, 2560, 1440};
    auto left = leftSlot(bar, {tray, apps, widgets}, 96);
    assert(left.left == 166 && left.right == 526);
    assert(leftSlot(bar, {apps, tray}, 96).left == 8);
    assert(leftSlot(bar, {{0, 1392, 700, 1440}, tray}, 96).left == 708);
    assert(leftSlot(bar, {widgets, {160, 1392, 2000, 1440}, tray}, 96).right == 0);
    assert(leftSlot(bar, {}, 96).right == 0);
    auto scaled = leftSlot({-1920, 0, 0, 72}, {{-1920, 0, -1650, 72}, {-950, 0, -550, 72}}, 144);
    assert(scaled.left == -1638 && scaled.right == -1098);
#endif
}
