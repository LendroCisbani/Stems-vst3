#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include <numeric>

namespace dsp {
constexpr double pi = 3.14159265358979323846;

// Remuestreo sinc con ventana Kaiser, fase cero, con filtro antialias al bajar.
inline std::vector<float> resample (const float* in, long long n, int from, int to, long long outLen)
{
    std::vector<float> out ((size_t) outLen, 0.0f);
    if (from == to) { for (long long i = 0; i < std::min (n, outLen); ++i) out[(size_t) i] = in[i]; return out; }

    const int g = std::gcd (from, to), up = to / g, down = from / g;
    const double cutoff = 0.97 * std::min (1.0, (double) to / from);
    const int half = (int) std::ceil (48.0 / cutoff);
    auto bessel = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 32; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
    const double beta = 9.0, i0 = bessel (beta);

    const bool table = up <= 2000;
    const int taps = 2 * half + 1;
    auto fill = [&] (double frac, double* h)
    {
        for (int k = -half; k <= half; ++k)
        {
            const double x = k - frac, r = x / (half + 1);
            const double s = x == 0.0 ? cutoff : std::sin (pi * cutoff * x) / (pi * x);
            h[k + half] = std::abs (r) >= 1 ? 0.0 : s * bessel (beta * std::sqrt (1 - r * r)) / i0;
        }
    };
    std::vector<double> bank, one ((size_t) taps);
    if (table) { bank.resize ((size_t) up * taps); for (int p = 0; p < up; ++p) fill ((double) p / up, bank.data() + (size_t) p * taps); }

    for (long long m = 0; m < outLen; ++m)
    {
        const long long num = m * down, base = num / up;
        const int phase = (int) (num % up);
        const double* h = table ? bank.data() + (size_t) phase * taps : one.data();
        if (! table) fill ((double) phase / up, one.data());
        double acc = 0;
        for (int k = -half; k <= half; ++k)
        {
            const long long i = base + k;
            if (i >= 0 && i < n) acc += in[i] * h[k + half];
        }
        out[(size_t) m] = (float) acc;
    }
    return out;
}
}
