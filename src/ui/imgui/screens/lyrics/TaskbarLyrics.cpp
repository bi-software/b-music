#include "ui/imgui/screens/lyrics/TaskbarLyrics.h"

#if defined(_WIN32)
#include "app/music/Lyrics.h"
#include "app/player/Player.h"
#include "app/system/AsyncTasks.h"
#include "app/system/Config.h"
#include "app/system/Json.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/screens/lyrics/LyricSurface.h"
#include "ui/imgui/screens/lyrics/TaskbarCue.h"
#include "ui/imgui/screens/lyrics/TaskbarLayout.h"
#include "ui/imgui/screens/shell/Covers.h"
#include "ui/imgui/screens/shell/SvgIcon.h"
#include "ui/imgui/theme/ColorMath.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <windowsx.h>

namespace TaskbarLyrics {

    namespace {
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;

        HWND window = nullptr;
        LyricSurface surface;
        ImDrawList* list = nullptr;
        AsyncTasks tasks;
        TaskbarLayout::Placement placement;
        Clock::time_point nextQuery, lastFrame;
        constexpr auto QUERY_INTERVAL = 1500ms;
        constexpr auto STABLE_INTERVAL = 6s;
        constexpr int STABLE_COUNT = 3;
        int unchanged = 0;
        bool layoutDirty = true;
        bool restoreOrder = false;
        bool querying = false;
        bool moving = false;
        int enabledState = -1;
        bool pendingSave = false;
        uint32_t fallbackInk = 0;

        Options readOptions() {
            Options value;
            const auto& doc = Config::data();
            auto it = doc.find("taskbarLyricsOptions");
            if (it == doc.end() || !it->is_object()) {
                return value;
            }
            int position = Json::integer(*it, "position");
            if (position == (int) Position::Left || position == (int) Position::Right) {
                value.position = (Position) position;
            }
            int width = Json::integer(*it, "maxWidth");
            if (width >= 240 && width <= 480 && width % 60 == 0) {
                value.maxWidth = width;
            }
            int size = Json::integer(*it, "fontSize");
            if (size == 12 || size == 14 || size == 16) {
                value.fontSize = size;
            }
            int opacity = Json::integer(*it, "opacity");
            if (opacity >= 10 && opacity <= 100 && opacity % 10 == 0) {
                value.opacity = opacity;
            }
            ColorMath::parse(Json::text(*it, "played"), value.played);
            ColorMath::parse(Json::text(*it, "unplayed"), value.unplayed);
            value.cover = Json::boolean(*it, "cover", true);
            value.translation = Json::boolean(*it, "translation", true);
            value.highlight = Json::boolean(*it, "highlight", true);
            value.controls = Json::boolean(*it, "controls", true);
            return value;
        }

        Options& preferences() {
            static Options value = readOptions();
            return value;
        }

        void saveOptions() {
            if (pendingSave) {
                Config::save();
                pendingSave = false;
            }
        }

        struct Motion {
            float value = 0, velocity = 0;

            void step(float target, float dt) {
                constexpr float rate = 29;
                float decay = std::exp(-rate * dt);
                float distance = value - target;
                float drift = (velocity + rate * distance) * dt;
                value = target + (distance + drift) * decay;
                velocity = (velocity - rate * drift) * decay;
                if (std::abs(value - target) < 0.001f && std::abs(velocity) < 0.03f) {
                    value = target;
                    velocity = 0;
                }
            }
        };

        struct Rows {
            std::array<std::string, 2> text;
            int family[2] = {UiFont::MEDIUM, UiFont::MEDIUM};
            int start = 0;
            int previewStart = -1;
            float scroll[2] = {};
            float highlight = -1;
            bool timed = false;
            int font(int i, bool hover) const {
                return hover && i == 0 && family[i] == UiFont::MEDIUM ? UiFont::BOLD : family[i];
            }

            bool operator==(const Rows&) const = default;
        };

        Timeline timeline;
        PlaybackClock playback;
        Rows outgoing;
        constexpr float SCROLL_SECONDS = 0.35f;
        constexpr float FEATHER_EM = 1.2f;
        constexpr uint32_t DARK_INK = 0xFF171717;
        constexpr uint32_t LIGHT_INK = 0xFFFFFFFF;
        float turn = 1.0f;

