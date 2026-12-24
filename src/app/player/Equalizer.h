#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Equalizer {
    struct Settings {
        bool enabled = false;
        int bands = 10;
        float preamp = 0;
        std::array<float, 20> gain{};
        bool operator==(const Settings&) const = default;
    };

    inline double frequency(int bands, int i) {
        static constexpr double centers[][20] = {
            {60, 250, 1000, 4000, 16000},
            {31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000},
            {25, 40, 63, 100, 160, 250, 400, 630, 1000, 1600, 2500, 4000, 6300, 10000, 16000},
            {25, 35, 50, 70, 100, 140, 200, 280, 400, 560, 800, 1100, 1600, 2200, 3200, 4500, 6300, 9000, 12500, 18000}
        };
        return centers[bands / 5 - 1][i];
    }

    inline void resize(Settings& s, int bands) {
        if (s.bands == bands) return;
        auto old = s;
        s.bands = bands;
        s.gain.fill(0);
        for (int i = 0; i < bands; ++i) {
            double f = frequency(bands, i);
            int j = 1;
            while (j < old.bands - 1 && frequency(old.bands, j) < f) ++j;
            double low = frequency(old.bands, j - 1);
            double t = std::log(f / low) / std::log(frequency(old.bands, j) / low);
            s.gain[i] = std::lerp(old.gain[j - 1], old.gain[j], (float) std::clamp(t, 0.0, 1.0));
        }
    }

    class Processor {
        struct Peak {
            double b0, b1, b2, a2;
            double z1[2]{}, z2[2]{};

            double apply(double x, int ch) {
                double y = b0 * x + z1[ch];
                z1[ch] = b1 * (x - y) + z2[ch];
                z2[ch] = b2 * x - a2 * y;
                return y;
            }
        };

        struct Bank {
            Settings settings;
            std::array<Peak, 20> peaks{};
            int count = 0;
            double scale = 1;

            void setup(const Settings& s, int rate) {
                settings = s;
                count = 0;
                scale = s.enabled ? std::pow(10.0, s.preamp / 20.0) : 1;
                if (!s.enabled) return;
                for (int i = 0; i < s.bands; ++i) {
                    double f = frequency(s.bands, i);
                    if (s.gain[i] == 0 || f >= rate * 0.49) continue;
                    double w = 2 * std::numbers::pi * f / rate;
                    double a = std::pow(10.0, s.gain[i] / 40.0);
                    double alpha = std::sin(w) * std::sinh(std::log(2.0) * 5.0 / s.bands);
                    double inv = 1.0 / (1 + alpha / a);
                    peaks[count++] = {(1 + alpha * a) * inv, -2 * std::cos(w) * inv,
                                      (1 - alpha * a) * inv, (1 - alpha / a) * inv};
                }
            }

            double sample(double x, int ch) {
                x *= scale;
                for (int i = 0; i < count; ++i) x = peaks[i].apply(x, ch);
                return x;
            }
        };

        Bank banks[2];
        int rate = 0, active = 0, remaining = 0, length = 1;
        double limiter = 1, recovery = 0;

    public:
        void reset() { rate = 0; }

        void process(float* stereo, int frames, int hz, const Settings& desired) {
            if (hz <= 0 || frames <= 0) return;
            if (rate != hz) {
                rate = hz;
                remaining = 0;
                length = std::max(1, hz / 50);
                limiter = 1;
                recovery = 1 - std::exp(-1.0 / (hz * 0.08));
                banks[active].setup(desired, hz);
            }
            if (!remaining && banks[active].settings != desired) {
                auto& next = banks[1 - active];
                next.setup(desired, hz);
                if (!next.count && !banks[active].count && next.scale == banks[active].scale) {
                    active = 1 - active;
                } else {
                    remaining = length;
                }
            }
            if (!remaining && !banks[active].count && banks[active].scale == 1) {
                limiter = 1;
                return;
            }
            for (int i = 0; i < frames; ++i, stereo += 2) {
                double l = banks[active].sample(stereo[0], 0);
                double r = banks[active].sample(stereo[1], 1);
                if (remaining) {
                    double t = 1.0 - (double) --remaining / length;
                    l = std::lerp(l, banks[1 - active].sample(stereo[0], 0), t);
                    r = std::lerp(r, banks[1 - active].sample(stereo[1], 1), t);
                    if (!remaining) active = 1 - active;
                }
                double peak = std::max(std::abs(l), std::abs(r));
                limiter = std::min(limiter + (1 - limiter) * recovery, 1.0 / std::max(1.0, peak));
                stereo[0] = (float) (l * limiter);
                stereo[1] = (float) (r * limiter);
            }
        }
    };
}
