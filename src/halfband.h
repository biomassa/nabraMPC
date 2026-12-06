// halfband.h - the 2x down-sampler of nabra, ported from JUCE.
//
// The ported JUCE code: Copyright (c) Raw Material Software Limited, used under the AGPLv3.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source (JUCE 9.0.5, AGPL-3.0 / commercial; read in full for this port):
//   modules/juce_dsp/filter_design/juce_FilterDesign.cpp  designIIRLowpassHalfBandPolyphaseAllpassMethod
//   modules/juce_dsp/processors/juce_Oversampling.cpp     Oversampling2TimesPolyphaseIIR (processSamplesDown,
//                                                         getCoefficients, the latency from the phase at 0.0001)
// Upstream nabra makes Oversampling<float>(2 ch, factor 1, filterHalfBandPolyphaseIIR, max quality, no integer
// latency). That is one 2x stage: up filter transition 0.05 / -90 dB, down filter 0.06 / -75 dB. Upstream clears
// the up-sampled block before the engine adds into it, so only the down filter shapes the sound; the up filter
// only adds to the latency that upstream reports.
#pragma once
#include <cmath>
#include <complex>
#include <vector>

namespace nabrampc {

// The all-pass coefficients (ai) of the half-band filter, as JUCE designs them (in double).
// The arguments are float, as in JUCE's FilterDesign<float> (upstream's Oversampling<float>).
inline std::vector<double> halfbandAlphas(float normalisedTransitionWidth, float stopbandAmplitudedB)
{
    const double pi = 3.14159265358979323846, twoPi = 2.0 * pi;
    const double wt = twoPi * normalisedTransitionWidth;
    const double ds = std::pow(10.0f, stopbandAmplitudedB * 0.05f);   // Decibels::decibelsToGain<float> (dB > -300)

    const double k = std::pow(std::tan((pi - wt) / 4), 2.0);
    const double kp = std::sqrt(1.0 - k * k);
    const double e = (1 - std::sqrt(kp)) / (1 + std::sqrt(kp)) * 0.5;
    const double q = e + 2 * std::pow(e, 5.0) + 15 * std::pow(e, 9.0) + 150 * std::pow(e, 13.0);

    const double k1 = ds * ds / (1 - ds * ds);
    int n = (int)std::lround(std::ceil(std::log(k1 * k1 / 16) / std::log(q)));   // roundToInt
    if (n % 2 == 0) ++n;
    if (n == 1) n = 3;

    const int N = (n - 1) / 2;
    std::vector<double> ai;
    for (int i = 1; i <= N; ++i)
    {
        double num = 0.0, delta = 1.0;
        int m = 0;
        while (std::abs(delta) > 1e-100)
        {
            delta = std::pow(-1, m) * std::pow(q, m * (m + 1)) * std::sin((2 * m + 1) * pi * i / (double)n);
            num += delta;
            m++;
        }
        num *= 2 * std::pow(q, 0.25);

        double den = 0.0;
        delta = 1.0;
        m = 1;
        while (std::abs(delta) > 1e-100)
        {
            delta = std::pow(-1, m) * std::pow(q, m * m) * std::cos(m * twoPi * i / (double)n);
            den += delta;
            ++m;
        }
        den = 1 + 2 * den;

        const double wi = num / den;
        const double api = std::sqrt((1 - wi * wi * k) * (1 - wi * wi / k)) / (1 + wi * wi);
        ai.push_back((1 - api) / (1 + api));
    }
    return ai;
}

// The stage latency in samples of the high rate: -phase / w at f = 0.0001 (as JUCE). The direct path holds
// ai[0], ai[2] ..; the delayed path a unit delay, then ai[1], ai[3] .. Each all-pass is (a + z^-2) / (1 + a z^-2).
// The phase is the same for the sum with or without JUCE's normalisation, so it is computed here directly.
inline double halfbandLatency(const std::vector<double>& ai)
{
    const double w = 2.0 * 3.14159265358979323846 * 0.0001;
    const std::complex<double> z1 = std::polar(1.0, -w), z2 = std::polar(1.0, -2.0 * w);
    std::complex<double> direct(1.0, 0.0), delayed = z1;
    for (size_t i = 0; i < ai.size(); ++i)
    {
        const std::complex<double> h = (ai[i] + z2) / (1.0 + ai[i] * z2);
        if (i % 2 == 0) direct *= h; else delayed *= h;
    }
    return -std::arg(direct + delayed) / w;
}

// The 2x down-sampler: processSamplesDown of Oversampling2TimesPolyphaseIIR, for one channel.
class HalfbandDown
{
public:
    static constexpr int kMaxStages = 16;

    void design(float normalisedTransitionWidth, float stopbandAmplitudedB)
    {
        const std::vector<double> ai = halfbandAlphas(normalisedTransitionWidth, stopbandAmplitudedB);
        // JUCE order: the direct path's coefficients, then the delayed path's (without the unit delay)
        stages_ = 0;
        for (size_t i = 0; i < ai.size() && stages_ < kMaxStages; i += 2) coeffs_[stages_++] = (float)ai[i];
        for (size_t i = 1; i < ai.size() && stages_ < kMaxStages; i += 2) coeffs_[stages_++] = (float)ai[i];
        reset();
    }
    void reset()
    {
        for (float& v : v1_) v = 0.0f;
        delay_ = 0.0f;
    }
    int stages() const { return stages_; }

    // in: 2 * n samples at the high rate; out: n samples
    void process(const float* in, float* out, int n)
    {
        const int delayedStages = stages_ / 2, directStages = stages_ - delayedStages;
        for (int i = 0; i < n; ++i)
        {
            float input = in[i << 1];
            for (int s = 0; s < directStages; ++s)
            {
                const float alpha = coeffs_[s];
                const float output = alpha * input + v1_[s];
                v1_[s] = input - alpha * output;
                input = output;
            }
            const float directOut = input;

            input = in[(i << 1) + 1];
            for (int s = directStages; s < stages_; ++s)
            {
                const float alpha = coeffs_[s];
                const float output = alpha * input + v1_[s];
                v1_[s] = input - alpha * output;
                input = output;
            }
            out[i] = (delay_ + directOut) * 0.5f;
            delay_ = input;
        }
    }

private:
    float coeffs_[kMaxStages] = {};
    float v1_[kMaxStages] = {};
    float delay_ = 0.0f;
    int stages_ = 0;
};

// The latency that upstream reports (Oversampling::getLatencyInSamples, rounded by the processor):
// (up stage latency + down stage latency) / 2, in samples of the base rate.
inline int upstreamLatencySamples()
{
    const double up = halfbandLatency(halfbandAlphas(0.10f * 0.5f, -90.0f));
    const double down = halfbandLatency(halfbandAlphas(0.12f * 0.5f, -75.0f));
    return (int)std::lround((up + down) / 2.0);
}

} // namespace nabrampc
