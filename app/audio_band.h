#pragma once
#include <cmath>

namespace midnight_audio {
struct Band {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1[2] = {}, z2[2] = {};
    bool on = false;

    void Set(double hz, double gain, double freq)  // peaking filter, one octave wide
    {
        constexpr double kPi = 3.14159265358979323846;
        on = gain != 0 && hz < freq / 2;
        double a = std::pow(10.0, gain / 40), w = 2 * kPi * hz / freq, alpha = std::sin(w) / (2 * 1.41421356);
        double a0 = 1 + alpha / a;
        b0 = (1 + alpha * a) / a0;
        b1 = a1 = -2 * std::cos(w) / a0;
        b2 = (1 - alpha * a) / a0;
        a2 = (1 - alpha / a) / a0;
    }
    double Run(double x, int c)
    {
        double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
};
}  // namespace midnight_audio
