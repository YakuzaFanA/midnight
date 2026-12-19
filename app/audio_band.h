// The equalizer's filters. The engine plays through these and the screen draws its curve from them, so they agree.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace midnight_audio {

constexpr double kPi = 3.14159265358979323846;
constexpr int kPeak = 0, kLowShelf = 1, kHighShelf = 2;
constexpr float kPeakQ = 1.41421356f;   // one octave wide
constexpr float kShelfQ = 0.70710678f;  // the steepest shelf with no bump

// The most points the curve can have; the first ten are the octave bands, the rest are the listener's own.
constexpr int kPoints = 20;

inline std::array<float, kPoints> DefaultHz()
{
    std::array<float, kPoints> hz{};
    hz.fill(1000);
    for (int i = 0; i < 10; ++i)
        hz[i] = 31.25f * (1 << i);
    return hz;
}
inline std::array<float, kPoints> DefaultQ()
{
    std::array<float, kPoints> q{};
    q.fill(kPeakQ);
    return q;
}

// Audio EQ Cookbook biquad
struct Band {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1[2] = {}, z2[2] = {};
    bool on = false;

    void Set(double hz, double gain, double rate, double q = kPeakQ, int type = kPeak)
    {
        on = gain != 0 && hz < rate / 2;
        if (!on) {
            b0 = 1, b1 = b2 = a1 = a2 = 0;
            z1[0] = z1[1] = z2[0] = z2[1] = 0;
            return;
        }
        const double a = std::pow(10.0, gain / 40), w = 2 * kPi * hz / rate, c = std::cos(w);
        const double alpha = std::sin(w) / (2 * q);
        double a0;
        if (type == kPeak) {
            a0 = 1 + alpha / a;
            b0 = 1 + alpha * a, b1 = a1 = -2 * c, b2 = 1 - alpha * a, a2 = 1 - alpha / a;
        } else {
            const double s = type == kLowShelf ? 1 : -1;  // a high shelf is the low one mirrored
            const double up = a + 1, down = (a - 1) * s, k = 2 * std::sqrt(a) * alpha;
            a0 = up + down * c + k;
            b0 = a * (up - down * c + k);
            b1 = 2 * a * s * ((a - 1) - s * up * c);
            b2 = a * (up - down * c - k);
            a1 = -2 * s * ((a - 1) + s * up * c);
            a2 = up + down * c - k;
        }
        b0 /= a0, b1 /= a0, b2 /= a0, a1 /= a0, a2 /= a0;
    }
    double Run(double x, int c)
    {
        double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
    // How much this filter raises or lowers a tone, in dB
    double Db(double hz, double rate) const
    {
        const std::complex<double> z = std::polar(1.0, -2 * kPi * hz / rate);
        return 20 * std::log10(std::abs((b0 + b1 * z + b2 * z * z) / (1.0 + a1 * z + a2 * z * z)));
    }
};

// The whole curve at one frequency
template <class Bands>
double CurveDb(const Bands& bands, double hz, double rate)
{
    double db = 0;
    for (const Band& band : bands)
        if (band.on)
            db += band.Db(hz, rate);
    return db;
}

// The highest point of the curve from 20 Hz to 20 kHz, never below 0
template <class Bands>
double CurvePeakDb(const Bands& bands, double rate)
{
    double peak = 0;
    const double top = (std::min)(20000.0, rate * 0.49);
    for (int i = 0; i <= 240; ++i)
        peak = (std::max)(peak, CurveDb(bands, 20 * std::pow(top / 20, i / 240.0), rate));
    return peak;
}

}  // namespace midnight_audio