        struct Frame {
            Options settings;
            Rows rows, info;
            std::int64_t song;
            int width, height;
            UINT dpi;
            bool light, scroll;
            unsigned fonts, lyricFont, cover;
            int hot, down;
            float reveal, play, slide, left;
            bool operator==(const Frame&) const = default;
        };
        Frame previous = {};
        Motion reveal, play;
        RECT buttons[3] = {};
        int pressed = -1;
        float hoverWidth = 0;
        POINT lastMouse = {};

        int hit(POINT point) {
            for (int i = 0; i < 3; ++i) {
                if (PtInRect(&buttons[i], point)) {
                    return i;
                }
            }
            return -1;
        }

        LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
            switch (message) {
                case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
                case WM_NCHITTEST:
                    return hit({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}) >= 0 ? HTCLIENT : HTTRANSPARENT;
                case WM_SETCURSOR:
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                case WM_LBUTTONDOWN: {
                    POINT point = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                    ClientToScreen(hwnd, &point);
                    pressed = hit(point);
                    if (pressed >= 0) {
                        SetCapture(hwnd);
                    }
                    return 0;
                }
                case WM_CAPTURECHANGED: pressed = -1; return 0;
                case WM_LBUTTONUP: {
                    POINT point = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                    ClientToScreen(hwnd, &point);
                    int action = pressed;
                    pressed = -1;
                    if (GetCapture() == hwnd) {
                        ReleaseCapture();
                    }
                    if (action >= 0 && action == hit(point) && TaskbarLayout::contains(placement.bar, point, hwnd)) {
                        if (action == 0) {
                            Player::previous();
                        } else if (action == 1) {
                            Player::toggle();
                        } else {
                            Player::next();
                        }
                    }
                    return 0;
                }
            }
            return DefWindowProcW(hwnd, message, wp, lp);
        }

        bool ensureWindow() {
            if (!window) {
                WNDCLASSW wc = {};
                wc.hInstance = GetModuleHandleW(nullptr);
                wc.lpszClassName = L"BMusicTaskbarLyrics";
                wc.lpfnWndProc = procedure;
                static ATOM registered = RegisterClassW(&wc);
                if (!registered) {
                    return false;
                }
                DWORD style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
                window = CreateWindowExW(style, wc.lpszClassName, L"B Music", WS_POPUP, 0, 0, 1, 1, nullptr,
                                         nullptr, wc.hInstance, nullptr);
            }
            return window != nullptr;
        }

        void hide() {
            if (window && IsWindowVisible(window)) {
                if (GetCapture() == window) {
                    ReleaseCapture();
                }
                ShowWindow(window, SW_HIDE);
            }
            moving = false;
            playback = {};
            reveal = {};
            hoverWidth = 0;
            pressed = -1;
        }

        void applyLayout(const TaskbarLayout::Placement& result) {
            querying = false;
            // A shell change during the query invalidates its snapshot.
            if (layoutDirty) {
                return;
            }
            unchanged = result.bar && result == placement ? std::min(unchanged + 1, STABLE_COUNT) : 0;
            placement = result;
            restoreOrder = true;
            nextQuery = Clock::now() + (unchanged == STABLE_COUNT ? STABLE_INTERVAL : QUERY_INTERVAL);
        }

        void refreshLayout(Clock::time_point now) {
            tasks.poll();
            if (placement.bar && !TaskbarLayout::current(placement)) {
                placement = {};
                invalidateLayout();
            }
            if (querying || (!layoutDirty && now < nextQuery)) {
                return;
            }
            layoutDirty = false;
            querying = true;
            tasks.run([position = options().position, width = options().maxWidth](std::stop_token) {
                auto result = TaskbarLayout::query(position, width);
                return [result] { applyLayout(result); };
            }, [](const std::string&) {
                return [] { applyLayout({}); };
            });
        }

        float wordEdge(const Cue& cue, double ms, int family, float size) {
            const auto& line = *cue.line;
            float edge = 0;
            for (size_t i = 0; i < line.words.size(); ++i) {
                const auto& word = line.words[i];
                if (ms < word.start) {
                    break;
                }
                bool hasNext = i + 1 < line.words.size();
                double untilNext = (hasNext ? line.words[i + 1].start : (double) line.start + cue.span) - word.start;
                double duration = word.duration;
                if (duration <= 0 || (hasNext && untilNext > duration && untilNext - duration <= 200)) {
                    duration = untilNext;
                }
                float done = duration > 0 ? (float) std::min(1.0, (ms - word.start) / duration) : 1.0f;
                edge += UiFont::width(word.text, family, size) * done;
            }
            return edge;
        }

