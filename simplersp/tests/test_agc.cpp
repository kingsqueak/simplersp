/*
 * The AGC and the overload events (7.5, 7.6) on made-up levels: a receiver whose level falls
 * by a dB for each dB of gRdB, and takes a little time to change.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cmath>
#include <cstdio>
#include <vector>

#include "agc.h"
#include "check.h"
#include "sdrplay_api.h"

using namespace simplersp;

namespace {

/* A receiver at 2 MS/s, fed to the AGC in blocks of 1 ms */
struct Bench {
    Agc agc;
    double input_db = -20; /* the level at gRdB 0 */
    double slope = 1;      /* dB of level for a dB of gRdB */
    double dc_db = -200;   /* a DC offset, which no gain moves */
    double waver_db = 0;   /* the level steps this far up and down every waver_s, as a fading signal */
    double waver_s = 0.25;
    bool clipping = false;
    int clip_under = -1;   /* the converters clip at a gRdB under this, from a signal outside the band */
    int gr = 40;
    int waiting = -1, wait_ms = 0; /* a change on its way */
    std::vector<double> changes;   /* s */
    double t = 0;

    explicit Bench(int mode, int set_point = -30)
    {
        Agc::Setting s;

        s.mode = mode;
        s.set_point_dbfs = set_point;
        s.rate = 2e6;
        agc.set(s);
    }
    double level() const { return input_db - slope * gr; }

    void run(double seconds)
    {
        for (const double end = t + seconds; t < end; t += 0.001) {
            Level l;
            const double w = std::fmod(t, 2 * waver_s) < waver_s ? waver_db : -waver_db;
            const double a = 32768 * std::pow(10, (level() + w) / 20);
            const double dc = 32768 * std::pow(10, dc_db / 20);

            l.count = 2000;
            l.power = a * a * 2000 + dc * dc * 2000;
            l.sum_i = dc * 2000;
            l.clipped = clipping || gr < clip_under;
            if (waiting >= 0) {
                /* the old gain, until the change shows: not fed, as the receiver does not */
                if (--wait_ms <= 0) {
                    gr = waiting;
                    waiting = -1;
                    agc.restart();
                }
                continue;
            }
            const int next = agc.feed(l, gr);

            if (next >= 0) {
                CHECK(next != gr && next >= 20 && next <= 59);
                waiting = next;
                wait_ms = 2;
                changes.push_back(t);
            }
        }
    }
    size_t changes_after(double from) const
    {
        size_t n = 0;

        for (double c : changes) n += c >= from;
        return n;
    }
};

void settles()
{
    for (int mode : {sdrplay_api_AGC_100HZ, sdrplay_api_AGC_50HZ, sdrplay_api_AGC_5HZ, sdrplay_api_AGC_CTRL_EN}) {
        Bench b(mode);

        /* 0 dBfs at gRdB 0: -10 at 10 is too loud, and gRdB 30 is right */
        b.input_db = 0;
        b.gr = 10;
        b.run(3);
        CHECK(std::fabs(b.level() - -30) <= Agc::band_db);
        /* steady: no hunting */
        b.run(10);
        CHECK(b.changes_after(3) == 0);

        /* a stronger signal: down at once */
        const double at = b.t;

        b.input_db += 20;
        b.run(1);
        CHECK(std::fabs(b.level() - -30) <= Agc::band_db);
        CHECK(b.changes_after(at) >= 1 && b.changes[b.changes.size() - b.changes_after(at)] - at < (mode == sdrplay_api_AGC_5HZ ? 0.25 : 0.05));

        /* a weaker one: up, slowly, at most one change a second */
        const double weaker = b.t;

        b.input_db -= 25;
        b.run(5);
        CHECK(std::fabs(b.level() - -30) <= Agc::band_db);
        CHECK(b.changes_after(weaker) >= 1 && b.changes[b.changes.size() - b.changes_after(weaker)] - weaker >= 0.5);
        for (size_t k = 1; k < b.changes.size(); k++)
            if (b.changes[k - 1] >= weaker && b.changes[k] - b.changes[k - 1] < 0.99) {
                CHECK(!"one change a second");
                break;
            }
    }
}

/* A receiver whose gain moves less than gRdB says: each step falls short, and the next one
   waits a second */
