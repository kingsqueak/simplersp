/*
 * The processing of the samples on made-up signals: sections 5.2 to 5.4.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

#include "check.h"
#include "samples.h"

using namespace simplersp;

namespace {

constexpr double pi = 3.14159265358979323846;
using Samples = std::vector<std::complex<double>>;

double db(double ratio) { return 20 * std::log10(std::max(ratio, 1e-12)); }

/* How much of a filter's input at a frequency comes out, as a factor */
double response(const std::vector<float> &taps, double f)
{
    std::complex<double> sum = 0;

    for (size_t k = 0; k < taps.size(); k++) sum += static_cast<double>(taps[k]) * std::polar(1.0, -2 * pi * f * static_cast<double>(k));
    return std::abs(sum);
}

/* The amplitude of what a signal has at a frequency, in cycles a sample */
double level(const Samples &x, double f, size_t from = 0)
{
    std::complex<double> sum = 0;

    for (size_t k = from; k < x.size(); k++) sum += x[k] * std::polar(1.0, -2 * pi * f * static_cast<double>(k));
    return std::abs(sum) / static_cast<double>(x.size() - from);
}

struct Signal {
    std::vector<short> i, q;

    explicit Signal(size_t n) : i(n), q(n) {}
    Signal &tone(double f, double amplitude, double q_gain = 1, double q_turn = 0)
    {
        for (size_t k = 0; k < i.size(); k++) {
            const double angle = 2 * pi * f * static_cast<double>(k);

            i[k] = static_cast<short>(i[k] + std::lround(amplitude * std::cos(angle)));
            q[k] = static_cast<short>(q[k] + std::lround(amplitude * q_gain * std::sin(angle + q_turn)));
        }
        return *this;
    }
    Signal &offset(int by_i, int by_q)
    {
        for (size_t k = 0; k < i.size(); k++) {
            i[k] = static_cast<short>(i[k] + by_i);
            q[k] = static_cast<short>(q[k] + by_q);
        }
        return *this;
    }
    Signal &noise(double sigma, unsigned seed = 1)
    {
        std::mt19937 r(seed);
        std::normal_distribution<double> d(0, sigma);

        for (size_t k = 0; k < i.size(); k++) {
            i[k] = static_cast<short>(i[k] + std::lround(d(r)));
            q[k] = static_cast<short>(q[k] + std::lround(d(r)));
        }
        return *this;
    }
};

/* Through a processor in pieces of a given size, or of sizes by chance. positions gets where
   each sample that came out was in the input */
Samples through(Processor &p, const Signal &s, size_t piece, uint64_t at = 0, std::vector<uint64_t> *positions = nullptr)
{
    std::mt19937 r(7);
    Samples out;
    std::vector<short> oi, oq;

    for (size_t done = 0; done < s.i.size();) {
        const size_t n = std::min(s.i.size() - done, piece ? piece : 1 + r() % 3000);
        uint64_t first = 0;

        oi.resize(n);
        oq.resize(n);

        const size_t got = p.run(at + done, &s.i[done], &s.q[done], n, oi.data(), oq.data(), &first);

        CHECK(got <= n);
        for (size_t k = 0; k < got; k++) {
            out.emplace_back(oi[k], oq[k]);
            if (positions) positions->push_back(first + k * p.what().decimate);
        }
        done += n;
    }
    return out;
}