        struct Layout {
            float scale, width, height, side, top, textX, travel, font, secondary;

            Layout(int w, int h, UINT dpi) {
                scale = dpi / 96.0f;
                width = w / scale;
                height = h / scale;
                side = std::min({32.0f, height, std::floor((width - 20) / 4)});
                top = (height - side) * 0.5f;
                textX = options().cover ? side + 8 : 0;
                travel = (side + 4) * 3 + 4;
                font = std::min(14.0f, height * 0.4f) * options().fontSize / 14.0f;
                secondary = font * (11.0f / 14.0f);
            }

            float button(int i) const { return textX + i * (side + 4); }
        };

        void updateLayout(Layout& l, Frame& f, float dt) {
            auto extent = [&](const Rows& rows, bool hover = false) {
                float first = UiFont::width(rows.text[0], rows.font(0, hover), l.font);
                float second = UiFont::width(rows.text[1], rows.family[1], l.secondary);
                float text = std::max({placement.alignRight ? 0.0f : 88.0f, first, second});
                return std::min(l.width, l.textX + (hover ? l.travel : 0) + text + 8);
            };
            float normal = extent(f.rows);
            if (placement.alignRight && f.slide < 1) {
                normal = std::lerp(extent(outgoing), normal, f.slide);
            }
            float expanded = extent(f.info, true);
            const RECT& slot = placement.slot;
            POINT mouse = {};
            bool located = GetCursorPos(&mouse);
            lastMouse = mouse;
            float x = (placement.alignRight ? slot.right - 1 - mouse.x : mouse.x - slot.left) / l.scale;
            bool inside = f.settings.controls && located && PtInRect(&slot, mouse) && x < std::max(normal, hoverWidth) &&
                    TaskbarLayout::contains(placement.bar, mouse, window);
            hoverWidth = inside || pressed >= 0 ? std::max({hoverWidth, normal, expanded}) : 0;
            reveal.step(hoverWidth > 0 ? 1.0f : 0.0f, dt);
            f.reveal = reveal.value;
            if (placement.alignRight) {
                f.left = l.width - std::lerp(normal, expanded, f.reveal);
                l.textX += f.left;
            }
            for (int i = 0; i < 3; ++i) {
                if (reveal.value < 0.85f || (!inside && pressed < 0)) {
                    buttons[i] = {};
                    continue;
                }
                LONG left = slot.left + std::lround(l.button(i) * l.scale);
                LONG top = slot.top + std::lround(l.top * l.scale);
                LONG size = std::lround(l.side * l.scale);
                buttons[i] = {left, top, left + size, top + size};
            }
            f.hot = inside ? hit(mouse) : -1;
            LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
            bool through = f.hot < 0 && pressed < 0;
            if (through != ((style & WS_EX_TRANSPARENT) != 0)) {
                SetWindowLongPtrW(window, GWL_EXSTYLE, through ? style | WS_EX_TRANSPARENT : style & ~WS_EX_TRANSPARENT);
            }
        }

        void controls(const Frame& f, const Layout& l, uint32_t ink) {
            float k = l.scale;
            float s = l.side;
            float y = l.top;
            ImVec2 coverMin(f.left * k, y * k);
            ImVec2 coverMax((f.left + s) * k, (y + s) * k);
            if (f.cover) {
                list->AddImageRounded(ImTextureRef((ImTextureID) f.cover), coverMin, coverMax,
                                      {0, 0}, {1, 1}, IM_COL32_WHITE, 6 * k);
            } else if (f.settings.cover) {
                ImU32 tile = f.light ? IM_COL32(0, 0, 0, 24) : IM_COL32(255, 255, 255, 32);
                list->AddRectFilled(coverMin, coverMax, tile, 6 * k);
                SvgIcon::draw(SvgIcon::Shape::AudioLines, f.left + s / 2, l.height / 2, s * 0.6f, ink);
            }
            if (f.reveal <= 0) {
                return;
            }
            UiRender::scissor(l.textX, 0, l.travel * f.reveal, l.height);
            int channel = f.light ? 0 : 255;
            for (int i = 0; i < 3; ++i) {
                float alpha = std::clamp(f.reveal * 1.5f - i * 0.25f, 0.0f, 1.0f);
                float x = l.button(i);
                float inset = (1 - alpha) * s * 0.15f;
                ImVec2 a((x + inset) * k, (y + inset) * k);
                ImVec2 b((x + s - inset) * k, (y + s - inset) * k);
                int fill = f.hot == i ? (f.down == i ? 58 : 30) : 4;
                list->AddRectFilled(a, b, IM_COL32(channel, channel, channel, (int) (fill * alpha)), 5 * k);
                list->AddRect(a, b, IM_COL32(channel, channel, channel, (int) (64 * alpha)), 5 * k);
                UiRender::alphaMul = alpha;
                if (i == 1) {
                    SvgIcon::morph(f.play, x + s / 2, l.height / 2, s * 0.52f, ink);
                } else {
                    auto shape = i == 0 ? SvgIcon::Shape::Previous : SvgIcon::Shape::Next;
                    SvgIcon::draw(shape, x + s / 2, l.height / 2, s * 0.49f, ink);
                }
            }
            UiRender::unscissor();
            UiRender::alphaMul = 1;
        }

