#include "ui/imgui/screens/settings/FontPicker.h"
#include "app/system/Notices.h"
#include "ui/imgui/panel/FontCatalog.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiCommon.h"
#include "ui/imgui/panel/UiCursor.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiInput.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiSound.h"
#include "ui/imgui/panel/UiState.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/lyrics/LyricFonts.h"
#include "ui/imgui/screens/shell/Dialog.h"
#include "ui/imgui/screens/shell/FileDialog.h"
#include "ui/imgui/screens/shell/Page.h"
#include "ui/imgui/screens/theme/ThemeFonts.h"
#include "ui/imgui/widget/InputWidget.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace FontPicker {

    namespace {
        constexpr const char* DIALOG = "fontPicker";
        constexpr const char* FIND = "fontPicker#find";
        constexpr float WIDTH = 480.0f;
        constexpr float ROW = 30.0f;
        constexpr float LIST_H = ROW * 8.0f;
        constexpr float STYLE_W = 160.0f;
        constexpr float GUTTER = 12.0f;
        constexpr float RAIL = 8.0f;
        constexpr float PREVIEW_H = 68.0f;
        constexpr float PREVIEW_SIZE = 24.0f;
        constexpr float HEIGHT = Dialog::HEADER + Dialog::FIELD_H + Dialog::SPACE + LIST_H + Dialog::SPACE + PREVIEW_H +
                Dialog::GAP + Dialog::FOOTER;
        constexpr int FIND_LIMIT = 40;
        constexpr int SCROLL_HEFT = 600;
        constexpr int MOTION_HEFT = 500;
        constexpr int UI_HEFT = 400;
        const char* const SAMPLE = "晚风吹过旧街角 Lyrics 0123";

        struct Lane {
            float target = 0.0f;
            float shown = 0.0f;
        };

        int slot = 0;
        bool uiMode = false;
        LyricFonts::Choice picked;
        std::string removeFile;
        std::string removeName;
        std::vector<int> shown;
        std::string builtQuery;
        bool built = false;
        bool reveal = false;
        unsigned int session = 0;
        Lane familyLane;
        Lane styleLane;

        using Clock = std::chrono::steady_clock;
        constexpr auto SLIDE_IN = std::chrono::milliseconds(300);
        constexpr auto COUNTDOWN = std::chrono::milliseconds(3000);
        constexpr auto SLIDE_OUT = std::chrono::milliseconds(230);

        struct LyricPrompt {
            int source = -1;
            Clock::time_point start;
            Clock::time_point leave;
            float remaining = 1.0f;
        } prompt;

        void applyLyricFont() {
            auto previous = LyricFonts::current(slot);
            if (previous.file == picked.file && previous.face == picked.face && previous.weight == picked.weight) {
                return;
            }
            LyricFonts::set(slot, picked);
            if (picked.file.empty() || slot == UiFont::LYRIC_TASKBAR) {
                return;
            }
            auto now = Clock::now();
            prompt = {slot, now, now + SLIDE_IN + COUNTDOWN};
            UiState::keepAnimating();
        }

        std::string lowered(const std::string& text) {
            std::string out = text;
            for (char& c : out) {
                if (c >= 'A' && c <= 'Z') {
                    c = (char) (c - 'A' + 'a');
                }
            }
            return out;
        }

        bool sameFace(int saved, int listed) {
            return saved == listed || ((saved >> 16) == 0 && (saved & 0xFFFF) == (listed & 0xFFFF));
        }

        bool holds(const FontCatalog::Family& family) {
            if (picked.file.empty()) {
                return false;
            }
            if (!family.imported && picked.name == family.name) {
                return true;
            }
            return std::any_of(family.styles.begin(), family.styles.end(), [](const FontCatalog::Style& style) {
                return style.file == picked.file && sameFace(picked.face, style.face);
            });
        }

        void preview() {
            UiFont::LyricFont font;
            font.file = picked.file;
            font.face = picked.face;
            font.weight = picked.weight;
            UiFont::requestLyricFont(UiFont::LYRIC_PREVIEW, font);
            ThemeFonts::suspendUserFont(uiMode && picked.file.empty());
        }

        void rebuild(const std::string& query) {
            const std::vector<FontCatalog::Family>& families = FontCatalog::families();
            std::string needle = lowered(query);
            shown.clear();
            for (size_t i = 0; i < families.size(); i++) {
                if (needle.empty() || lowered(families[i].name).find(needle) != std::string::npos ||
                    lowered(families[i].alias).find(needle) != std::string::npos) {
                    shown.push_back((int) i);
                }
            }
            builtQuery = query;
            built = true;
            familyLane = Lane();
            if (reveal && needle.empty() && !picked.file.empty()) {
                for (size_t i = 0; i < shown.size(); i++) {
                    if (holds(families[(size_t) shown[i]])) {
                        float limit = std::max(0.0f, (float) (shown.size() + 1) * ROW - LIST_H);
                        float at = std::clamp(((float) i - 2.0f) * ROW, 0.0f, limit);
                        familyLane.target = at;
                        familyLane.shown = at;
                        break;
                    }
                }
            }
            reveal = false;
        }

        void choose(const FontCatalog::Family& family, const FontCatalog::Style& style) {
            picked.name = family.name;
            picked.style = style.name;
            picked.file = style.file;
            picked.face = style.face;
            picked.weight = style.weight;
            preview();
        }

        int preferredWeight() {
            return uiMode ? UI_HEFT : (slot == UiFont::LYRIC_MOTION ? MOTION_HEFT : SCROLL_HEFT);
        }

        void importFont() {
            FileDialog::openFiles("导入 TTF 字体", {{"TrueType 字体", {"ttf"}}}, false, [id = session](const auto& paths) {
                if (id != session || !Dialog::isOpen(DIALOG) || !removeFile.empty()) {
                    return;
                }
                std::string error;
                const auto* family = FontCatalog::importTtf(paths.front(), error);
                if (!family) {
                    Notices::add(Notices::Kind::Failed, error, 3000);
                    return;
                }
                UiInput::set(FIND, "");
                built = false;
                reveal = true;
                styleLane = Lane();
                choose(*family, *FontCatalog::pick(*family, preferredWeight()));
            });
        }

        float scroll(Lane& lane, float x, float y, float w, float h, float content) {
            float limit = std::max(0.0f, content - h);
            if (NewUi::hit(x, y, w, h) && NewUi::wheel() != 0.0f) {
                lane.target -= NewUi::wheel() * ROW * 2.0f;
            }
            lane.target = std::clamp(lane.target, 0.0f, limit);
            lane.shown = std::clamp(UiRender::approach(lane.shown, lane.target, 18.0f), 0.0f, limit);
            if (std::fabs(lane.shown - lane.target) > 0.1f) {
                UiState::keepAnimating();
            }
            return UiRender::snapLayout(lane.shown);
        }

        void thumb(const Lane& lane, float x, float y, float h, float content) {
            if (content <= h + 0.5f) {
                return;
            }
            float size = std::max(24.0f, h * h / content);
            float at = lane.shown / (content - h) * (h - size);
            UiRender::roundRect(x, y + at, 3.0f, size, 1.5f, UiTheme::textFaint());
        }

        bool row(const std::string& id, const std::string& text, float x, float y, float w, bool selected, bool live) {
            bool hovered = live && NewUi::hit(x, y, w, ROW);
            float lit = UiState::motion(id, hovered ? 1.0f : 0.0f, 20.0f);
            if (selected) {
                UiRender::roundRect(x, y + 1.0f, w, ROW - 2.0f, 6.0f, UiTheme::accentSoft(46));
            } else if (lit > 0.01f) {
                UiRender::roundRect(x, y + 1.0f, w, ROW - 2.0f, 6.0f, UiTheme::overlay(Ui::round(16 * lit)));
            }
            uint32_t ink = selected ? UiTheme::textPrimary()
                                    : UiRender::mix(UiTheme::textSecondary(), UiTheme::textPrimary(), lit);
            UiRender::textLine(UiFont::fitEnd(text, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, w - 20.0f), x + 10.0f, y,
                               ROW, ink, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
            if (hovered) {
                UiCursor::hand();
                if (NewUi::click(x, y, w, ROW)) {
                    UiSound::request(UiSound::TICK);
                    return true;
                }
            }
            return false;
        }

        void findField(float x, float y, float w) {
            bool focused = UiInput::isFocused(FIND);
            bool hovered = NewUi::hit(x, y, w, Dialog::FIELD_H);
            UiRender::roundRect(x, y, w, Dialog::FIELD_H, Dialog::FIELD_RADIUS, UiTheme::surfaceRaised());
            if (focused) {
                UiRender::outline(x, y, w, Dialog::FIELD_H, Dialog::FIELD_RADIUS, UiTheme::accent());
            } else if (hovered) {
                UiRender::outline(x, y, w, Dialog::FIELD_H, Dialog::FIELD_RADIUS,
                                  UiTheme::border(UiTheme::outlineSoft()));
            }
            UiWidgets::icon(Ui::glyph(Icon::SEARCH), x + 16.0f, y + Dialog::FIELD_H * 0.5f, UiTheme::textMuted(),
                            12.0f);
            InputWidget input(FIND);
            input.area(x + 30.0f, std::max(20.0f, w - 40.0f), UiWidgets::TEXT_CONTROL, 14.0f)
                    .limit(FIND_LIMIT)
                    .hint("搜索字体")
                    .bounds(x, y, w - 6.0f, Dialog::FIELD_H);
            input.paint();
        }

        void families(float x, float y, float w) {
            const std::vector<FontCatalog::Family>& all = FontCatalog::families();
            bool leading = builtQuery.empty();
            int count = (int) shown.size() + (leading ? 1 : 0);
            float content = (float) count * ROW;
            float offset = scroll(familyLane, x, y, w, LIST_H, content);
            bool inside = NewUi::hit(x, y, w, LIST_H);
            float rowW = content > LIST_H + 0.5f ? w - RAIL : w;
            UiRender::scissor(x, y, w, LIST_H);
            int first = std::max(0, (int) std::floor(offset / ROW));
            int last = std::min(count - 1, (int) std::ceil((offset + LIST_H) / ROW));
            for (int i = first; i <= last; i++) {
                float rowY = y + (float) i * ROW - offset;
                if (leading && i == 0) {
                    if (row("fontPicker#default", "默认字体", x, rowY, rowW, picked.file.empty(), inside)) {
                        picked = LyricFonts::Choice();
                        preview();
                    }
                    continue;
                }
                int index = shown[(size_t) (i - (leading ? 1 : 0))];
                const FontCatalog::Family& family = all[(size_t) index];
                bool selected = holds(family);
                float nameW = family.imported ? rowW - ROW : rowW;
                if (family.imported && Page::iconButton("fontPicker#remove#" + std::to_string(index), Icon::TRASH,
                                                        "删除导入字体", x + nameW, rowY + 1.0f, !inside)) {
                    removeFile = family.styles.front().file;
                    removeName = family.name + " " + family.styles.front().name;
                    UiState::keepAnimating();
                }
                if (row("fontPicker#family#" + std::to_string(index), family.name, x, rowY, nameW, selected, inside) &&
                    !selected) {
                    const FontCatalog::Style* style = FontCatalog::pick(family, preferredWeight());
                    if (style != nullptr) {
                        choose(family, *style);
                        styleLane = Lane();
                    }
                }
            }
            UiRender::unscissor();
            thumb(familyLane, x + w - 3.0f, y, LIST_H, content);
            if (count == 0) {
                Page::centredText("没有找到字体", x + w * 0.5f, y, LIST_H, UiTheme::textMuted(),
                                  UiWidgets::TEXT_CONTROL);
            }
        }

        void styles(float x, float y, float w) {
            if (picked.file.empty()) {
                return;
            }
            const FontCatalog::Family* family = nullptr;
            for (const FontCatalog::Family& item : FontCatalog::families()) {
                if (holds(item)) {
                    family = &item;
                    break;
                }
            }
            if (family == nullptr) {
                return;
            }
            int count = (int) family->styles.size();
            int chosen = -1;
            for (int pass = 0; pass < 2 && chosen < 0; pass++) {
                for (int i = 0; i < count; i++) {
                    const FontCatalog::Style& style = family->styles[(size_t) i];
                    if (style.file == picked.file && sameFace(picked.face, style.face) &&
                        style.weight == picked.weight && (pass == 1 || style.name == picked.style)) {
                        chosen = i;
                        break;
                    }
                }
            }
            float content = (float) count * ROW;
            float offset = scroll(styleLane, x, y, w, LIST_H, content);
            bool inside = NewUi::hit(x, y, w, LIST_H);
            float rowW = content > LIST_H + 0.5f ? w - RAIL : w;
            UiRender::scissor(x, y, w, LIST_H);
            for (int i = 0; i < count; i++) {
                float rowY = y + (float) i * ROW - offset;
                if (rowY + ROW < y || rowY > y + LIST_H) {
                    continue;
                }
                const FontCatalog::Style& style = family->styles[(size_t) i];
                bool selected = i == chosen;
                if (row("fontPicker#style#" + std::to_string(i), style.name, x, rowY, rowW, selected, inside) &&
                    !selected) {
                    choose(*family, style);
                }
            }
            UiRender::unscissor();
            thumb(styleLane, x + w - 3.0f, y, LIST_H, content);
        }

        LyricFonts::Choice currentChoice() {
            if (!uiMode) {
                return LyricFonts::current(slot);
            }
            auto current = ThemeFonts::userFont();
            return {current.name, current.style, current.file, current.face, current.weight};
        }

        void confirmRemoval(float x, float y, float w, float h) {
            if (Dialog::header(DIALOG, "删除导入字体？", x, y, w)) {
                return;
            }
            auto ui = ThemeFonts::userFont();
            bool resetUi = ui.file == removeFile || ui.boldFile == removeFile;
            std::string affected = resetUi ? "界面" : "";
            std::vector<int> resetLyrics;
            for (int target = 0; target < UiFont::LYRIC_PREVIEW; ++target) {
                if (LyricFonts::current(target).file == removeFile) {
                    resetLyrics.push_back(target);
                    if (!affected.empty()) {
                        affected += "、";
                    }
                    affected += target == UiFont::LYRIC_SCROLL ? "滚动歌词"
                            : target == UiFont::LYRIC_MOTION ? "动态歌词"
                            : target == UiFont::LYRIC_TASKBAR ? "任务栏歌词" : "桌面歌词";
                }
            }
            float left = x + Dialog::PAD;
            float top = y + Dialog::HEADER;
            float width = w - 2 * Dialog::PAD;
            Dialog::note(removeName, left, top, width, false);
            Dialog::note("仅删除 B Music 保存的副本，原始文件将保留。", left, top + 26, width, false);
            if (!affected.empty()) {
                Dialog::note(affected + "将恢复默认字体。", left, top + 52, width, true);
            }
            int action = Dialog::footer(x, y, w, h,
                                        {{"fontPicker#back", "取消"}, {"fontPicker#delete", "确认删除", true}});
            if (action < 0) {
                return;
            }
            std::string file = std::exchange(removeFile, {});
            Dialog::resize(DIALOG, WIDTH, HEIGHT);
            if (action == 0) {
                return;
            }
            if (!FontCatalog::removeImported(file)) {
                Notices::add(Notices::Kind::Failed, "无法删除字体，请检查文件权限或稍后重试", 3000);
                return;
            }
            if (resetUi) {
                ThemeFonts::setUserFont({});
            }
            for (int target : resetLyrics) {
                LyricFonts::set(target, {});
            }
            if (picked.file == file) {
                picked = currentChoice();
                styleLane = Lane();
                preview();
            }
            built = false;
            reveal = true;
            Notices::add(Notices::Kind::Done, "已删除导入字体", 1800);
        }

        void body(float x, float y, float w, float h) {
            if (!removeFile.empty()) {
                confirmRemoval(x, y, w, h);
                return;
            }
            const char* heading = uiMode            ? "界面字体"
                    : slot == UiFont::LYRIC_SCROLL  ? "滚动歌词字体"
                    : slot == UiFont::LYRIC_DESKTOP ? "桌面歌词字体"
                    : slot == UiFont::LYRIC_TASKBAR ? "任务栏歌词字体"
                                                    : "动态歌词字体";
            if (Dialog::header(DIALOG, heading, x, y, w)) {
                return;
            }
            float left = x + Dialog::PAD;
            float width = w - Dialog::PAD * 2.0f;
            float top = y + Dialog::HEADER;
            findField(left, top, width);
            float listY = top + Dialog::FIELD_H + Dialog::SPACE;
            if (!FontCatalog::ready()) {
                UiState::keepAnimating();
                Page::spinner(left + width * 0.5f, listY + LIST_H * 0.5f - 14.0f, 9.0f, UiTheme::textMuted());
                Page::centredText("正在读取字体列表", left + width * 0.5f, listY + LIST_H * 0.5f + 4.0f, 20.0f,
                                  UiTheme::textMuted(), UiWidgets::TEXT_CONTROL);
            } else {
                std::string query = UiInput::get(FIND);
                if (!built || query != builtQuery) {
                    rebuild(query);
                }
                float familyW = width - STYLE_W - GUTTER * 2.0f - 1.0f;
                families(left, listY, familyW);
                UiRender::rect(left + familyW + GUTTER, listY, 1.0f, LIST_H, UiTheme::divider());
                styles(left + width - STYLE_W, listY, STYLE_W);
            }
            float previewY = listY + LIST_H + Dialog::SPACE;
            UiRender::roundRect(left, previewY, width, PREVIEW_H, Dialog::FIELD_RADIUS, UiTheme::surfaceSunken());
            int family = UiFont::PREVIEW;
            if (picked.file.empty()) {
                family = uiMode || slot == UiFont::LYRIC_TASKBAR ? UiFont::MEDIUM
                        : slot == UiFont::LYRIC_MOTION ? UiFont::SERIF : UiFont::STRONG;
            }
            std::string sample = UiFont::fitEnd(SAMPLE, family, PREVIEW_SIZE, width - 32.0f);
            float sampleW = UiFont::width(sample, family, PREVIEW_SIZE);
            UiRender::textLine(sample, left + (width - sampleW) * 0.5f, previewY, PREVIEW_H, UiTheme::textPrimary(),
                               family, PREVIEW_SIZE);
            Dialog::fit(previewY + PREVIEW_H);
            if (!removeFile.empty()) {
                Dialog::resize(DIALOG, WIDTH, Dialog::HEADER + 76.0f + Dialog::GAP + Dialog::FOOTER);
                return;
            }
            if (Dialog::button("fontPicker#import", "导入 TTF", left, Dialog::footerTop(y, h),
                               Dialog::buttonWidth("导入 TTF"), false, !FontCatalog::ready())) {
                importFont();
            }
            int pressed =
                    Dialog::footer(x, y, w, h, {{"fontPicker#cancel", "取消"}, {"fontPicker#confirm", "确定", true}});
            if (pressed == 1) {
                if (uiMode) {
                    ThemeFonts::Choice choice;
                    choice.name = picked.name;
                    choice.style = picked.style;
                    choice.file = picked.file;
                    choice.face = picked.face;
                    choice.weight = picked.weight;
                    if (!choice.file.empty()) {
                        for (const FontCatalog::Family& item : FontCatalog::families()) {
                            if (holds(item)) {
                                int boldTarget = std::clamp(picked.weight > 0 ? picked.weight + 200 : 700, 600, 700);
                                if (const FontCatalog::Style* bold = FontCatalog::pick(item, boldTarget)) {
                                    choice.boldFile = bold->file;
                                    choice.boldFace = bold->face;
                                    choice.boldWeight = bold->weight;
                                }
                                break;
                            }
                        }
                    }
                    ThemeFonts::setUserFont(choice);
                } else {
                    applyLyricFont();
                }
                Dialog::close();
                return;
            }
            if (pressed == 0) {
                Dialog::close();
            }
        }

        void closed() {
            removeFile.clear();
            session++;
            UiFont::requestLyricFont(UiFont::LYRIC_PREVIEW, UiFont::LyricFont());
            ThemeFonts::suspendUserFont(false);
            if (UiInput::isFocused(FIND)) {
                UiInput::focused.clear();
            }
        }
    }

    float drawLyricPrompt(float width, float height) {
        if (prompt.source < 0) {
            return 0.0f;
        }
        auto now = Clock::now();
        if (now >= prompt.leave + SLIDE_OUT) {
            prompt = {};
            return 0.0f;
        }
        UiState::keepAnimating();
        bool leaving = now >= prompt.leave;
        bool entering = now < prompt.start + SLIDE_IN;
        auto fraction = [](Clock::duration elapsed, std::chrono::milliseconds duration) {
            return std::chrono::duration<float>(elapsed) / std::chrono::duration<float>(duration);
        };
        float t = leaving ? fraction(prompt.leave + SLIDE_OUT - now, SLIDE_OUT)
                          : entering ? fraction(now - prompt.start, SLIDE_IN) : 1.0f;
        float slide = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        if (prompt.leave == prompt.start + SLIDE_IN + COUNTDOWN) {
            prompt.remaining = std::clamp(fraction(prompt.leave - now, COUNTDOWN), 0.0f, 1.0f);
        }

        constexpr float margin = 18.0f;
        constexpr float h = 94.0f;
        constexpr float size = 14.0f;
        const char* text = "将此字体也应用到另外两种歌词吗？";
        float w = std::max(304.0f, UiFont::width(text, UiFont::MEDIUM, size) + 36.0f);
        float x = width - (w + margin) * slide;
        float y = height - h - margin;
        NewUi::markOverlayUnion(x, y, w, h);
        UiRender::shadow(x, y, w, h, 12.0f, 14.0f, 4.0f, UiTheme::shadow());
        UiRender::roundRect(x, y, w, h, 12.0f, UiTheme::menu());
        UiRender::outline(x, y, w, h, 12.0f, UiTheme::outlineSoft());
        UiRender::textLine(text, x + margin, y + 14.0f, 22.0f, UiTheme::textPrimary(), UiFont::MEDIUM, size);
        bool blocked = entering || leaving;
        bool no = Page::button("lyricPrompt#no", "否", x + w - 142.0f, y + 48.0f, 58.0f, false, blocked, 0, 28.0f);
        bool yes = Page::button("lyricPrompt#yes", "是", x + w - 76.0f, y + 48.0f, 58.0f, true, blocked, 0, 28.0f);
        if (prompt.remaining > 0.0f) {
            float barWidth = (w - 20.0f) * prompt.remaining;
            UiRender::rect(x + w - 10.0f - barWidth, y + h - 3.0f, barWidth, 2.0f, UiTheme::accent());
        }
        if (yes || no) {
            prompt.leave = now;
            if (yes) {
                auto choice = LyricFonts::current(prompt.source);
                for (int target : {UiFont::LYRIC_SCROLL, UiFont::LYRIC_MOTION, UiFont::LYRIC_DESKTOP}) {
                    if (target != prompt.source) {
                        LyricFonts::set(target, choice);
                    }
                }
            }
        }
        return h + margin;
    }

    void open(int target) {
        prompt = {};
        uiMode = false;
        slot = target;
        picked = LyricFonts::current(slot);
        built = false;
        reveal = true;
        familyLane = Lane();
        styleLane = Lane();
        UiInput::set(FIND, "");
        FontCatalog::load();
        preview();
        Dialog::open(DIALOG, WIDTH, HEIGHT, body, closed);
    }

    void openUi() {
        uiMode = true;
        slot = 0;
        picked = currentChoice();
        built = false;
        reveal = true;
        familyLane = Lane();
        styleLane = Lane();
        UiInput::set(FIND, "");
        FontCatalog::load();
        preview();
        Dialog::open(DIALOG, WIDTH, HEIGHT, body, closed);
    }
}