void short_steps()
{
    Bench b(sdrplay_api_AGC_100HZ);

    b.slope = 0.5;
    b.input_db = -25; /* -25 at gRdB 0: -55 at 59 */
    b.gr = 59;
    b.run(6);
    CHECK(b.changes.size() >= 3);
    for (size_t k = 1; k < b.changes.size(); k++)
        if (b.changes[k] - b.changes[k - 1] < 0.99) {
            CHECK(!"one change a second, also when each falls short");
            break;
        }
}

/* T15: a level 3 to 8 dB short that wavers, with a DC offset as loud as the signal at the
   start. It is the signal that is set, and the step comes within the delay and a window */
void short_and_wavering()
{
    for (int mode : {sdrplay_api_AGC_50HZ, sdrplay_api_AGC_5HZ}) {
        Bench b(mode, -20);

        b.input_db = 34.5; /* -24.5 at gRdB 59 */
        b.gr = 59;
        b.waver_db = 2.5;
        b.dc_db = -24;
        b.run(1.3);
        CHECK(b.changes.size() == 1);
        /* a step up aims half the band under the set point */
        CHECK(std::fabs(b.level() - -21.5) <= 1);
        /* and then steady, the waver within the band */
        b.run(5);
        CHECK(b.changes.size() == 1);

        /* 12 dB less, as LNA state 6 gives: up to within the band in a second or two. A delay
           whose window held some of the old level takes a second step, a second later */
        b.input_db -= 12;
        b.run(2.5);
        CHECK(b.changes.size() == 2 || b.changes.size() == 3);
        CHECK(std::fabs(b.level() - -21.5) <= 1);
    }
}

/* T17: a receiver whose level moves 1.4 dB for a dB of gRdB, as near the top of the range. A
   step up must not be taken back: no hunting, no two changes within a second, however the
   level falls. A real rise right after a step up is still followed at once */
void steep()
{
    for (int mode : {sdrplay_api_AGC_100HZ, sdrplay_api_AGC_50HZ, sdrplay_api_AGC_5HZ}) {
        Bench b(mode, -20);
        const auto apart = [&b] {
            for (size_t k = 1; k < b.changes.size(); k++)
                if (b.changes[k] - b.changes[k - 1] < 0.99) return false;
            return true;
        };

        b.slope = 1.4;
        b.gr = 59;
        b.input_db = -25 + 1.4 * 59; /* -25 at 59 */
        b.run(8);
        CHECK(std::fabs(b.level() - -20) <= Agc::band_db);
        /* 12 dB less, then 15 less again */
        b.input_db -= 12;
        b.run(8);
        CHECK(std::fabs(b.level() - -20) <= Agc::band_db);
        b.input_db -= 15;
        b.run(8);
        CHECK(std::fabs(b.level() - -20) <= Agc::band_db);
        CHECK(apart());
        /* the slope is learned: few steps for three falls */
        CHECK(b.changes.size() <= 6);
        /* and still: none for long */
        const size_t n = b.changes.size();

        b.run(10);
        CHECK(b.changes.size() == n);

        /* a rise of 15 dB 0.2 s after a step up: down well within the second */
        b.input_db -= 10;
        for (int k = 0; k < 3000 && b.changes.size() == n; k++) b.run(0.001);
        CHECK(b.changes.size() == n + 1);
        const double up = b.changes.back();

        b.run(0.2);
        b.input_db += 15;
        b.run(0.7);
        CHECK(b.changes.size() == n + 2 && b.changes.back() - up < 1);
        CHECK(std::fabs(b.level() - -20) <= Agc::band_db);
    }
}

/* T19: a step up that makes the converters clip, on a signal the program does not get. The
   gain that ended the clip is the most for a while: no clip, no change, every 1.3 s */
void clip_ceiling()
{
    for (int mode : {sdrplay_api_AGC_50HZ, sdrplay_api_AGC_5HZ}) {
        Bench b(mode, -20);

        b.gr = 45;
        b.input_db = 15; /* -30 at 45, so it wants 37 */
        b.clip_under = 40;
        b.run(20);
        /* up, the clip, down: then nothing */
        CHECK(b.changes.size() == 2);
        CHECK(b.gr >= 40);
        /* after a good while it tries once more */
        b.run(15);
        CHECK(b.changes.size() == 4);
        CHECK(b.gr >= 40);
        /* the program changed something: no longer held */
        b.clip_under = -1;
        b.agc.forget_clip();
        b.run(3);
        CHECK(b.changes.size() == 5 && std::fabs(b.level() - -20) <= Agc::band_db);
    }
}

/* T20: a carrier that wanders 4.5 dB up and down every 30 ms, its mean in the band. A peak in
   one short window is no reason for a step: no swings across the band. A steady level a
   little over the band is still met, within a second or so */