        void paintLine(const Rows& rows, int i, const Layout& l, float x, float y, float alpha,
                       float emphasis, bool hover = false) {
            if (alpha <= 0 || rows.text[i].empty()) {
                return;
            }
            const auto& settings = options();
            UiRender::alphaMul = alpha * settings.opacity / 100.0f;
            uint32_t primary = settings.played ? settings.played : defaultColor();
            uint32_t muted = ColorMath::withAlpha(settings.unplayed ? settings.unplayed : defaultColor(), 128);
            uint32_t ink = UiRender::mix(muted, primary, emphasis);
            float size = i == 0 ? l.font : l.secondary;
            int family = rows.font(i, hover);
            float row = l.height / 2;
            float base = UiFont::lineBaseline(y, row, family, size);
            float start = x - rows.scroll[i];
            UiFont::setSlide(-rows.scroll[i]);
            if (i == 0 && emphasis < 1) {
                UiRender::pivotX = x * l.scale;
                UiRender::pivotY = (y + row / 2) * l.scale;
                UiRender::scaleFactor = std::lerp(l.secondary, l.font, emphasis) / l.font;
            }
            if (i == 0 && rows.highlight >= 0) {
                UiFont::Mask mask;
                // UiFont samples the mask at glyph vertices. Span a full glyph to avoid flat spots.
                mask.feather = size * FEATHER_EM;
                mask.edge = start + rows.highlight - mask.feather * 0.5f;
                mask.dim = 0;
                mask.dimColor = muted;
                UiFont::drawOnBaselineMasked(rows.text[i], start, base, ink, family, size, mask);
            } else if (rows.timed && (i == 0 || rows.previewStart < 0)) {
                UiFont::drawOnBaseline(rows.text[i], start, base, ink, family, size);
            } else {
                auto text = UiFont::fitEnd(rows.text[i], family, size, l.width - x - 4);
                UiFont::drawOnBaseline(text, start, base, ink, family, size);
            }
            UiFont::setSlide(0);
            UiRender::scaleFactor = 1;
            UiRender::pivotX = UiRender::pivotY = 0;
            UiRender::alphaMul = 1;
        }

        void paint(const Frame& f, const Layout& l) {
            UiRender::begin(list);
            controls(f, l, f.light ? DARK_INK : LIGHT_INK);
            float x = l.textX + l.travel * f.reveal;
            float room = l.width - x - 4;
            if (room > 4) {
                UiRender::scissor(x, 0, room, l.height);
                float row = l.height / 2;
                float normal = std::max(0.0f, 1 - f.reveal * 1.8f);
                float y = -4 * f.reveal;
                if (f.slide < 1 && f.scroll) {
                    // One three-line strip. The incoming first line is the previous preview.
                    y -= row * f.slide;
                    paintLine(outgoing, 0, l, x, y, normal * (1 - f.slide), 1);
                    paintLine(f.rows, 0, l, x, y + row, normal, f.slide);
                    paintLine(f.rows, 1, l, x, y + 2 * row, normal * f.slide, 0);
                } else {
                    if (f.slide < 1) {
                        // Keep the source and its translation together throughout the crossfade.
                        float oldY = y - row * f.slide;
                        float fade = normal * (1 - f.slide);
                        paintLine(outgoing, 0, l, x, oldY, fade, 1);
                        paintLine(outgoing, 1, l, x, oldY + row, fade, 0);
                        y += row * (1 - f.slide);
                    }
                    paintLine(f.rows, 0, l, x, y, normal * f.slide, 1);
                    paintLine(f.rows, 1, l, x, y + row, normal * f.slide, 0);
                }
                float info = std::max(0.0f, 1 - (1 - f.reveal) * 1.8f);
                float offset = 4 * (1 - f.reveal);
                paintLine(f.info, 0, l, x, offset, info, 1, true);
                paintLine(f.info, 1, l, x, offset + row, info, 0, true);
                UiRender::unscissor();
            }
            UiRender::end();
        }