/* 5.3: every filter keeps the inner 80% flat and has the rest that could fold into it 60 dB down */
void filters()
{
    for (unsigned int d : {2u, 3u, 4u, 8u, 12u, 16u, 32u, 64u, 128u}) {
        const std::vector<float> taps = Processor::low_pass(d, 0, 100000);
        double low = 1, high = 1, leak = 0;

        CHECK(taps.size() % 2 == 1 && taps.size() < 30 * d);
        for (int k = 0; k <= 400; k++) {
            const double in = response(taps, 0.4 / d * k / 400);

            low = std::min(low, in);
            high = std::max(high, in);
            leak = std::max(leak, response(taps, 0.6 / d + (0.5 - 0.6 / d) * k / 400));
        }
        CHECK(db(low) > -0.25 && db(high) < 0.25);
        CHECK(db(leak) < -60);
        CHECK(std::fabs(response(taps, 0) - 1) < 1e-4);
    }
    CHECK(Processor::low_pass(1, 0, 1000).empty());

    /* a pass band of its own, with or without decimation: 200, 300 and 600 kHz at 2 MS/s */
    for (unsigned int d : {1u, 2u, 4u})
        for (double pass : {0.05, 0.075, 0.15}) {
            const std::vector<float> taps = Processor::low_pass(d, pass, 100000);
            const double keep = std::min(pass, 0.4 / d), stop = std::min(1.5 * pass, 0.6 / d);
            double low = 1, high = 1, leak = 0;

            for (int k = 0; k <= 400; k++) {
                const double in = response(taps, keep * k / 400);

                low = std::min(low, in);
                high = std::max(high, in);
                leak = std::max(leak, response(taps, stop + (0.5 - stop) * k / 400));
            }
            CHECK(db(low) > -0.25 && db(high) < 0.25);
            CHECK(db(leak) < -60);
        }

    /* cut short for a slow computer: the pass band stays, the rest comes down later */
    {
        const std::vector<float> taps = Processor::low_pass(1, 0.01, 101);

        CHECK(taps.size() == 101);
        CHECK(db(response(taps, 0.01)) > -0.5 && db(response(taps, 0.005)) > -0.5);
        CHECK(db(response(taps, 0.06)) < -60);
    }
}

/* Nothing asked for: the samples as they came */
void plain()
{
    Processor p;
    Processing w;
    Signal s(10000);
    std::vector<uint64_t> positions;

    w.rate = 2e6;
    CHECK(w.plain());
    p.set(w, 0);
    s.tone(0.1, 12000).noise(300).offset(77, -5);

    const Samples out = through(p, s, 0, 1000, &positions);

    CHECK(out.size() == s.i.size() && p.taps() == 0);
    for (size_t k = 0; k < out.size(); k++) {
        if (out[k].real() != s.i[k] || out[k].imag() != s.q[k] || positions[k] != 1000 + k) {
            CHECK(!"the same");
            break;
        }
    }
}

/* 5.3 on a signal: a tone that stays, one that would fold in, and pieces of any size */
void decimation()
{
    for (unsigned int d : {2u, 4u, 32u}) {
        Processing w;
        Processor whole, pieces;
        Signal s(200000);
        std::vector<uint64_t> at_whole, at_pieces;
        const double stays = 0.3 / d, folds = 0.75 / d; /* which would land at -0.25 of the new rate */

        w.rate = 8e6;
        w.decimate = d;
        s.tone(stays, 8000).tone(folds, 8000).noise(2);
        whole.set(w, 5);
        pieces.set(w, 5);

        const Samples a = through(whole, s, s.i.size(), 4000, &at_whole);
        const Samples b = through(pieces, s, 0, 4000, &at_pieces);

        CHECK(a.size() == b.size() && at_whole == at_pieces);
        CHECK(a == b);
        /* nothing until the filter is full, then one in d, counted from the origin */
        CHECK(!at_whole.empty() && at_whole[0] >= 4000 + whole.taps() - 1 && at_whole[0] < 4000 + whole.taps() + d);
        for (size_t k = 0; k < at_whole.size(); k++)
            if ((at_whole[k] - 5) % d || (k && at_whole[k] != at_whole[k - 1] + d)) {
                CHECK(!"in step");
                break;
            }
        CHECK(a.size() + whole.taps() / d + 2 >= s.i.size() / d);
        CHECK(std::fabs(db(level(a, stays * d) / 8000)) < 0.3);
        CHECK(db(level(a, folds * d - 1) / 8000) < -60);
    }
}