void wandering()
{
    for (int mode : {sdrplay_api_AGC_100HZ, sdrplay_api_AGC_50HZ, sdrplay_api_AGC_5HZ}) {
        Bench b(mode, -20);

        b.gr = 40;
        b.input_db = 20; /* -20 at 40 */
        b.waver_db = 4.5;
        b.waver_s = 0.03;
        b.run(20);
        CHECK(b.changes.empty());

        b.waver_db = 0;
        b.input_db += 5.5; /* -14.5: 2.5 over the band, not enough for a step at once */
        const double at = b.t;

        b.run(2);
        CHECK(b.changes.size() == 1 && b.changes[0] - at < 1.2);
        CHECK(std::fabs(b.level() - -20) <= 1);
    }
}

/* A set point it cannot reach: it stays at the limit, without asking again and again */
void limits()
{
    Bench b(sdrplay_api_AGC_50HZ, -20);

    b.input_db = -70; /* -70 at gRdB 0, so 20 at most gives -90 */
    b.run(5);
    CHECK(b.gr == 20);
    CHECK(b.changes.size() == 1);

    Bench c(sdrplay_api_AGC_50HZ, -72);

    c.input_db = 20;
    c.run(5);
    CHECK(c.gr == 59 && c.changes.size() <= 2);
}

/* A clipping converter says nothing about the level: a big step, at once */
void clipping()
{
    Bench b(sdrplay_api_AGC_5HZ);

    b.gr = 30;
    b.input_db = 0; /* -30: right */
    b.run(1);
    CHECK(b.changes.empty());
    b.clipping = true;
    b.run(0.01);
    /* and more while it goes on */
    CHECK(!b.changes.empty() && b.gr >= 40);
}

void off()
{
    Bench b(sdrplay_api_AGC_DISABLE);

    b.input_db = 30;
    b.run(2);
    CHECK(b.changes.empty() && b.gr == 40);
}

/* CTRL_EN: its own times */
void own_times()
{
    Agc::Setting s;
    Bench b(sdrplay_api_AGC_CTRL_EN);

    s.mode = sdrplay_api_AGC_CTRL_EN;
    s.set_point_dbfs = -30;
    s.attack_ms = 200;
    s.decay_ms = 500;
    s.decay_delay_ms = 2000;
    s.rate = 2e6;
    b.agc.set(s);
    b.input_db = 0;
    b.gr = 10;
    b.run(0.15);
    CHECK(b.changes.empty());
    b.run(0.1);
    CHECK(b.changes.size() == 1);
    b.input_db -= 30;

    const double at = b.t;

    /* the delay, give or take the window that was half full when the level fell */
    b.run(1.5);
    CHECK(b.changes_after(at) == 0);
    b.run(2.5);
    CHECK(b.changes_after(at) == 1);
}

/* 7.6: the events, told one at a time */
void overload_events()
{
    Overload o;

    CHECK(o.now(false) == Overload::none);
    CHECK(o.now(true) == Overload::detected);
    /* nothing more until it is acknowledged, whatever happens */
    for (int k = 0; k < 9; k++) CHECK(o.now(k % 2) == Overload::none);
    CHECK(o.now(true) == Overload::none);
    CHECK(o.acknowledged() == Overload::none);
    CHECK(o.now(false) == Overload::corrected);
    /* clipping again before the program said it heard: told once it does */
    CHECK(o.now(true) == Overload::none);
    CHECK(o.acknowledged() == Overload::detected);
    /* and gone again before that is acknowledged: nothing to tell twice */
    CHECK(o.now(false) == Overload::none);
    CHECK(o.acknowledged() == Overload::corrected);
    CHECK(o.acknowledged() == Overload::none);
    /* T14: clipping, quiet, clipping again, all before the acknowledgement. Detected is still true */
    o.reset();
    CHECK(o.now(true) == Overload::detected);
    CHECK(o.now(false) == Overload::none && o.now(true) == Overload::none);
    CHECK(o.acknowledged() == Overload::none);
    CHECK(o.now(false) == Overload::corrected);
    o.reset();
    CHECK(o.now(false) == Overload::none);
}