        Rows lyrics(const Cue& cue, const Layout& l, double ms, bool playing) {
            const auto& line = *cue.line;
            Rows rows;
            rows.start = line.start;
            rows.previewStart = cue.preview ? cue.preview->start : -1;
            rows.timed = true;
            rows.text[0] = line.text;
            if (cue.preview) {
                rows.text[1] = cue.preview->text;
            } else if (options().translation) {
                rows.text[1] = line.translation;
            }
            float room = l.width - l.textX - 4;
            float p = std::clamp((float) ((ms - line.start) / std::max(1, cue.span)), 0.0f, 1.0f);
            for (int i = 0; i < 2; ++i) {
                auto& text = rows.text[i];
                std::replace_if(text.begin(), text.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
                rows.family[i] = UiFont::taskbarFamily(text);
                if (cue.preview && i == 1) {
                    continue;
                }
                float size = i == 0 ? l.font : l.secondary;
                float width = UiFont::width(text, rows.family[i], size);
                float overflow = std::max(0.0f, width - room);
                float offset = overflow * std::clamp((p - 0.12f) / 0.76f, 0.0f, 1.0f);
                if (i == 0 && options().highlight && !line.words.empty() && width > 0) {
                    float edge = wordEdge(cue, ms, rows.family[i], size);
                    rows.highlight = std::clamp(edge / width, 0.0f, 1.0f) * (width + size * FEATHER_EM);
                    offset = std::clamp(edge - room * 0.55f, 0.0f, overflow);
                }
                rows.scroll[i] = offset;
                moving |= playing && ms >= line.start && p < 1 && (overflow > 0 || rows.highlight >= 0) &&
                        reveal.value < 1;
            }
            return rows;
        }

        bool draw(const MusicSearch::Song& song, float elapsed) {
            const RECT& slot = placement.slot;
            int w = slot.right - slot.left, h = slot.bottom - slot.top;
            Layout l(w, h, placement.dpi);
            LyricCanvas canvas(w, h, l.scale);
            float dt = std::min(0.032f, elapsed);
            bool playing = Player::state() == Player::State::Playing;
            bool advancing = playing && !Player::waiting();
            double ms = playback.sample(Player::position() * 1000.0, elapsed, Player::speed(), song.id,
                                        Player::seeks(), advancing);
            play.step(playing ? 0.0f : 1.0f, dt);
            Frame f = {};
            f.settings = options();
            f.width = w;
            f.height = h;
            f.dpi = placement.dpi;
            f.fonts = UiFont::generation();
            f.lyricFont = UiFont::lyricGeneration(UiFont::LYRIC_TASKBAR);
            if (f.settings.cover) {
                f.cover = Covers::texture(song.cover, (int) std::ceil(l.side * l.scale));
            }
            f.light = placement.light;
            f.play = play.value;
            f.down = pressed;
            f.song = song.id;
            f.info.text = {song.name, song.artists};
            f.info.family[0] = UiFont::taskbarFamily(song.name);
            f.info.family[1] = UiFont::taskbarFamily(song.artists);
            Cue cue;
            auto state = Lyrics::state();
            if (state == Lyrics::State::Ready && Lyrics::song() == song.id && Lyrics::synced()) {
                cue = timeline.at(song.id, Lyrics::revision(), Lyrics::lines(), ms, f.settings.translation);
            }
            moving = false;
            f.rows = cue.line ? lyrics(cue, l, ms, advancing) : f.info;
            bool sameSong = previous.song == song.id && (song.id != 0 || previous.info.text == f.info.text);
            if (state == Lyrics::State::Loading && sameSong && previous.rows.timed && ms >= previous.rows.start) {
                f.rows = previous.rows;
            }
            if (!sameSong || f.rows.start != previous.rows.start || f.rows.timed != previous.rows.timed ||
                f.rows.text != previous.rows.text || f.rows.previewStart != previous.rows.previewStart) {
                outgoing = previous.rows;
                turn = IsWindowVisible(window) && sameSong ? 0.0f : 1.0f;
            }
            f.scroll = outgoing.previewStart == f.rows.start && f.rows.timed;
            turn = std::min(1.0f, turn + dt / SCROLL_SECONDS);
            float remaining = 1 - turn;
            f.slide = 1 - remaining * remaining * remaining * (1 + 3 * turn);
            updateLayout(l, f, dt);
            moving |= turn < 1 || play.velocity != 0 || reveal.velocity != 0;
            if (f == previous && IsWindowVisible(window)) {
                RECT current = {};
                if (GetWindowRect(window, &current) && EqualRect(&current, &slot)) {
                    return true;
                }
            }
            if (!surface.resize(w, h, true)) {
                return false;
            }
            surface.prepare(list);
            paint(f, l);
            surface.render(list);
            if (!surface.present(window, slot.left, slot.top)) {
                return false;
            }
            previous = std::move(f);
            return true;
        }
    }

