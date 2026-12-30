#pragma once

#if defined(_WIN32)
#include "ui/imgui/gl/UiGL.h"
#include "imgui.h"

#include <vector>

class LyricSurface {
public:
    bool resize(int w, int h, bool bottomUp = false);
    void prepare(ImDrawList*& list) const;
    void render(ImDrawList* list, std::vector<unsigned char>& out) const;
    void render(ImDrawList* list) const;
    bool present(HWND window, int x, int y) const;
    unsigned char* pixels() const { return static_cast<unsigned char*>(bits); }
    void release();

private:
    void read(ImDrawList* list, void* dest) const;
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    void* bits = nullptr;
    int surfaceW = 0;
    int surfaceH = 0;
    GLuint texture = 0;
    GLuint framebuffer = 0;
};

class LyricCanvas {
public:
    LyricCanvas(int w, int h, float scale);
    ~LyricCanvas();

private:
    ImVec2 savedSize, savedFramebuffer;
    float savedUi, savedAlpha, savedX, savedY, savedFactor, savedPivotX, savedPivotY;
};
#endif
