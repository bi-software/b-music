#include "UiPageTransition.h"
#include "NewUi.h"
#include "UiRender.h"
#include "UiState.h"
#include "../theme/ThemeStyle.h"

#include <algorithm>
#include <cmath>

PageTransition::PageTransition(int page) : page(page), mix(1.0f), savedAlpha(1.0f), savedOffsetX(0.0f) {}

bool PageTransition::go(int next) {
    if (next == page) {
        return false;
    }
    page = next;
    mix = 0.0f;
    warmup = 2;
    NewUi::closeAllOverlays();
    return true;
}

void PageTransition::begin() {
    if (!ThemeStyle::animations()) {
        mix = 1.0f;
        warmup = 0;
    } else if (warmup == 2) {
        warmup = 1;
        mix = 0.06f;
        UiState::keepAnimating();
    } else {
        float dt = UiRender::deltaTime();
        if (warmup == 1) {
            warmup = 0;
            dt = std::min(dt, 1.0f / 60.0f);
        }
        mix = UiRender::lerp(mix, 1.0f, 1.0f - (float) std::exp(-15.0f * dt));
        if (mix > 0.9995f) {
            mix = 1.0f;
        } else {
            UiState::keepAnimating();
        }
    }
    float eased = 1.0f - (float) std::pow(1.0f - mix, 3.0);
    float pixel = UiRender::pixelScale();
    savedAlpha = UiRender::alphaMul;
    savedOffsetX = UiRender::offsetX;
    UiRender::alphaMul = savedAlpha * mix;
    UiRender::offsetX = savedOffsetX + std::round(9.0f * (1.0f - eased) * UiRender::uiScale * pixel) / pixel;
}

void PageTransition::end() {
    UiRender::alphaMul = savedAlpha;
    UiRender::offsetX = savedOffsetX;
}