    const Options& options() {
        return preferences();
    }

    void setOptions(Options value) {
        auto& current = preferences();
        if (value == current) {
            return;
        }
        if (current.position != value.position || current.maxWidth != value.maxWidth) {
            invalidateLayout();
        }
        if (current.controls && !value.controls) {
            if (window && GetCapture() == window) {
                ReleaseCapture();
            }
            pressed = -1;
            hoverWidth = 0;
            reveal = {};
        }
        current = value;
        auto& doc = Config::data();
        if (value == Options{}) {
            doc.erase("taskbarLyricsOptions");
        } else {
            doc["taskbarLyricsOptions"] = {
                    {"position", (int) value.position}, {"maxWidth", value.maxWidth}, {"fontSize", value.fontSize},
                    {"opacity", value.opacity}, {"played", value.played ? ColorMath::format(value.played) : ""},
                    {"unplayed", value.unplayed ? ColorMath::format(value.unplayed) : ""},
                    {"cover", value.cover}, {"translation", value.translation},
                    {"highlight", value.highlight}, {"controls", value.controls}};
        }
        pendingSave = true;
    }

    uint32_t defaultColor() {
        if (placement.bar) {
            return placement.light ? DARK_INK : LIGHT_INK;
        }
        if (!fallbackInk) {
            fallbackInk = TaskbarLayout::lightTheme() ? DARK_INK : LIGHT_INK;
        }
        return fallbackInk;
    }

    bool enabled() {
        if (enabledState < 0) {
            enabledState = Json::boolean(Config::data(), "taskbarLyrics", false);
        }
        return enabledState == 1;
    }

    void setEnabled(bool on) {
        enabledState = on;
        Config::data()["taskbarLyrics"] = on;
        Config::save();
        if (!on) {
            hide();
            placement = {};
        }
        invalidateLayout();
    }

    void invalidateLayout() {
        fallbackInk = 0;
        layoutDirty = true;
        unchanged = 0;
    }

    bool busy() {
        if (moving || pressed >= 0) {
            return true;
        }
        POINT mouse = {};
        return window && IsWindowVisible(window) && options().controls && GetCursorPos(&mouse) &&
                (mouse.x != lastMouse.x || mouse.y != lastMouse.y) &&
                (hoverWidth > 0 || PtInRect(&placement.slot, mouse));
    }

    void frame() {
        if (!NewUi::mouseDown) {
            saveOptions();
        }
        if (!enabled()) {
            return;
        }
        auto now = Clock::now();
        if (now - lastFrame < 7ms) {
            return;
        }
        float elapsed = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;
        const auto* song = Player::current();
        if (!song || Player::state() == Player::State::Idle || !UiGL::loaded()) {
            hide();
            return;
        }
        refreshLayout(now);
        if (!TaskbarLayout::visible(placement)) {
            hide();
            return;
        }
        if (!ensureWindow() || !draw(*song, elapsed)) {
            hide();
            return;
        }
        static HWND lastFront = nullptr;
        HWND front = GetForegroundWindow();
        if (front != lastFront && (placement.alignRight || options().position == Position::Left)) {
            // Let Explorer finish animating a newly launched application's button.
            nextQuery = std::min(nextQuery, now + 400ms);
        }
        if (restoreOrder || !IsWindowVisible(window) || front != lastFront) {
            lastFront = front;
            restoreOrder = false;
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    }

    void shutdown() {
        saveOptions();
        tasks.stop();
        if (window) {
            DestroyWindow(window);
            window = nullptr;
        }
        if (list) {
            IM_DELETE(list);
            list = nullptr;
        }
        surface.release();
    }
}
#endif
