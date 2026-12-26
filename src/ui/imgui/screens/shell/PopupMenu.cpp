#include "ui/imgui/screens/shell/PopupMenu.h"

#if defined(_WIN32)
#include "ui/imgui/gl/UiGL.h"
#include "ui/imgui/menu/MenuItems.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiCommon.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiSound.h"
#include "ui/imgui/panel/UiState.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/player/MiniPlayer.h"
#include "ui/imgui/theme/ThemeStyle.h"

#include "imgui.h"
#include "imgui_impl_opengl3.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace PopupMenu {

    namespace {
        constexpr GLenum FRAMEBUFFER_BINDING = 0x8CA6;
        constexpr GLenum SCISSOR_TEST = 0x0C11;
        constexpr GLenum BGRA = 0x80E1;
        constexpr const wchar_t* CLASS_NAME = L"BMusicPopupMenu";

        constexpr float ROW_H = 32.0f;
        constexpr float SEPARATOR_H = 9.0f;
        constexpr float PAD_Y = 5.0f;
        constexpr float RADIUS = 14.0f;
        constexpr float SHADOW_PAD = 24.0f;
        constexpr float SUB_GAP = 4.0f;
        constexpr float WORK_MARGIN = 8.0f;
        constexpr float MAX_WIDTH = 280.0f;
        constexpr float SCROLLBAR_RESERVE = 10.0f;

        struct Rect {
            float x = 0.0f;
            float y = 0.0f;
            float w = 0.0f;
            float h = 0.0f;

            bool empty() const {
                return w <= 0.0f || h <= 0.0f;
            }

            bool contains(float px, float py) const {
                return !empty() && px >= x && px <= x + w && py >= y && py <= y + h;
            }
        };

        struct ScrollLane {
            float target = 0.0f;
            float shown = 0.0f;
        };

        HWND window = nullptr;
        HWND host = nullptr;
        bool visible = false;
        bool opened = false;
        float openAlpha = 0.0f;
        float childAlpha = 0.0f;
        float activeScale = 1.0f;
        float minMenuW = 152.0f;
        POINT anchor = {0, 0};
        std::function<MenuItems()> builder;
        int openChild = -1;
        ScrollLane parentScroll;
        ScrollLane childScroll;

        Rect parentScreen;
        Rect childScreen;
        int winX = 0;
        int winY = 0;
        int winW = 0;
        int winH = 0;

        bool handCursor = false;
        bool pressedInside = false;
        bool pendingClick = false;
        float pendingWheel = 0.0f;
        bool prevLeft = false;
        bool prevRight = false;
        bool prevMiddle = false;

        HDC memory = nullptr;
        HBITMAP bitmap = nullptr;
        HGDIOBJ previousBitmap = nullptr;
        void* bits = nullptr;
        int surfaceW = 0;
        int surfaceH = 0;

        GLuint texture = 0;
        GLuint framebuffer = 0;
        int targetW = 0;
        int targetH = 0;
        std::vector<unsigned char> pixels;
        ImDrawList* drawList = nullptr;

        float itemHeight(MenuItem& item) {
            return item.itemSeparator() ? SEPARATOR_H : ROW_H;
        }

        float contentHeightOf(const MenuItems& items) {
            float total = 0.0f;
            for (const auto& item : items) {
                if (item != nullptr) {
                    total += itemHeight(*item);
                }
            }
            return total;
        }

        float measureWidth(const MenuItems& items, float floorW, float maxH) {
            float widest = floorW;
            for (const auto& item : items) {
                if (item == nullptr || item->itemSeparator()) {
                    continue;
                }
                widest = std::max(widest,
                                  UiFont::width(item->itemText(), UiFont::MEDIUM, UiWidgets::TEXT_CONTROL) + 60.0f +
                                          item->itemTrailWidth());
            }
            if (contentHeightOf(items) + PAD_Y * 2.0f > maxH + 0.5f) {
                widest += SCROLLBAR_RESERVE;
            }
            return std::clamp(widest, floorW, MAX_WIDTH);
        }

        LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            switch (msg) {
                case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
                case WM_SETCURSOR:
                    if (LOWORD(lp) == HTCLIENT) {
                        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(handCursor ? IDC_HAND : IDC_ARROW)));
                        return TRUE;
                    }
                    break;
                case WM_LBUTTONDOWN: pressedInside = true; return 0;
                case WM_LBUTTONUP:
                    if (pressedInside) {
                        pressedInside = false;
                        pendingClick = true;
                    }
                    return 0;
                case WM_MOUSEWHEEL: pendingWheel += (float) GET_WHEEL_DELTA_WPARAM(wp) / (float) WHEEL_DELTA; return 0;
                case WM_RBUTTONDOWN:
                case WM_RBUTTONUP: return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        bool ensureWindow() {
            if (window != nullptr) {
                return true;
            }
            HINSTANCE instance = GetModuleHandleW(nullptr);
            WNDCLASSEXW cls = {};
            cls.cbSize = sizeof(cls);
            cls.lpfnWndProc = proc;
            cls.hInstance = instance;
            cls.lpszClassName = CLASS_NAME;
            RegisterClassExW(&cls);
            window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CLASS_NAME,
                                     L"B Music Menu", WS_POPUP, 0, 0, 1, 1, host, nullptr, instance, nullptr);
            return window != nullptr;
        }

        bool ensureSurface(int w, int h) {
            if (memory != nullptr && surfaceW == w && surfaceH == h) {
                return true;
            }
            if (memory == nullptr) {
                HDC screen = GetDC(nullptr);
                memory = CreateCompatibleDC(screen);
                ReleaseDC(nullptr, screen);
                if (memory == nullptr) {
                    return false;
                }
            }
            if (bitmap != nullptr) {
                SelectObject(memory, previousBitmap);
                DeleteObject(bitmap);
                bitmap = nullptr;
                previousBitmap = nullptr;
                bits = nullptr;
            }
            BITMAPINFO info = {};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = w;
            info.bmiHeader.biHeight = -h;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (bitmap == nullptr || bits == nullptr) {
                return false;
            }
            previousBitmap = SelectObject(memory, bitmap);
            surfaceW = w;
            surfaceH = h;
            return true;
        }

        bool ensureTarget(int w, int h) {
            if (framebuffer != 0 && targetW == w && targetH == h) {
                return true;
            }
            if (texture == 0) {
                UiGL::GenTextures(1, &texture);
            }
            if (framebuffer == 0) {
                UiGL::GenFramebuffers(1, &framebuffer);
            }
            GLint bound = 0;
            UiGL::GetIntegerv(UGL_TEXTURE_BINDING_2D, &bound);
            UiGL::BindTexture(UGL_TEXTURE_2D, texture);
            UiGL::TexParameteri(UGL_TEXTURE_2D, UGL_TEXTURE_MIN_FILTER, UGL_LINEAR);
            UiGL::TexParameteri(UGL_TEXTURE_2D, UGL_TEXTURE_MAG_FILTER, UGL_LINEAR);
            UiGL::TexImage2D(UGL_TEXTURE_2D, 0, UGL_RGBA8, w, h, 0, UGL_RGBA, UGL_UNSIGNED_BYTE, nullptr);
            UiGL::BindTexture(UGL_TEXTURE_2D, (GLuint) bound);
            GLint previousTarget = 0;
            UiGL::GetIntegerv(FRAMEBUFFER_BINDING, &previousTarget);
            UiGL::BindFramebuffer(UGL_FRAMEBUFFER, framebuffer);
            UiGL::FramebufferTexture2D(UGL_FRAMEBUFFER, UGL_COLOR_ATTACHMENT0, UGL_TEXTURE_2D, texture, 0);
            bool complete = UiGL::CheckFramebufferStatus(UGL_FRAMEBUFFER) == UGL_FRAMEBUFFER_COMPLETE;
            UiGL::BindFramebuffer(UGL_FRAMEBUFFER, (GLuint) previousTarget);
            targetW = w;
            targetH = h;
            return complete;
        }

        void hideWindow() {
            if (window != nullptr && visible) {
                ShowWindow(window, SW_HIDE);
            }
            visible = false;
            handCursor = false;
            pressedInside = false;
            pendingClick = false;
            pendingWheel = 0.0f;
            parentScreen = Rect();
            childScreen = Rect();
        }

        void renderToLayered(int w, int h) {
            if (!ensureTarget(w, h) || !ensureSurface(w, h)) {
                return;
            }
            ImDrawData data;
            data.Valid = true;
            data.DisplayPos = ImVec2(0.0f, 0.0f);
            data.DisplaySize = ImVec2((float) w, (float) h);
            data.FramebufferScale = ImVec2(1.0f, 1.0f);
            ImFontAtlas* atlas = ImGui::GetIO().Fonts;
            data.Textures = atlas != nullptr ? &atlas->TexList : &ImGui::GetPlatformIO().Textures;
            data.AddDrawList(drawList);

            GLint previousTarget = 0;
            GLint viewport[4] = {0, 0, 0, 0};
            UiGL::GetIntegerv(FRAMEBUFFER_BINDING, &previousTarget);
            UiGL::GetIntegerv(UGL_VIEWPORT, viewport);
            UiGL::BindFramebuffer(UGL_FRAMEBUFFER, framebuffer);
            UiGL::Viewport(0, 0, w, h);
            UiGL::Disable(SCISSOR_TEST);
            UiGL::ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            UiGL::Clear(UGL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(&data);
            pixels.resize((size_t) w * (size_t) h * 4);
            UiGL::PixelStorei(UGL_PACK_ALIGNMENT, 4);
            UiGL::ReadPixels(0, 0, w, h, BGRA, UGL_UNSIGNED_BYTE, pixels.data());
            UiGL::BindFramebuffer(UGL_FRAMEBUFFER, (GLuint) previousTarget);
            UiGL::Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);

            unsigned char* out = (unsigned char*) bits;
            size_t stride = (size_t) w * 4;
            for (int y = 0; y < h; y++) {
                const unsigned char* src = pixels.data() + (size_t) (h - 1 - y) * stride;
                unsigned char* dst = out + (size_t) y * stride;
                for (int x = 0; x < w; x++) {
                    unsigned char a = src[3];
                    dst[0] = std::min(a, src[0]);
                    dst[1] = std::min(a, src[1]);
                    dst[2] = std::min(a, src[2]);
                    dst[3] = a;
                    src += 4;
                    dst += 4;
                }
            }

            POINT position = {winX, winY};
            SIZE size = {w, h};
            POINT source = {0, 0};
            BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            HDC screen = GetDC(nullptr);
            UpdateLayeredWindow(window, screen, &position, &size, memory, &source, 0, &blend, ULW_ALPHA);
            ReleaseDC(nullptr, screen);
            if (!visible) {
                ShowWindow(window, SW_SHOWNOACTIVATE);
                SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                visible = true;
            }
        }

        void drawMenuCard(const std::string& scope, const MenuItems& items, const Rect& box, ScrollLane& scroll,
                          float mx, float my, bool allowHover, bool clicked, int activeRow, int* nextChild,
                          std::shared_ptr<MenuItem>& triggered) {
            uint32_t shadowCol = UiRender::color(0, 0, 0, UiTheme::isLight() ? 42 : 96);
            UiRender::shadow(box.x, box.y, box.w, box.h, RADIUS, 12.0f, 4.0f, shadowCol);
            uint32_t fill = (UiTheme::menu() & 0x00FFFFFFu) | (UiTheme::isLight() ? 0xFA000000u : 0xF5000000u);
            UiRender::roundRect(box.x, box.y, box.w, box.h, RADIUS, fill);
            uint32_t outlineCol =
                    UiTheme::isLight() ? UiRender::color(0, 0, 0, 22) : UiRender::color(255, 255, 255, 24);
            UiRender::outline(box.x, box.y, box.w, box.h, RADIUS, outlineCol, 0xF, 0.75f);

            float viewTop = box.y + PAD_Y;
            float viewH = std::max(0.0f, box.h - PAD_Y * 2.0f);
            float viewBottom = viewTop + viewH;
            float totalH = contentHeightOf(items);
            float limit = std::max(0.0f, totalH - viewH);
            bool scrollable = limit > 0.5f;
            scroll.target = std::clamp(scroll.target, 0.0f, limit);
            scroll.shown = std::clamp(UiRender::approach(scroll.shown, scroll.target, 18.0f), 0.0f, limit);
            float scrollOffset = UiRender::snapLayout(scroll.shown);
            float listW = scrollable ? box.w - SCROLLBAR_RESERVE : box.w;
            bool inView = !scrollable || (my >= viewTop && my <= viewBottom);

            if (scrollable) {
                UiRender::scissor(box.x, viewTop, box.w, viewH);
            }
            float nextY = viewTop - scrollOffset;
            for (size_t index = 0; index < items.size(); index++) {
                if (items[index] == nullptr) {
                    continue;
                }
                int i = (int) index;
                MenuItem& item = *items[index];
                float h = itemHeight(item);
                float ry = nextY;
                nextY += h;
                if (ry + h <= viewTop || ry >= viewBottom) {
                    item.itemIdle();
                    continue;
                }
                if (item.itemSeparator()) {
                    UiRender::hLine(box.x + 10.0f, box.x + listW - 10.0f, ry + SEPARATOR_H * 0.5f, UiTheme::divider());
                    item.place(box.x, ry, listW, SEPARATOR_H);
                    continue;
                }
                item.place(box.x, ry, listW, ROW_H);
                bool enabled = item.itemEnabled();
                bool rowHover = allowHover && enabled && inView && mx >= box.x && mx <= box.x + listW && my >= ry &&
                        my <= ry + ROW_H;
                bool hasChildren = !item.itemChildren().empty();
                if (!rowHover) {
                    item.itemIdle();
                } else {
                    handCursor = true;
                    if (nextChild != nullptr && *nextChild != i) {
                        *nextChild = hasChildren ? i : -1;
                        childScroll = ScrollLane();
                        childAlpha = 0.0f;
                    }
                }
                UiWidgets::menuRowHover(scope + "#row" + std::to_string(i), box.x, ry, listW, ROW_H,
                                        rowHover || activeRow == i);
                bool danger = item.itemDanger();
                uint32_t tint = !enabled ? UiTheme::textFaint() : danger ? UiTheme::danger() : UiTheme::textPrimary();
                uint32_t iconTint = !enabled ? UiTheme::textFaint()
                        : danger             ? UiTheme::dangerSoft()
                                             : UiTheme::textMuted();
                float textX = box.x + 38.0f;
                if (!item.itemIcon(box.x + 22.0f, ry + 16.0f,
                                   enabled ? UiTheme::textPrimary() : UiTheme::textFaint())) {
                    if (ThemeStyle::icons()) {
                        UiWidgets::iconBeside(Ui::glyph(item.itemGlyph()), box.x + 22.0f, item.itemText(),
                                              UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, ry, ROW_H, iconTint, 11.0f);
                    } else {
                        textX = box.x + 14.0f;
                    }
                }
                float textRoom = std::max(0.0f, box.x + listW - textX - 14.0f - item.itemTrailWidth());
                UiRender::textY(UiFont::fitEnd(item.itemText(), UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, textRoom),
                                textX, ry, ROW_H, tint, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
                item.itemTrail(rowHover);
                if (rowHover && clicked) {
                    if (hasChildren && nextChild != nullptr) {
                        UiSound::request(UiSound::TICK);
                        *nextChild = i;
                    } else {
                        UiSound::request(danger ? UiSound::RELEASE : UiSound::forLabel(item.itemText()));
                        triggered = items[index];
                    }
                }
            }
            if (scrollable) {
                UiRender::unscissor();
                float thumbH = std::max(24.0f, viewH * viewH / std::max(1.0f, totalH));
                float thumbY = viewTop + 2.0f + (scroll.shown / limit) * std::max(0.0f, viewH - 4.0f - thumbH);
                UiRender::roundRect(box.x + box.w - 6.0f, thumbY, 3.0f, thumbH, 1.5f, UiTheme::textFaint());
            }
        }
    }

    void open(void* hostWindow, std::function<MenuItems()> nextBuilder, float minWidth) {
        if (!nextBuilder) {
            return;
        }
        host = static_cast<HWND>(hostWindow);
        builder = std::move(nextBuilder);
        minMenuW = std::max(120.0f, minWidth);
        GetCursorPos(&anchor);
        openChild = -1;
        parentScroll = ScrollLane();
        childScroll = ScrollLane();
        childAlpha = 0.0f;
        openAlpha = 0.0f;
        opened = true;
        pressedInside = false;
        pendingClick = false;
        pendingWheel = 0.0f;
        prevLeft = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        prevRight = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        prevMiddle = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        ActionMenuItem::resetConfirmation();
    }

    void close() {
        if (!opened) {
            return;
        }
        opened = false;
        openChild = -1;
        pressedInside = false;
        pendingClick = false;
        pendingWheel = 0.0f;
        ActionMenuItem::resetConfirmation();
    }

    bool active() {
        return opened || visible || openAlpha > 0.01f;
    }

    bool coversCursor() {
        if (!opened || !visible) {
            return false;
        }
        POINT pt = {};
        if (!GetCursorPos(&pt)) {
            return false;
        }
        float sx = (float) pt.x;
        float sy = (float) pt.y;
        return parentScreen.contains(sx, sy) || childScreen.contains(sx, sy);
    }

    void frame(float scale) {
        if (!active()) {
            return;
        }
        activeScale = std::max(0.5f, scale);

        POINT cursorPt = {};
        GetCursorPos(&cursorPt);
        float cursorX = (float) cursorPt.x;
        float cursorY = (float) cursorPt.y;

        bool leftNow = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool rightNow = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        bool midNow = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        bool outsidePress = visible &&
                ((!prevLeft && leftNow) || (!prevRight && rightNow) || (!prevMiddle && midNow)) &&
                !parentScreen.contains(cursorX, cursorY) && !childScreen.contains(cursorX, cursorY);
        prevLeft = leftNow;
        prevRight = rightNow;
        prevMiddle = midNow;

        if (opened) {
            HWND fg = GetForegroundWindow();
            bool lostFocus = fg != nullptr && fg != host && fg != window;
            bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            bool hostGone = host == nullptr || !IsWindow(host) || !IsWindowVisible(host) || IsIconic(host);
            if (!MiniPlayer::active() || hostGone || lostFocus || esc || outsidePress) {
                close();
            }
        }

        openAlpha = UiRender::approach(openAlpha, opened ? 1.0f : 0.0f, 20.0f);
        if (!opened && openAlpha < 0.01f) {
            openAlpha = 0.0f;
            builder = nullptr;
            hideWindow();
            return;
        }
        if (!builder) {
            close();
            hideWindow();
            return;
        }

        MenuItems items = builder();
        if (items.empty()) {
            close();
            hideWindow();
            return;
        }

        if (!ensureWindow()) {
            close();
            return;
        }

        HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info = {};
        info.cbSize = sizeof(info);
        RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (GetMonitorInfoW(monitor, &info)) {
            work = info.rcWork;
        }

        ImGuiIO& io = ImGui::GetIO();
        ImVec2 savedSize = io.DisplaySize;
        ImVec2 savedFramebuffer = io.DisplayFramebufferScale;
        float savedUi = UiRender::uiScale;
        float savedAlpha = UiRender::alphaMul;
        float savedX = UiRender::offsetX;
        float savedY = UiRender::offsetY;
        float savedFactor = UiRender::scaleFactor;
        float savedPivotX = UiRender::pivotX;
        float savedPivotY = UiRender::pivotY;

        UiRender::reset();
        UiRender::uiScale = activeScale / (float) UiRender::guiScale();
        UiFont::setFlat(true);

        float maxLogicalH =
                std::max(ROW_H + PAD_Y * 2.0f, (float) (work.bottom - work.top) / activeScale - WORK_MARGIN * 2.0f);
        float parentW = measureWidth(items, minMenuW, maxLogicalH);
        float parentH = std::min(contentHeightOf(items) + PAD_Y * 2.0f, maxLogicalH);
        float marginPx = WORK_MARGIN * activeScale;
        float pPxW = parentW * activeScale;
        float pPxH = parentH * activeScale;
        float pLeft = (float) anchor.x;
        float pTop = (float) anchor.y;
        if (pLeft + pPxW > (float) work.right - marginPx) {
            pLeft = (float) anchor.x - pPxW;
        }
        if (pTop + pPxH > (float) work.bottom - marginPx) {
            pTop = (float) anchor.y - pPxH;
        }
        pLeft = std::clamp(pLeft, (float) work.left + marginPx,
                           std::max((float) work.left + marginPx, (float) work.right - marginPx - pPxW));
        pTop = std::clamp(pTop, (float) work.top + marginPx,
                          std::max((float) work.top + marginPx, (float) work.bottom - marginPx - pPxH));
        parentScreen = {std::round(pLeft), std::round(pTop), pPxW, pPxH};

        MenuItems childItems;
        if (openChild >= 0 && openChild < (int) items.size() && items[(size_t) openChild] != nullptr) {
            childItems = items[(size_t) openChild]->itemChildren();
        }
        if (childItems.empty()) {
            openChild = -1;
            childScreen = Rect();
            childAlpha = 0.0f;
        } else {
            childAlpha = UiRender::approach(childAlpha, 1.0f, 18.0f);
            float childW = measureWidth(childItems, 128.0f, maxLogicalH);
            float childH = std::min(contentHeightOf(childItems) + PAD_Y * 2.0f, maxLogicalH);
            float cPxW = childW * activeScale;
            float cPxH = childH * activeScale;
            float gapPx = SUB_GAP * activeScale;
            float rowOffset = 0.0f;
            for (int i = 0; i < openChild && i < (int) items.size(); i++) {
                if (items[(size_t) i] != nullptr) {
                    rowOffset += itemHeight(*items[(size_t) i]);
                }
            }
            float cLeft = parentScreen.x + parentScreen.w + gapPx;
            if (cLeft + cPxW > (float) work.right - marginPx) {
                cLeft = parentScreen.x - gapPx - cPxW;
            }
            cLeft = std::clamp(cLeft, (float) work.left + marginPx,
                               std::max((float) work.left + marginPx, (float) work.right - marginPx - cPxW));
            float cTop = parentScreen.y + (PAD_Y + rowOffset - parentScroll.shown - PAD_Y) * activeScale;
            cTop = std::clamp(cTop, (float) work.top + marginPx,
                              std::max((float) work.top + marginPx, (float) work.bottom - marginPx - cPxH));
            childScreen = {std::round(cLeft), std::round(cTop), cPxW, cPxH};
        }

        float padPx = std::ceil(SHADOW_PAD * activeScale);
        float minX = parentScreen.x;
        float minY = parentScreen.y;
        float maxX = parentScreen.x + parentScreen.w;
        float maxY = parentScreen.y + parentScreen.h;
        if (!childScreen.empty()) {
            minX = std::min(minX, childScreen.x);
            minY = std::min(minY, childScreen.y);
            maxX = std::max(maxX, childScreen.x + childScreen.w);
            maxY = std::max(maxY, childScreen.y + childScreen.h);
        }
        winX = (int) std::floor(minX - padPx);
        winY = (int) std::floor(minY - padPx);
        winW = std::max(1, (int) std::ceil(maxX + padPx) - winX);
        winH = std::max(1, (int) std::ceil(maxY + padPx) - winY);

        if (pendingWheel != 0.0f) {
            if (!childScreen.empty() && childScreen.contains(cursorX, cursorY)) {
                childScroll.target -= pendingWheel * ROW_H * 1.5f;
            } else if (parentScreen.contains(cursorX, cursorY)) {
                parentScroll.target -= pendingWheel * ROW_H * 1.5f;
            }
            pendingWheel = 0.0f;
        }

        float eased = 1.0f - std::pow(1.0f - openAlpha, 3.0f);
        float slideY = (1.0f - eased) * -4.0f;
        Rect parentLocal = {(parentScreen.x - (float) winX) / activeScale,
                            (parentScreen.y - (float) winY) / activeScale + slideY, parentScreen.w / activeScale,
                            parentScreen.h / activeScale};
        Rect childLocal;
        if (!childScreen.empty()) {
            childLocal = {(childScreen.x - (float) winX) / activeScale,
                          (childScreen.y - (float) winY) / activeScale + slideY, childScreen.w / activeScale,
                          childScreen.h / activeScale};
        }

        float localMouseX = (cursorX - (float) winX) / activeScale;
        float localMouseY = (cursorY - (float) winY) / activeScale;
        bool overChild = !childLocal.empty() && childLocal.contains(localMouseX, localMouseY);
        bool clicked = pendingClick;
        pendingClick = false;
        handCursor = false;

        if (drawList == nullptr) {
            drawList = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
        }
        io.DisplaySize = ImVec2((float) winW, (float) winH);
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        drawList->_ResetForNewFrame();
        drawList->Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex |
                ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AllowVtxOffset;
        drawList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2((float) winW, (float) winH));
        drawList->PushTexture(ImGui::GetIO().Fonts->TexRef);

        UiRender::reset();
        UiRender::uiScale = activeScale / (float) UiRender::guiScale();
        UiRender::alphaMul = eased;
        UiRender::begin(drawList);
        UiFont::setShift(0.0f);

        std::shared_ptr<MenuItem> triggered;
        int nextChild = openChild;
        drawMenuCard("popupMenu", items, parentLocal, parentScroll, localMouseX, localMouseY, opened && !overChild,
                     opened && clicked && !overChild, openChild, &nextChild, triggered);
        openChild = nextChild;
        if (!childItems.empty() && !childLocal.empty()) {
            UiRender::alphaMul = eased * childAlpha;
            drawMenuCard("popupMenu#child", childItems, childLocal, childScroll, localMouseX, localMouseY, opened,
                         opened && clicked && overChild, -1, nullptr, triggered);
        }

        UiRender::end();
        UiFont::setShift(0.0f);
        UiFont::setFlat(false);

        io.DisplaySize = savedSize;
        io.DisplayFramebufferScale = savedFramebuffer;
        UiRender::uiScale = savedUi;
        UiRender::alphaMul = savedAlpha;
        UiRender::offsetX = savedX;
        UiRender::offsetY = savedY;
        UiRender::scaleFactor = savedFactor;
        UiRender::pivotX = savedPivotX;
        UiRender::pivotY = savedPivotY;

        renderToLayered(winW, winH);

        if (triggered != nullptr) {
            triggered->itemRun();
        }
    }

    void shutdown() {
        close();
        hideWindow();
        builder = nullptr;
        if (framebuffer != 0) {
            UiGL::DeleteFramebuffers(1, &framebuffer);
            framebuffer = 0;
        }
        if (texture != 0) {
            UiGL::DeleteTextures(1, &texture);
            texture = 0;
        }
        if (drawList != nullptr) {
            IM_DELETE(drawList);
            drawList = nullptr;
        }
        if (bitmap != nullptr) {
            SelectObject(memory, previousBitmap);
            DeleteObject(bitmap);
            bitmap = nullptr;
            previousBitmap = nullptr;
            bits = nullptr;
        }
        if (memory != nullptr) {
            DeleteDC(memory);
            memory = nullptr;
        }
        if (window != nullptr) {
            DestroyWindow(window);
            window = nullptr;
        }
        surfaceW = 0;
        surfaceH = 0;
        targetW = 0;
        targetH = 0;
    }
}
#else
namespace PopupMenu {
    void open(void*, std::function<MenuItems()>, float) {}
    void close() {}
    bool active() {
        return false;
    }
    bool coversCursor() {
        return false;
    }
    void frame(float) {}
    void shutdown() {}
}
#endif