/* 7.6: what makes an overload, at 2 MS/s in pieces of 0.5 ms */
void overload()
{
    static constexpr size_t n = 1000; /* static, as MSVC wants it captured otherwise */
    const double rate = 2e6, piece = n / rate;
    /* the first so many samples of a piece clip */
    const auto with = [](size_t clipped) {
        std::vector<short> v(n, 100);

        for (size_t k = 0; k < clipped; k++) v[k] = 32767;
        return v;
    };
    const std::vector<short> quiet = with(0);
    const auto feed = [&](ClipWatch &w, const std::vector<short> &v) { return w.feed(v.data(), quiet.data(), n, rate); };
    /* s until it is what it was not, or -1 after a second */
    const auto until = [&](ClipWatch &w, const std::vector<short> &v, bool what) {
        for (double t = 0; t < 1; t += piece) {
            (void) feed(w, v);
            if (w.clipping() == what) return t + piece;
        }
        return -1.0;
    };

    {
        /* clipping steadily, and the end of it */
        ClipWatch w;
        const double on = until(w, with(50), true), off = until(w, quiet, false);

        CHECK(on > 0.0019 && on < 0.0045);
        CHECK(off > 0.1 && off < 0.16);
    }
    {
        /* one sample, or an impulse that rings for 0.4 ms, over and over */
        ClipWatch w;

        for (size_t clipped : {size_t{1}, size_t{800}})
            for (int k = 0; k < 2000; k++) {
                CHECK(feed(w, k % 200 ? quiet : with(clipped)) == !(k % 200));
                CHECK(!w.clipping());
            }
    }
    {
        /* a little clipping, 4 samples every 5 ms, is an overload: 40 in 50 ms. 1 every 10 ms is not */
        ClipWatch w, x;
        double t = -1;

        for (int k = 0; k < 400; k++) {
            (void) feed(w, k % 10 ? quiet : with(4));
            (void) feed(x, k % 20 ? quiet : with(1));
            if (t < 0 && w.clipping()) t = (k + 1) * piece;
        }
        CHECK(t > 0 && t < 0.05 && w.clipping() && !x.clipping());
    }
    {
        /* stays of which 1 ms counts, 7 ms apart: they add up, to begin and to end */
        ClipWatch w;
        double t = 0;
        const auto stay = [&](const std::vector<short> &v) {
            w.pass(0.007);
            (void) feed(w, v);
            (void) feed(w, v);
            t += 0.008;
        };

        while (!w.clipping() && t < 1) stay(with(50));
        CHECK(t < 0.05);
        for (t = 0; w.clipping() && t < 1;) stay(quiet);
        CHECK(t > 0.1 && t < 0.2);
        /* time in which nothing is heard begins and ends nothing */
        CHECK(until(w, with(50), true) > 0);
        for (int k = 0; k < 100; k++) w.pass(0.01);
        CHECK(w.clipping());
        CHECK(until(w, quiet, false) > 0.005);
        for (int k = 0; k < 100; k++) w.pass(0.01);
        CHECK(!w.clipping());
    }

    /* what counts as a clip */
    const auto clips = [](std::vector<short> i) {
        ClipWatch w;
        const std::vector<short> zero(i.size(), 0);
        const bool as_i = w.feed(i.data(), zero.data(), i.size(), 2e6), as_q = ClipWatch().feed(zero.data(), i.data(), i.size(), 2e6);

        CHECK(as_i == as_q);
        return as_i;
    };

    CHECK(!clips({100, 31999, 0, -31999}));
    CHECK(clips({0, -32000}) && clips({32000}) && clips({-32768}));
    /* a converter that wraps: a jump from one end to the other, with no sample near either */
    CHECK(clips({30000, -30000, 29000}));
    CHECK(!clips({24000, -24000, 24000})); /* a tone at half the rate: 48000 apart */
    {
        /* also from one piece to the next, but not over a pause */
        ClipWatch w;
        const short a = 30000, b = -30000, zero = 0;

        CHECK(!w.feed(&a, &zero, 1, 2e6) && w.feed(&b, &zero, 1, 2e6));
        w.pass(0.001);
        CHECK(!w.feed(&a, &zero, 1, 2e6));
    }

    /* the signal's power leaves the DC out */
    Level d;
    const short offset_i[] = {1100, 900, 1100, 900}, offset_q[] = {500, 500, 500, 500};

    d.add(offset_i, offset_q, 4);
    CHECK(std::fabs(d.signal_power() - 4 * 100.0 * 100) < 1);
    CHECK(d.power > 4 * 1000.0 * 1000);
}

} // namespace

int main()
{
    settles();
    short_steps();
    short_and_wavering();
    steep();
    clip_ceiling();
    wandering();
    limits();
    clipping();
    off();
    own_times();
    overload_events();
    overload();
    return check_result();
}
