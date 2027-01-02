#include "ui/imgui/screens/lyrics/LyricSurface.h"

#if defined(_WIN32)
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "imgui_impl_opengl3.h"

bool LyricSurface::resize(int w, int h, bool bottomUp) {
    if (bitmap && surfaceW == w && surfaceH == h) {
        return true;
    }
    if (!memory) {
        memory = CreateCompatibleDC(nullptr);
        if (!memory) {
            return false;
        }
    }
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = bottomUp ? h : -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    HBITMAP next = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!next) {
        return false;
    }
    if (!texture) {
        UiGL::GenTextures(1, &texture);
        UiGL::GenFramebuffers(1, &framebuffer);
    }
    GLint bound = 0, previous = 0;
    UiGL::GetIntegerv(UGL_TEXTURE_BINDING_2D, &bound);
    UiGL::BindTexture(UGL_TEXTURE_2D, texture);
    UiGL::TexParameteri(UGL_TEXTURE_2D, UGL_TEXTURE_MIN_FILTER, UGL_LINEAR);
    UiGL::TexImage2D(UGL_TEXTURE_2D, 0, UGL_RGBA8, w, h, 0, UGL_RGBA, UGL_UNSIGNED_BYTE, nullptr);
    UiGL::BindTexture(UGL_TEXTURE_2D, (GLuint) bound);
    UiGL::GetIntegerv(UGL_DRAW_FRAMEBUFFER_BINDING, &previous);
    UiGL::BindFramebuffer(UGL_DRAW_FRAMEBUFFER, framebuffer);
    UiGL::FramebufferTexture2D(UGL_DRAW_FRAMEBUFFER, UGL_COLOR_ATTACHMENT0, UGL_TEXTURE_2D, texture, 0);
    bool complete = UiGL::CheckFramebufferStatus(UGL_DRAW_FRAMEBUFFER) == UGL_FRAMEBUFFER_COMPLETE;
    UiGL::BindFramebuffer(UGL_DRAW_FRAMEBUFFER, (GLuint) previous);
    HGDIOBJ old = complete ? SelectObject(memory, next) : nullptr;
    if (!old) {
        DeleteObject(next);
        surfaceW = surfaceH = 0;
        return false;
    }
    if (bitmap) {
        DeleteObject(bitmap);
    } else {
        oldBitmap = old;
    }
    bitmap = next;
    bits = data;
    surfaceW = w;
    surfaceH = h;
    return true;
}

void LyricSurface::prepare(ImDrawList*& list) const {
    if (list == nullptr) {
        list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
    }
    list->_ResetForNewFrame();
    list->Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex |
            ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AllowVtxOffset;
    list->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2((float) surfaceW, (float) surfaceH));
    list->PushTexture(ImGui::GetIO().Fonts->TexRef);
}

void LyricSurface::render(ImDrawList* list, std::vector<unsigned char>& out) const {
    out.resize((size_t) surfaceW * surfaceH * 4);
    read(list, out.data());
}

void LyricSurface::render(ImDrawList* list) const {
    read(list, bits);
}

void LyricSurface::read(ImDrawList* list, void* dest) const {
    constexpr GLenum BGRA = 0x80E1;
    const int w = surfaceW, h = surfaceH;
    ImDrawData data;
    data.Valid = true;
    data.DisplayPos = ImVec2(0.0f, 0.0f);
    data.DisplaySize = ImVec2((float) w, (float) h);
    data.FramebufferScale = ImVec2(1.0f, 1.0f);
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    data.Textures = atlas != nullptr ? &atlas->TexList : &ImGui::GetPlatformIO().Textures;
    data.AddDrawList(list);
    GLint previousTarget = 0, previousRead = 0, alignment = 0;
    bool scissor = UiGL::IsEnabled(UGL_SCISSOR_TEST);
    UiGL::GetIntegerv(UGL_READ_FRAMEBUFFER_BINDING, &previousRead);
    UiGL::GetIntegerv(UGL_PACK_ALIGNMENT, &alignment);
    GLint viewport[4] = {0, 0, 0, 0};
    UiGL::GetIntegerv(UGL_DRAW_FRAMEBUFFER_BINDING, &previousTarget);
    UiGL::GetIntegerv(UGL_VIEWPORT, viewport);
    UiGL::BindFramebuffer(UGL_FRAMEBUFFER, framebuffer);
    UiGL::Viewport(0, 0, w, h);
    UiGL::Disable(UGL_SCISSOR_TEST);
    UiGL::ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    UiGL::Clear(UGL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(&data);
    UiGL::PixelStorei(UGL_PACK_ALIGNMENT, 4);
    UiGL::ReadPixels(0, 0, w, h, BGRA, UGL_UNSIGNED_BYTE, dest);
    UiGL::PixelStorei(UGL_PACK_ALIGNMENT, alignment);
    if (scissor) {
        UiGL::Enable(UGL_SCISSOR_TEST);
    }
    UiGL::BindFramebuffer(UGL_READ_FRAMEBUFFER, (GLuint) previousRead);
    UiGL::BindFramebuffer(UGL_DRAW_FRAMEBUFFER, (GLuint) previousTarget);
    UiGL::Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

bool LyricSurface::present(HWND window, int x, int y) const {
    POINT position = {x, y};
    SIZE size = {surfaceW, surfaceH};
    POINT source = {};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    return UpdateLayeredWindow(window, nullptr, &position, &size, memory, &source, 0, &blend, ULW_ALPHA) != 0;
}

void LyricSurface::release() {
    if (bitmap != nullptr) {
        SelectObject(memory, oldBitmap);
        DeleteObject(bitmap);
        bitmap = nullptr;
    }
    if (memory != nullptr) {
        DeleteDC(memory);
        memory = nullptr;
    }
    if (framebuffer != 0) {
        UiGL::DeleteFramebuffers(1, &framebuffer);
        framebuffer = 0;
    }
    if (texture != 0) {
        UiGL::DeleteTextures(1, &texture);
        texture = 0;
    }
    surfaceW = surfaceH = 0;
    bits = nullptr;
}

LyricCanvas::LyricCanvas(int w, int h, float scale) {
    ImGuiIO& io = ImGui::GetIO();
    savedSize = io.DisplaySize;
    savedFramebuffer = io.DisplayFramebufferScale;
    savedUi = UiRender::uiScale;
    savedAlpha = UiRender::alphaMul;
    savedX = UiRender::offsetX;
    savedY = UiRender::offsetY;
    savedFactor = UiRender::scaleFactor;
    savedPivotX = UiRender::pivotX;
    savedPivotY = UiRender::pivotY;
    io.DisplaySize = ImVec2((float) w, (float) h);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    UiRender::reset();
    UiRender::uiScale = scale / (float) UiRender::guiScale();
    UiFont::setFlat(true);
}

LyricCanvas::~LyricCanvas() {
    ImGuiIO& io = ImGui::GetIO();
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
}
#endif