/* A break in the positions: the filter starts again, and what came before does not count */
void breaks()
{
    Processing w;
    Processor p;
    Signal loud(5000), quiet(5000);
    std::vector<uint64_t> positions;

    w.rate = 2e6;
    w.decimate = 4;
    p.set(w, 0);
    loud.tone(0.01, 20000);
    quiet.tone(0.01, 100);
    (void) through(p, loud, 0, 0, &positions);
    positions.clear();

    const Samples after = through(p, quiet, 0, 7001, &positions);

    CHECK(!positions.empty() && positions[0] >= 7001 + p.taps() - 1 && positions[0] % 4 == 0);
    for (const auto &z : after)
        if (std::abs(z) > 110) {
            CHECK(!"quiet");
            break;
        }
    /* and it goes on without one */
    positions.clear();
    (void) through(p, quiet, 0, 12001, &positions);
    CHECK(!positions.empty() && positions[0] < 12001 + 4);
}

/* 5.2: every case of the table. The frequency asked for lands at 0 Hz, the right way round,
   at its level, and neither the DC offset nor the other side of the oscillator comes along */
void low_if()
{
    static const struct { double fs, intermediate; unsigned int d; } cases[] = {
        {6e6, 1620e3, 3}, {8.192e6, 2048e3, 4}, {8e6, 2048e3, 4}, {2e6, 450e3, 4}, {2e6, 450e3, 2},
    };

    for (const auto &c : cases) {
        Processing w;
        Processor p;
        Signal s(400000);
        const double up = 0.07 / c.d; /* above the frequency asked for, in the receiver's rate */

        w.rate = c.fs;
        w.decimate = c.d;
        w.shift = c.intermediate / c.fs;
        w.dc = true;
        /* the oscillator is the IF above, so the wanted frequency is the IF below 0 Hz here */
        s.tone(-w.shift + up, 6000).tone(w.shift - up, 6000).offset(400, -300).noise(3);
        p.set(w, 0);

        const Samples out = through(p, s, 0);
        const size_t from = out.size() / 2;

        CHECK(std::fabs(db(level(out, up * c.d, from) / 6000)) < 0.3);
        CHECK(db(level(out, -up * c.d, from) / 6000) < -60);
        /* where the DC offset would land, if it lands inside at all */
        CHECK(db(level(out, w.shift * c.d - std::round(w.shift * c.d), from) / 400) < -40);
        CHECK(db(level(out, 0, from) / 6000) < -60);
    }
}

/* 5.4: the DC offset goes, and comes back when the correction is switched off */
void dc()
{
    Processing w;
    Processor p;
    Signal s(600000);

    w.rate = 2e6;
    w.dc = true;
    p.set(w, 0);
    s.tone(0.01, 3000).offset(500, -800).noise(50);

    Samples out = through(p, s, 0);

    /* right from the first block, and to under one step of the converter after 0.1 s */
    CHECK(level(out, 0) < 30);
    CHECK(level(out, 0, 200000) < 1);
    CHECK(std::fabs(db(level(out, 0.01, 200000) / 3000)) < 0.1);
    /* a signal near the centre is not taken for an offset: 1 kHz off it stays, 200 Hz off
       it loses a little */
    for (const double f : {5e-4, 1e-4}) {
        Processor near;
        Signal t(2000000);

        near.set(w, 0);
        t.tone(f, 3000).offset(500, -800);
        CHECK(std::fabs(db(level(through(near, t, 2016), f, 200000) / 3000)) < (f > 2e-4 ? 0.05 : 0.5));
    }
    /* T11: an offset that wanders by a few hertz, or drifts, is followed. What is left of it in
       a 1 kHz band at the centre, against the noise in that band */
    for (const bool drift : {false, true}) {
        Processor p2;
        Signal t(6000000);
        const double rate = 2e6;

        p2.set(w, 0);
        t.noise(20, 3);
        for (size_t k = 0; k < t.i.size(); k++) {
            const double s = static_cast<double>(k) / rate;
            const double by = drift ? 100 * s : 10 * std::sin(2 * pi * 2 * s);

            t.i[k] = static_cast<short>(t.i[k] + std::lround(500 + by));
            t.q[k] = static_cast<short>(t.q[k] + std::lround(-800 - by));
        }

        const Samples out = through(p2, t, 0);
        /* means over 1 ms are the 1 kHz band; noise alone gives 20 / sqrt(2000) in each */
        double power = 0;
        size_t windows = 0;

        for (size_t from = 2000000; from + 2000 <= out.size(); from += 2000, windows++) {
            std::complex<double> sum = 0;

            for (size_t k = from; k < from + 2000; k++) sum += out[k];
            power += std::norm(sum / 2000.0);
        }
        const double noise = 2 * 20.0 * 20.0 / 2000;

        CHECK(10 * std::log10(power / static_cast<double>(windows) / noise) < 3);
    }

    w.dc = false;
    p.set(w, 0);
    out = through(p, s, 0, s.i.size());
    CHECK(std::fabs(level(out, 0) - std::hypot(500, 800)) < 2);
}

