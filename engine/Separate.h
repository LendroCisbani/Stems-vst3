#pragma once
// STFT equivalente a torch.stft(center=True, ventana Hann periódica) y proceso por bloques.
#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <vector>

namespace sep {
constexpr int nfft = 2048, hop = 512, bins = nfft / 2 + 1;
constexpr double pi = 3.14159265358979323846;
using Stereo = std::array<std::vector<float>, 2>;
using Spec = std::vector<std::complex<float>>; // [bin * frames + t]

inline void fft (std::vector<std::complex<double>>& a, bool inverse)
{
    const size_t n = a.size();
    static std::vector<std::complex<double>> tw;
    if (tw.size() != n / 2) { tw.resize (n / 2); for (size_t k = 0; k < n / 2; ++k) tw[k] = std::polar (1.0, -2 * pi * k / n); }
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto w = inverse ? std::conj (tw[k * (n / len)]) : tw[k * (n / len)];
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v; a[i + k + len / 2] = u - v;
            }
}

inline long long reflect (long long i, long long n)
{
    const long long period = 2 * (n - 1);
    i = ((i % period) + period) % period;
    return i < n ? i : period - i;
}

inline double hann (int i, int n) { return 0.5 - 0.5 * std::cos (2 * pi * i / n); }

// x.size() debe ser múltiplo de hop; frames = x.size()/hop + 1
inline Spec stft (const std::vector<float>& x)
{
    const long long n = (long long) x.size();
    const int frames = (int) (n / hop) + 1;
    Spec s ((size_t) bins * frames);
    std::vector<std::complex<double>> a (nfft);
    for (int t = 0; t < frames; ++t)
    {
        for (int i = 0; i < nfft; ++i)
            a[(size_t) i] = x[(size_t) reflect ((long long) t * hop + i - nfft / 2, n)] * hann (i, nfft);
        fft (a, false);
        for (int f = 0; f < bins; ++f) s[(size_t) f * frames + t] = std::complex<float> (a[(size_t) f]);
    }
    return s;
}

inline std::vector<float> istft (const Spec& s)
{
    const int frames = (int) (s.size() / bins);
    const size_t total = (size_t) (frames - 1) * hop + nfft;
    std::vector<double> y (total, 0.0), w (total, 0.0);
    std::vector<std::complex<double>> a (nfft);
    for (int t = 0; t < frames; ++t)
    {
        for (int f = 0; f < bins; ++f) a[(size_t) f] = std::complex<double> (s[(size_t) f * frames + t]);
        a[0] = a[0].real(); a[nfft / 2] = a[nfft / 2].real();
        for (int f = 1; f < nfft / 2; ++f) a[(size_t) (nfft - f)] = std::conj (a[(size_t) f]);
        fft (a, true);
        for (int i = 0; i < nfft; ++i)
        {
            const double win = hann (i, nfft);
            y[(size_t) t * hop + i] += a[(size_t) i].real() / nfft * win;
            w[(size_t) t * hop + i] += win * win;
        }
    }
    std::vector<float> out ((size_t) (frames - 1) * hop);
    for (size_t i = 0; i < out.size(); ++i) out[i] = (float) (y[i + nfft / 2] / w[i + nfft / 2]);
    return out;
}

// Bloques con 50 % de solape y ventana; el modelo recibe un bloque y devuelve `stems` bloques.
inline std::vector<Stereo> chunked (const Stereo& in, int chunk, int stems,
                                    const std::function<std::vector<Stereo> (const Stereo&)>& model,
                                    const std::function<void (double)>& progress)
{
    const long long n = (long long) in[0].size(), step = chunk / 2;
    const long long count = (n + step + step - 1) / step, total = (count - 1) * step + chunk;
    std::vector<Stereo> out ((size_t) stems);
    for (auto& s : out) for (auto& c : s) c.assign ((size_t) n, 0.0f);
    std::vector<float> weight ((size_t) total, 0.0f);

    for (long long k = 0; k < count; ++k)
    {
        Stereo block;
        for (int c = 0; c < 2; ++c)
        {
            block[(size_t) c].assign ((size_t) chunk, 0.0f);
            for (int i = 0; i < chunk; ++i)
            {
                const long long p = k * step + i - step;
                if (p >= 0 && p < n)                          block[(size_t) c][(size_t) i] = in[(size_t) c][(size_t) p];
                else if (n > step && p > -step && p < n + step) block[(size_t) c][(size_t) i] = in[(size_t) c][(size_t) reflect (p, n)];
            }
        }
        const auto res = model (block);
        for (int i = 0; i < chunk; ++i)
        {
            const float w = (float) (hann (i, chunk) + 1e-5);
            const long long pos = k * step + i;
            weight[(size_t) pos] += w;
            const long long p = pos - step;
            if (p < 0 || p >= n) continue;
            for (int s = 0; s < stems; ++s)
                for (int c = 0; c < 2; ++c)
                    out[(size_t) s][(size_t) c][(size_t) p] += w * res[(size_t) s][(size_t) c][(size_t) i];
        }
        progress ((double) (k + 1) / count);
    }
    for (auto& s : out) for (auto& c : s) for (long long p = 0; p < n; ++p) c[(size_t) p] /= weight[(size_t) (p + step)];
    return out;
}
}