/* 5.4: the mirror image of a signal goes 50 dB down, from the 30 dB of a poor tuner */
void iq()
{
    for (const bool shifted : {false, true}) {
        Processing w;
        Processor with, without;
        Signal s(1500000);

        w.rate = 1e6;
        w.dc = true;
        /* Q 5% too large and 3 degrees late */
        s.tone(0.11, 7000, 1.05, -3 * pi / 180).tone(-0.23, 2000, 1.05, -3 * pi / 180).offset(300, 200).noise(20);
        if (shifted) {
            /* at a low IF the correction comes before the down-conversion (Q6) */
            w.shift = 0.25;
            w.decimate = 2;
        }
        without.set(w, 0);
        w.iq = true;
        with.set(w, 0);

        const double f = shifted ? (0.11 + 0.25) * 2 : 0.11, image = shifted ? (-0.11 + 0.25) * 2 : -0.11;
        const Samples a = through(without, s, 0), b = through(with, s, 0);
        const size_t from = b.size() * 2 / 3;

        if (!shifted) CHECK(db(level(a, image, from) / level(a, f, from)) > -35);
        if (!shifted) CHECK(db(level(b, image, from) / level(b, f, from)) < -50);
        /* shifted, the tone itself is outside what goes out, and its image inside */
        if (shifted) CHECK(db(level(b, image, from) / level(a, image, from)) < -18);
        CHECK(level(b, f, from) > 0);
    }
    /* A station the receiver is tuned onto: a carrier at the centre with a tone on it, far
       stronger than the rest. Its two sides mirror each other without any imbalance, and
       must stay as they are */
    {
        Processing w;
        Processor p;
        Signal s(1500000);

        w.rate = 2e6;
        w.iq = w.dc = true;
        p.set(w, 0);
        s.tone(0, 9000).tone(0.0005, 4000).tone(-0.0005, 4000).tone(0.2, 300).noise(10);

        const Samples out = through(p, s, 0);
        const size_t from = out.size() / 2;

        CHECK(std::fabs(db(level(out, 0.0005, from) / 4000)) < 0.05 && std::fabs(db(level(out, -0.0005, from) / 4000)) < 0.05);
        CHECK(db(level(out, -0.2, from) / level(out, 0.2, from)) < -45);
    }
    /* a clean signal stays clean */
    {
        Processing w;
        Processor p;
        Signal s(600000);

        w.rate = 1e6;
        w.iq = true;
        p.set(w, 0);
        s.tone(0.11, 7000).noise(20);

        const Samples out = through(p, s, 0);

        CHECK(db(level(out, -0.11, 300000) / level(out, 0.11, 300000)) < -55);
    }
}

} // namespace

int main()
{
    filters();
    plain();
    decimation();
    breaks();
    low_if();
    dc();
    iq();
    return check_result();
}
