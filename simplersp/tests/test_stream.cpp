/*
 * The stream from Init to Uninit: blocks, sample numbers, flags and events (sections 4.11 to
 * 4.13, 5.1 to 5.11 at zero IF, 6.1 to 6.5, 6.9 and parts of 10), on made-up receivers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <algorithm>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

#include "check.h"
#include "fake_usb.h"
#include "library.h"
#include "refused.h"
#include "sdrplay_api.h"
#include "settings.h"
#include "stream.h"

using namespace simplersp;
using std::chrono::milliseconds;

/* Built with a sanitizer, the delivery may not keep up with 10 MS/s, and then loses samples as it
   should. A part that counts them runs so many times slower there */
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
static constexpr int unhurried = 8;
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
static constexpr int unhurried = 8;
#else
static constexpr int unhurried = 1;
#endif
#else
static constexpr int unhurried = 1;
#endif

static std::string prefix;

static double seconds_since(Clock::time_point t)
{
    return std::chrono::duration<double>(Clock::now() - t).count();
}

/* A program: keeps every block and event, and checks each block by itself */
struct Listener {
    struct Block {
        uint32_t number;
        unsigned int count;
        bool rf, gr, fs, reset;
        uint64_t sample; /* the number that is in its first sample */
        Clock::time_point at;
        size_t events; /* that came before it */
    };
    struct Event {
        sdrplay_api_EventT what;
        sdrplay_api_TunerSelectT tuner;
        sdrplay_api_GainCbParamT gain;
    };

    std::mutex mutex;
    std::condition_variable news;
    std::vector<Block> blocks;
    std::vector<Event> events;
    struct Overload {
        sdrplay_api_PowerOverloadCbEventIdT kind;
        Clock::time_point at;
        size_t blocks; /* that came before it */
    };
    std::vector<Overload> overloads;
    std::function<void()> on_block; /* in the callback */
    std::atomic<int> inside{0};
    uint64_t samples_mask = (1u << 28) - 1;
    bool signal = false; /* the samples are a signal, not their numbers, and are kept */
    std::vector<short> kept_i, kept_q;

    static void SIMPLERSP_CALL stream(short *xi, short *xq, sdrplay_api_StreamCbParamsT *p, unsigned int n,
                                      unsigned int reset, void *context)
    {
        Listener &l = *static_cast<Listener *>(context);
        const bool eight = l.samples_mask == 0xffff;
        const uint64_t first = l.signal ? 0 : sample_number(xi[0], xq[0], eight);
        unsigned int wrong = 0;

        CHECK(l.inside++ == 0);
        CHECK(n > 0 && p->numSamples == n && n <= Delivery::block);
        CHECK(reset <= 1);
        for (unsigned int k = 0; k < n && !l.signal; k++)
            wrong += sample_number(xi[k], xq[k], eight) != ((first + k) & l.samples_mask);
        CHECK(wrong == 0);

        std::function<void()> then;

        {
            std::lock_guard<std::mutex> lock(l.mutex);

            l.blocks.push_back({p->firstSampleNum, n, p->rfChanged != 0, p->grChanged != 0, p->fsChanged != 0,
                                reset != 0, first, Clock::now(), l.events.size()});
            then = l.on_block;
            if (l.signal) {
                l.kept_i.insert(l.kept_i.end(), xi, xi + n);
                l.kept_q.insert(l.kept_q.end(), xq, xq + n);
            }
        }
        l.news.notify_all();
        if (then) then();
        l.inside--;
    }

    static void SIMPLERSP_CALL event(sdrplay_api_EventT what, sdrplay_api_TunerSelectT tuner,
                                     sdrplay_api_EventParamsT *p, void *context)
    {
        Listener &l = *static_cast<Listener *>(context);

        CHECK(l.inside++ == 0);
        {
            std::lock_guard<std::mutex> lock(l.mutex);

            /* Samples that carry their numbers reach full scale now and then, which is an
               overload. Those events are kept apart, so that the others can be counted */
            if (what == sdrplay_api_PowerOverloadChange)
                l.overloads.push_back({p->powerOverloadParams.powerOverloadChangeType, Clock::now(), l.blocks.size()});
            else
                l.events.push_back({what, tuner, p->gainParams});
        }
        l.news.notify_all();
        l.inside--;
    }

    template <typename What> bool wait(What what, milliseconds limit = milliseconds(5000))
    {
        std::unique_lock<std::mutex> lock(mutex);

        return news.wait_for(lock, limit, what);
    }
    bool wait_blocks(size_t more)
    {
        size_t n;

        { std::lock_guard<std::mutex> lock(mutex); n = blocks.size() + more; }
        return wait([&] { return blocks.size() >= n; });
    }
    /* Blocks with this flag so far */
    size_t count(bool Block::*flag)
    {
        std::lock_guard<std::mutex> lock(mutex);

        return static_cast<size_t>(std::count_if(blocks.begin(), blocks.end(), [&](const Block &b) { return b.*flag; }));
    }
    bool wait_flag(bool Block::*flag, size_t n)
    {
        return wait([&] {
            return static_cast<size_t>(std::count_if(blocks.begin(), blocks.end(),
                                                     [&](const Block &b) { return b.*flag; })) >= n;
        });
    }
    size_t count(sdrplay_api_EventT what)
    {
        std::lock_guard<std::mutex> lock(mutex);

        return counted(what);
    }
    /* With mutex held, as in a wait's condition */
    size_t counted(sdrplay_api_EventT what) const
    {
        return static_cast<size_t>(std::count_if(events.begin(), events.end(), [&](const Event &e) { return e.what == what; }));
    }

    /* 5.5: a jump of firstSampleNum is the number of samples missing. Returns how many */
    uint64_t check_numbers()
    {
        std::lock_guard<std::mutex> lock(mutex);
        uint64_t missing = 0, wrong = 0;

        for (size_t k = 1; k < blocks.size(); k++) {
            const Block &a = blocks[k - 1], &b = blocks[k];
            const uint32_t jump = b.number - (a.number + a.count);

            if (b.reset) continue;
            wrong += (jump & samples_mask) != ((b.sample - a.sample - a.count) & samples_mask);
            missing += jump;
        }
        CHECK(wrong == 0);
        return missing;
    }
};

using Block = Listener::Block;

/* A selected receiver of a library of its own, and a program listening to it */
struct Radio1 {
    explicit Radio1(unsigned char model = SDRPLAY_RSP1_ID, int more = 0)
    {
        Settings s;

        s.usb.reset(usb = new FakeUsb);
        s.lock_prefix = prefix;
        usb->set([&](auto &r) {
            for (int k = 0; k <= more; k++) {
                FakeReceiver &one = r["1:" + std::to_string(k + 1)];

                one.model = model;
                one.serial = "S-" + std::to_string(k + 1);
            }
        });
        Library::get().configure(std::move(s));
        CHECK(sdrplay_api_Open() == sdrplay_api_Success);
        d = select(1);
        CHECK(sdrplay_api_GetDeviceParams(d.dev, &p) == sdrplay_api_Success);
        stream = usb->at("1:1").stream;
        plain_samples();
    }
    ~Radio1()
    {
        CHECK(sdrplay_api_Close() == sdrplay_api_Success);
        CHECK(l.inside == 0);
    }

    /* The samples carry their own numbers, which no correction or filter may touch. After every select,
       as the parameters are new then */
    void plain_samples()
    {
        CHECK(sdrplay_api_GetDeviceParams(d.dev, &p) == sdrplay_api_Success);
        p->rxChannelA->ctrlParams.agc.enable = sdrplay_api_AGC_DISABLE;
        p->rxChannelA->ctrlParams.dcOffset.DCenable = 0;
        p->rxChannelA->ctrlParams.dcOffset.IQenable = 0;
        /* the tuner's filter, with none in software after it */
        p->rxChannelA->tunerParams.bwType = sdrplay_api_BW_1_536;
    }

    sdrplay_api_DeviceT select(int k)
    {
        sdrplay_api_DeviceT x = {};

        std::strcpy(x.SerNo, ("S-" + std::to_string(k)).c_str());
        x.hwVer = usb->at("1:" + std::to_string(k)).model;
        x.tuner = sdrplay_api_Tuner_A;
        x.rspDuoMode = x.hwVer == SDRPLAY_RSPduo_ID ? sdrplay_api_RspDuoMode_Single_Tuner : sdrplay_api_RspDuoMode_Unknown;
        CHECK(sdrplay_api_SelectDevice(&x) == sdrplay_api_Success);
        return x;
    }

    sdrplay_api_ErrT init() { return init(d, l); }
    static sdrplay_api_ErrT init(const sdrplay_api_DeviceT &device, Listener &to)
    {
        sdrplay_api_CallbackFnsT f = {Listener::stream, nullptr, Listener::event};

        return sdrplay_api_Init(device.dev, &f, &to);
    }
    sdrplay_api_ErrT uninit() { return sdrplay_api_Uninit(d.dev); }
    sdrplay_api_ErrT update(unsigned int reasons)
    {
        return sdrplay_api_Update(d.dev, sdrplay_api_Tuner_A, static_cast<sdrplay_api_ReasonForUpdateT>(reasons),
                                  sdrplay_api_Update_Ext1_None);
    }
    double &rf() { return p->rxChannelA->tunerParams.rfFreq.rfHz; }
    int &gr() { return p->rxChannelA->tunerParams.gain.gRdB; }
    double &fs() { return p->devParams->fsFreq.fsHz; }

    FakeUsb *usb;
    sdrplay_api_DeviceT d = {};
    sdrplay_api_DeviceParamsT *p = nullptr;
    std::shared_ptr<FakeStream> stream;
    Listener l;
};

/* A receiver that gets tones, and what the program gets of them */
struct Tones {
    static constexpr double pi = 3.14159265358979323846;
    struct Tone {
        double f, amplitude; /* cycles a sample of the receiver, 16 bit units */
    };

    Radio1 r;
    std::mutex mutex;
    std::vector<Tone> tones; /* by set() once the stream runs */
    int dc_i = 0, dc_q = 0;
    double q_gain = 1;

    Tones()
    {
        r.l.signal = true;
        /* what a slow build can follow */
        r.stream->slower = 6;
        r.stream->signal = [this](uint64_t n, int &i, int &q) {
            /* a little noise, as a real converter has, so that rounding makes no tones */
            noise_ = noise_ * 1664525u + 1013904223u;

            /* signed, as an offset below 0 is */
            double re = dc_i + static_cast<int>((noise_ >> 16) % 129) - 64;
            double im = dc_q + static_cast<int>((noise_ >> 24) % 129) - 64;
            std::lock_guard<std::mutex> lock(mutex);

            for (const Tone &t : tones) {
                const double turns = t.f * static_cast<double>(n % 1000000);

                re += t.amplitude * std::cos(2 * pi * turns);
                im += t.amplitude * q_gain * std::sin(2 * pi * turns);
            }
            i = static_cast<int>(std::lround(re));
            q = static_cast<int>(std::lround(im));
        };
    }

    void set(std::vector<Tone> to)
    {
        std::lock_guard<std::mutex> lock(mutex);

        tones = std::move(to);
    }

    /* The last count samples that came without a break, once there are as many after the
       blocks there are now */
    std::vector<std::complex<double>> take(size_t count)
    {
        size_t from_block;
        std::vector<std::complex<double>> x;

        { std::lock_guard<std::mutex> lock(r.l.mutex); from_block = r.l.blocks.size(); }
        CHECK(r.l.wait([&] {
            size_t run = 0;

            for (size_t k = from_block + 1; k < r.l.blocks.size(); k++) {
                const Block &a = r.l.blocks[k - 1], &b = r.l.blocks[k];

                run = b.number == a.number + a.count && !b.reset ? run + b.count : 0;
            }
            return run >= count;
        }, milliseconds(60000)));

        std::lock_guard<std::mutex> lock(r.l.mutex);

        if (r.l.kept_i.size() < count) return x;
        for (size_t k = r.l.kept_i.size() - count; k < r.l.kept_i.size(); k++) x.emplace_back(r.l.kept_i[k], r.l.kept_q[k]);
        return x;
    }

    /* Of a tone at f cycles a delivered sample, in dB over 1 */
    static double level(const std::vector<std::complex<double>> &x, double f)
    {
        std::complex<double> sum = 0;

        for (size_t k = 0; k < x.size(); k++) {
            /* a window, so that other tones do not leak in */
            const double w = 1 - std::cos(2 * pi * (static_cast<double>(k) + 0.5) / static_cast<double>(x.size()));

            sum += w * x[k] * std::polar(1.0, -2 * pi * f * static_cast<double>(k));
        }
        return 20 * std::log10(std::max(1e-9, std::abs(sum) / static_cast<double>(x.size())));
    }

    sdrplay_api_RxChannelParamsT &c() { return *r.p->rxChannelA; }

private:
    uint32_t noise_ = 1;
};

/* 5.2: the six cases, and one outside them */
static void low_if()
{
    static const struct {
        double fs;
        sdrplay_api_Bw_MHzT bw;
        sdrplay_api_If_kHzT intermediate;
        unsigned int ratio; /* 0: as it comes */
    } cases[] = {
        {6e6, sdrplay_api_BW_1_536, sdrplay_api_IF_1_620, 3}, {6e6, sdrplay_api_BW_0_200, sdrplay_api_IF_1_620, 3},
        {8.192e6, sdrplay_api_BW_1_536, sdrplay_api_IF_2_048, 4}, {8e6, sdrplay_api_BW_1_536, sdrplay_api_IF_2_048, 4},
        {8e6, sdrplay_api_BW_5_000, sdrplay_api_IF_2_048, 4}, {2e6, sdrplay_api_BW_0_200, sdrplay_api_IF_0_450, 4},
        {2e6, sdrplay_api_BW_0_300, sdrplay_api_IF_0_450, 4}, {2e6, sdrplay_api_BW_0_600, sdrplay_api_IF_0_450, 2},
        {2e6, sdrplay_api_BW_1_536, sdrplay_api_IF_0_450, 0}, {8.192e6, sdrplay_api_BW_5_000, sdrplay_api_IF_2_048, 0},
    };

    for (const auto &c : cases) {
        Tones t;
        const double shift = 1000.0 * c.intermediate / c.fs;
        const double up = 20e3 / c.fs; /* 20 kHz above the frequency asked for */

        t.r.fs() = c.fs;
        t.c().tunerParams.bwType = c.bw;
        t.c().tunerParams.ifType = c.intermediate;
        t.c().tunerParams.rfFreq.rfHz = 100e6;
        /* the oscillator is the IF above (Q7): the frequency asked for is the IF below 0 Hz.
           The same on the other side must not come through, nor the converters' offset */
        t.set({{-shift + up, 6000}, {shift - up, 6000}});
        t.dc_i = 900;
        t.dc_q = -700;
        CHECK(t.r.init() == sdrplay_api_Success);
        {
            /* the oscillator the receiver was given */
            const auto tunes = t.r.stream->tunes();

            CHECK(!tunes.empty() && tunes.back().config.if_freq == 1000u * c.intermediate);
            CHECK(!tunes.empty() && tunes.back().config.low_if_auto == 1 && tunes.back().config.frequency == 100000000);
        }

        const auto x = t.take(20000);
        const unsigned int d = c.ratio ? c.ratio : 1;

        if (x.empty()) continue;
        if (c.ratio) {
            CHECK(std::fabs(Tones::level(x, up * d) - 20 * std::log10(6000.0)) < 0.5);
            CHECK(Tones::level(x, -up * d) < 20 * std::log10(6000.0) - 60);
            /* no spike at the centre */
            CHECK(Tones::level(x, 0) < 20 * std::log10(6000.0) - 60);
        } else {
            /* as it comes, with DCenable off: all of it */
            CHECK(std::fabs(Tones::level(x, -shift + up) - 20 * std::log10(6000.0)) < 0.5);
            CHECK(std::fabs(Tones::level(x, shift - up) - 20 * std::log10(6000.0)) < 0.5);
            CHECK(std::fabs(Tones::level(x, 0) - 20 * std::log10(std::hypot(900.0, 700.0))) < 0.5);
        }
        /* the rate: delivered samples for the receiver's, over a stretch without a loss */
        {
            std::lock_guard<std::mutex> lock(t.r.l.mutex);
            const auto &b = t.r.l.blocks;
            size_t first = b.size() - 1;

            while (first > 0 && b[first].number == b[first - 1].number + b[first - 1].count && !b[first].reset) first--;
            CHECK(b.back().number - b[first].number >= 18000);
        }
        CHECK(t.r.uninit() == sdrplay_api_Success);
    }
}

/* 5.3, 6.9, Q8: decimation and the filters, and changes of them while the stream runs */
static void decimation()
{
    Tones t;
    const double full = 20 * std::log10(6000.0);
    auto &d = t.c().ctrlParams.decimation;

    t.r.fs() = 2e6;
    d.enable = 1;
    d.decimationFactor = 4;
    d.wideBandSignal = 1;
    /* one that stays, and one that would fold onto -0.25 of the new rate */
    t.set({{0.3 / 4, 6000}, {0.75 / 4, 6000}});
    CHECK(t.r.init() == sdrplay_api_Success);

    auto x = t.take(20000);

    CHECK(std::fabs(Tones::level(x, 0.3) - full) < 0.5);
    CHECK(Tones::level(x, -0.25) < full - 60);
    CHECK(t.r.l.count(&Block::fs) == 0);

    /* another factor: no new start, fsChanged, and the numbers go on at the new rate */
    const size_t runs = t.r.stream->runs().size(), tunes = t.r.stream->tunes().size();
    size_t before;

    { std::lock_guard<std::mutex> lock(t.r.l.mutex); before = t.r.l.blocks.size(); }
    d.decimationFactor = 8;
    d.wideBandSignal = 0;
    t.set({{0.3 / 8, 6000}, {0.75 / 8, 6000}});
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_Decimation) == sdrplay_api_Success);
    CHECK(t.r.l.wait_flag(&Block::fs, 1));
    x = t.take(20000);
    CHECK(std::fabs(Tones::level(x, 0.3) - full) < 0.5);
    CHECK(Tones::level(x, -0.25) < full - 60);
    CHECK(t.r.stream->runs().size() == runs && t.r.stream->tunes().size() == tunes);
    {
        std::lock_guard<std::mutex> lock(t.r.l.mutex);
        const auto &b = t.r.l.blocks;
        size_t k = before;

        while (k < b.size() && !b[k].fs) k++;
        CHECK(k > 0 && k < b.size() && !b[k].reset && !b[k].rf && !b[k].gr);
        /* what the new filter needs to fill is left out, and counted: under 1 ms */
        if (k > 0 && k < b.size()) CHECK(b[k].number - (b[k - 1].number + b[k - 1].count) < 250);
    }
    CHECK(t.r.l.count(&Block::fs) == 1 && t.r.l.count(&Block::reset) == 1);

    /* the factor that is not one */
    d.decimationFactor = 3;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_Decimation) == sdrplay_api_OutOfRange);
    d.decimationFactor = 8;

    /* bwType at zero IF is a filter here, at any decimation: 200 kHz lets 80 kHz through and not 160 */
    t.c().tunerParams.bwType = sdrplay_api_BW_0_200;
    d.enable = 0;
    t.set({{0.04, 6000}, {-0.08, 6000}});
    CHECK(t.r.update(sdrplay_api_Update_Tuner_BwType | sdrplay_api_Update_Ctrl_Decimation) == sdrplay_api_Success);
    CHECK(t.r.l.wait_flag(&Block::fs, 2));
    x = t.take(20000);
    CHECK(std::fabs(Tones::level(x, 0.04) - full) < 0.5);
    CHECK(Tones::level(x, -0.08) < full - 60);
    /* the tuner still has its 1.536 MHz filter, and was not asked for another */
    CHECK(t.r.stream->runs().size() == runs && t.r.stream->tunes().size() == tunes);
    CHECK(t.r.stream->tunes().back().config.bandwidth == 1536000);

    /* another IF: a new start (6.9), and the delivered rate changes with it */
    t.c().tunerParams.ifType = sdrplay_api_IF_0_450;
    t.set({{-0.225 + 0.01, 6000}});
    CHECK(t.r.update(sdrplay_api_Update_Tuner_IfType) == sdrplay_api_Success);
    CHECK(t.r.l.wait_flag(&Block::reset, 2));
    x = t.take(20000);
    CHECK(std::fabs(Tones::level(x, 0.04) - full) < 0.5);
    CHECK(t.r.stream->runs().size() == runs + 1);
    {
        std::lock_guard<std::mutex> lock(t.r.l.mutex);
        const auto &b = t.r.l.blocks;
        const auto at = std::find_if(b.begin() + 1, b.end(), [](const Block &k) { return k.reset; });

        CHECK(at != b.end() && at->fs);
    }
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* 5.4: DCenable and IQenable, each switched while the stream runs */
static void corrections()
{
    Tones t;
    const double full = 20 * std::log10(6000.0);
    auto &dc = t.c().ctrlParams.dcOffset;

    t.r.fs() = 2e6;
    t.set({{0.11, 6000}});
    t.dc_i = 900;
    t.dc_q = -700;
    t.q_gain = 1.06; /* an image 31 dB down */
    CHECK(t.r.init() == sdrplay_api_Success);

    auto x = t.take(20000);

    CHECK(std::fabs(Tones::level(x, 0) - 20 * std::log10(std::hypot(900.0, 700.0))) < 0.5);
    CHECK(Tones::level(x, -0.11) > full - 33);

    dc.DCenable = 1;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_DCoffsetIQimbalance) == sdrplay_api_Success);
    /* 0.1 s later */
    (void) t.take(200000);
    x = t.take(20000);
    CHECK(Tones::level(x, 0) < 10);
    CHECK(Tones::level(x, -0.11) > full - 33);
    CHECK(std::fabs(Tones::level(x, 0.11) - full) < 0.5);

    dc.IQenable = 1;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_DCoffsetIQimbalance) == sdrplay_api_Success);
    /* 2 s later */
    (void) t.take(4000000);
    x = t.take(20000);
    CHECK(Tones::level(x, 0) < 10);
    CHECK(Tones::level(x, -0.11) < full - 50);
    CHECK(std::fabs(Tones::level(x, 0.11) - full) < 0.5);

    dc.DCenable = dc.IQenable = 0;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_DCoffsetIQimbalance) == sdrplay_api_Success);
    /* no flag says from where: a slow build may still be handing out older samples */
    for (int tries = 0; tries < 50; tries++) {
        x = t.take(20000);
        if (Tones::level(x, 0) > 55) break;
    }
    x = t.take(20000);
    CHECK(Tones::level(x, 0) > 55);
    CHECK(Tones::level(x, -0.11) > full - 33);
    /* none of it restarted anything or raised a flag */
    CHECK(t.r.stream->runs().size() == 1 && t.r.l.count(&Block::reset) == 1 && t.r.l.count(&Block::fs) == 0);
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* 8: the switches of the front end reach the receiver, and the bias-T is off whenever no
   program has it on */
static void board()
{
    {
        Radio1 r(SDRPLAY_RSPdx_ID);
        auto &dx = r.p->devParams->rspDxParams;
        const auto front = [&] { return r.stream->tunes().back().config.frontend; };

        /* at SelectDevice */
        CHECK(r.stream->tunes().size() == 1 && !front().bias && !r.stream->tunes()[0].running);

        dx.antennaSel = sdrplay_api_RspDx_ANTENNA_C;
        dx.biasTEnable = 1;
        dx.rfNotchEnable = 1;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(front().antenna == MIRISDR_ANTENNA_C && front().bias == 1);
        CHECK(front().notch == (MIRISDR_NOTCH_FM | MIRISDR_NOTCH_MW));

        /* each by itself while running, without a new start */
        const auto ext = [&](sdrplay_api_ReasonForUpdateExtension1T x) {
            return sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_A, sdrplay_api_Update_None, x);
        };
        const size_t tunes = r.stream->tunes().size();

        dx.antennaSel = sdrplay_api_RspDx_ANTENNA_B;
        dx.rfNotchEnable = 0;
        dx.rfDabNotchEnable = 1;
        CHECK(ext(sdrplay_api_Update_RspDx_AntennaControl) == sdrplay_api_Success);
        CHECK(r.l.wait([&] { return r.stream->tunes().size() > tunes; }));
        CHECK(r.l.wait_blocks(5));
        /* only what was named */
        CHECK(front().antenna == MIRISDR_ANTENNA_B && front().notch == (MIRISDR_NOTCH_FM | MIRISDR_NOTCH_MW));
        CHECK(ext(static_cast<sdrplay_api_ReasonForUpdateExtension1T>(sdrplay_api_Update_RspDx_RfNotchControl
                                                                      | sdrplay_api_Update_RspDx_RfDabNotchControl))
              == sdrplay_api_Success);
        CHECK(r.l.wait([&] { return r.stream->tunes().back().config.frontend.notch == MIRISDR_NOTCH_DAB; }));
        CHECK(r.stream->runs().size() == 1 && r.l.count(&Block::rf) == 0);

        /* HDR is not built: refused, and nothing changes */
        dx.hdrEnable = 1;
        CHECK(ext(sdrplay_api_Update_RspDx_HdrEnable) == sdrplay_api_NotEnabled);
        dx.hdrEnable = 0;

        /* Uninit puts the bias-T off, with everything else as it was */
        CHECK(r.uninit() == sdrplay_api_Success);
        CHECK(!front().bias && front().antenna == MIRISDR_ANTENNA_B && !r.stream->tunes().back().running);
        /* and Init puts it on again */
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(front().bias == 1);
        dx.biasTEnable = 0;
        CHECK(ext(sdrplay_api_Update_RspDx_BiasTControl) == sdrplay_api_Success);
        CHECK(r.l.wait([&] { return !r.stream->tunes().back().config.frontend.bias; }));
        CHECK(r.uninit() == sdrplay_api_Success);
    }
    {
        /* the RSP2's Hi-Z input: below 30 MHz only, with its own LNA states */
        Radio1 r(SDRPLAY_RSP2_ID);
        auto &t = r.p->rxChannelA->rsp2TunerParams;

        t.amPortSel = sdrplay_api_Rsp2_AMPORT_1;
        r.rf() = 40e6;
        CHECK(r.init() == sdrplay_api_OutOfRange);
        r.rf() = 7.1e6;
        r.p->rxChannelA->tunerParams.gain.LNAstate = 5;
        CHECK(r.init() == sdrplay_api_OutOfRange);
        r.p->rxChannelA->tunerParams.gain.LNAstate = 4;
        r.p->devParams->rsp2Params.extRefOutputEn = 1;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.stream->tunes().back().config.frontend.antenna == MIRISDR_ANTENNA_C);
        CHECK(r.stream->tunes().back().config.frontend.flags == MIRISDR_FRONTEND_REF_OUT);
        CHECK(r.l.wait([&] { return r.l.counted(sdrplay_api_GainChange) == 1; }));
        CHECK(r.l.events.empty() || r.l.events.back().gain.lnaGRdB == 37);
        /* away from the Hi-Z, and 40 MHz is fine */
        t.amPortSel = sdrplay_api_Rsp2_AMPORT_2;
        t.antennaSel = sdrplay_api_Rsp2_ANTENNA_B;
        CHECK(r.update(sdrplay_api_Update_Rsp2_AmPortSelect) == sdrplay_api_Success);
        r.rf() = 40e6;
        CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
        CHECK(r.l.wait_flag(&Block::rf, 1));
        CHECK(r.stream->tunes().back().config.frontend.antenna == MIRISDR_ANTENNA_B);
        /* back to the Hi-Z at 40 MHz: refused, and nothing changed */
        t.amPortSel = sdrplay_api_Rsp2_AMPORT_1;
        CHECK(r.update(sdrplay_api_Update_Rsp2_AmPortSelect) == sdrplay_api_OutOfRange);
        CHECK(r.uninit() == sdrplay_api_Success);
    }
    {
        /* the RSPduo's bias-T is tuner 2's */
        Radio1 r(SDRPLAY_RSPduo_ID);

        r.p->rxChannelA->rspDuoTunerParams.biasTEnable = 1;
        CHECK(r.init() == sdrplay_api_NotEnabled);
        CHECK(std::string(sdrplay_api_GetLastError(&r.d)->message).find("tuner 2") != std::string::npos);
        r.p->rxChannelA->rspDuoTunerParams.biasTEnable = 0;
        r.p->rxChannelA->rspDuoTunerParams.tuner1AmPortSel = sdrplay_api_RspDuo_AMPORT_1;
        r.p->rxChannelA->rspDuoTunerParams.tuner1AmNotchEnable = 1;
        r.rf() = 1e6;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.stream->tunes().back().config.frontend.antenna == MIRISDR_ANTENNA_HIZ);
        CHECK(r.stream->tunes().back().config.frontend.notch == MIRISDR_NOTCH_MW);
        CHECK(r.uninit() == sdrplay_api_Success);
    }
    {
        /* the RSP1 has none of it, and is never told about a bias-T */
        Radio1 r;

        CHECK(r.stream->tunes().empty());
        CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_A, sdrplay_api_Update_Rsp1a_BiasTControl,
                                 sdrplay_api_Update_Ext1_None) != sdrplay_api_Success);
    }
}

/* 7.6 */
static void overload()
{
    Tones t;

    t.r.fs() = 2e6;
    t.set({{0.05, 3000}});
    CHECK(t.r.init() == sdrplay_api_Success);
    (void) t.take(20000);
    CHECK(t.r.l.overloads.empty());

    size_t at;

    { std::lock_guard<std::mutex> lock(t.r.l.mutex); at = t.r.l.blocks.size(); }
    t.set({{0.05, 32600}});
    CHECK(t.r.l.wait([&] { return !t.r.l.overloads.empty(); }));
    {
        std::lock_guard<std::mutex> lock(t.r.l.mutex);

        CHECK(t.r.l.overloads[0].kind == sdrplay_api_Overload_Detected);
        /* within 50 ms of samples, in blocks of 2016 */
        CHECK(t.r.l.overloads[0].blocks <= at + 50);
    }
    /* quiet again: nothing until the program says it heard */
    t.set({{0.05, 3000}});
    (void) t.take(1200000);
    CHECK(t.r.l.overloads.size() == 1);
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_OverloadMsgAck) == sdrplay_api_Success);
    CHECK(t.r.l.wait([&] { return t.r.l.overloads.size() == 2; }));
    CHECK(t.r.l.overloads.size() == 2 && t.r.l.overloads[1].kind == sdrplay_api_Overload_Corrected);
    /* the samples went on all the while, and the gain was left alone */
    CHECK(t.r.l.count(sdrplay_api_GainChange) == 1 && t.r.stream->runs().size() == 1);
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* Waits for the receiver to take the change asked for last, which makes it so many, and then until
   it is time for the next. A program that only went by the clock would send a few at once after the
   computer held it up, and the library makes one of those */
static void stay(Radio1 &r, size_t tunes, Clock::time_point &next, milliseconds time)
{
    const auto late = Clock::now() + std::chrono::seconds(10);

    while (r.stream->tunes().size() < tunes && Clock::now() < late) std::this_thread::sleep_for(std::chrono::microseconds(200));
    CHECK(r.stream->tunes().size() == tunes);
    next = std::max(next + time, Clock::now() + time / 2);
    sleep_on_time(next);
}

/* 7.6, test report 12: the converters clip for a while after each change, which is no overload.
   A real one is found and ends as well while a program retunes all the time */
static void overload_and_retunes()
{
    const double fs = 7.68e6;
    /* what the converters do, by the sample: after a change, and otherwise */
    std::atomic<bool> upset{true}, loud{false};
    std::atomic<int> impulses{0};
    std::atomic<uint64_t> turned{0}; /* the sample from which on loud is as it is now */
    bool was_loud = false;
    Radio1 r(SDRPLAY_RSPdx_ID);

    r.l.signal = true;
    r.fs() = fs;
    r.p->devParams->mode = sdrplay_api_BULK;
    r.stream->slower = unhurried;
    r.stream->signal = [&](uint64_t n, int &i, int &q) {
        const bool now = loud;
        const int a = now || (upset && n - r.stream->shown < static_cast<uint64_t>(fs * 0.001)) ? 32700 : 2000;

        if (now != was_loud) turned = n;
        was_loud = now;
        i = n & 8 ? a : -a;
        q = n & 16 ? a : -a;
        /* one sample, 10 times a second */
        if (impulses && n % 768000 == 0) i = 32767;
    };

    int hops = 0;
    /* a change each so many ms, of everything 7.6 may be upset by */
    const auto hop = [&](int count, int ms) {
        auto next = Clock::now();

        for (int k = 0; k < count; k++, hops++) {
            unsigned int what = sdrplay_api_Update_Tuner_Frf;

            r.rf() = 225e6 + 15e6 * (hops % 3);
            if (hops % 5 == 1) r.p->rxChannelA->tunerParams.gain.LNAstate = static_cast<unsigned char>(hops % 4), what = sdrplay_api_Update_Tuner_Gr;
            if (hops % 5 == 2) r.gr() = 30 + hops % 20, what = sdrplay_api_Update_Tuner_Gr;
            if (hops % 5 == 3) {
                r.p->rxChannelA->tunerParams.bwType = hops % 2 ? sdrplay_api_BW_5_000 : sdrplay_api_BW_1_536;
                what = sdrplay_api_Update_Tuner_BwType;
            }

            const size_t tunes = r.stream->tunes().size();

            CHECK(r.update(what) == sdrplay_api_Success);
            stay(r, tunes + 1, next, milliseconds(ms * unhurried));
        }
    };
    /* when an event came, in seconds of the stream: the number of the block before it */
    const auto when = [&](size_t k) {
        std::lock_guard<std::mutex> lock(r.l.mutex);
        const size_t b = r.l.overloads[k].blocks;

        return b ? r.l.blocks[b - 1].number / fs : 0;
    };
    /* the sample's number, without the first 2 ms, which the program does not get */
    const auto at_turn = [&] { return static_cast<double>(turned - r.stream->runs().back()) / fs - 0.002; };
    const auto events = [&] {
        std::lock_guard<std::mutex> lock(r.l.mutex);

        return r.l.overloads.size();
    };
    const auto wait_events = [&](size_t n) { return r.l.wait([&] { return r.l.overloads.size() >= n; }); };
    const auto acknowledge = [&] { CHECK(r.update(sdrplay_api_Update_Ctrl_OverloadMsgAck) == sdrplay_api_Success); };

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(20));
    /* 100 changes a second, and 125: nothing to report */
    hop(100, 10);
    hop(60, 8);
    CHECK(events() == 0);
    /* Each was made, or stay() would say so. How many flags they give is the computer's matter: when
       it is held up, one can begin before the one ahead of it has settled, and they share a flag */
    CHECK(r.l.wait_flag(&Block::rf, 1) && r.l.wait_flag(&Block::gr, 1));
    /* nor are single samples */
    impulses = 1;
    CHECK(r.l.wait_blocks(static_cast<size_t>(fs / 2 / Delivery::block)));
    impulses = 0;
    CHECK(events() == 0);

    /* clipping all the time, with a program that goes on retuning, and one that does not */
    for (const bool hopping : {true, false}) {
        const size_t had = events();

        loud = true;
        if (hopping) hop(40, 8);
        CHECK(wait_events(had + 1));
        if (events() <= had) return;
        CHECK(r.l.overloads[had].kind == sdrplay_api_Overload_Detected);
        const double loud_at = at_turn();

        CHECK(when(had) - loud_at < 0.05);
        acknowledge();
        /* no second event, and no end to it, from the retunes */
        if (hopping) hop(40, 8);
        CHECK(events() == had + 1);

        loud = false;
        if (hopping) hop(50, 8);
        CHECK(wait_events(had + 2));
        if (events() <= had + 1) return;
        CHECK(r.l.overloads[had + 1].kind == sdrplay_api_Overload_Corrected);
        CHECK(when(had + 1) - at_turn() < 0.2 && when(had + 1) > at_turn() + 0.05);
        acknowledge();
        std::printf("overload%s: told after %.0f ms, its end after %.0f ms\n", hopping ? " while retuning" : "",
                    1e3 * (when(had) - loud_at), 1e3 * (when(had + 1) - at_turn()));
    }
    CHECK(events() == 4);
    CHECK(r.uninit() == sdrplay_api_Success);

    /* from the first sample on */
    loud = true;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(wait_events(5));
    CHECK(r.uninit() == sdrplay_api_Success);
}

/* 7.5, report 12: nor does the AGC take that clipping for a reason to step down. The level is
   right, whatever the gain */
static void agc_and_retunes()
{
    Radio1 r;
    auto &agc = r.p->rxChannelA->ctrlParams.agc;

    r.l.signal = true;
    r.stream->slower = unhurried;
    r.stream->signal = [&](uint64_t n, int &i, int &q) {
        const int a = n - r.stream->shown < 2000 ? 32700 : 2000;

        i = n & 8 ? a : -a;
        q = n & 16 ? a : -a;
    };
    agc.enable = sdrplay_api_AGC_50HZ;
    agc.setPoint_dBfs = -21;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(20));

    auto next = Clock::now();

    for (int k = 0; k < 100; k++) {
        r.rf() = 225e6 + 100e3 * (k % 7);

        const size_t tunes = r.stream->tunes().size();

        CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
        stay(r, tunes + 1, next, milliseconds(10 * unhurried));
    }
    CHECK(r.l.wait_flag(&Block::rf, 1));
    CHECK(r.l.count(sdrplay_api_GainChange) == 1);
    CHECK(r.uninit() == sdrplay_api_Success);
}

/* 7.5 through the library: a tone whose level follows the tuner's gain */
static void agc()
{
    Tones t;
    auto &agc = t.c().ctrlParams.agc;
    const int start_gr = 20;

    t.r.fs() = 2e6;
    t.r.gr() = start_gr;
    agc.enable = sdrplay_api_AGC_50HZ;
    agc.setPoint_dBfs = -30;
    /* -10 dBfs at gRdB 20, which is baseband gain 39 */
    t.r.stream->signal = [&](uint64_t n, int &i, int &q) {
        const double a = 32768 * std::pow(10, (-10 + (t.r.stream->baseband - (MAX_BB_GR - start_gr))) / 20.0);
        const double angle = 2 * Tones::pi * 0.05 * static_cast<double>(n % 1000000);

        i = static_cast<int>(std::lround(a * std::cos(angle)));
        q = static_cast<int>(std::lround(a * std::sin(angle)));
    };
    /* a change takes 25 ms of samples to show, longer than the AGC's window: it must not
       measure the old gain again meanwhile and step twice */
    t.r.stream->delay = 200;
    CHECK(t.r.init() == sdrplay_api_Success);
    CHECK(t.r.l.wait([&] { return t.r.l.counted(sdrplay_api_GainChange) >= 2; }, milliseconds(20000)));
    (void) t.take(2000000);

    const auto x = t.take(20000);
    const double level = Tones::level(x, 0.05) - 20 * std::log10(32768.0);

    CHECK(std::fabs(level - -30) <= 3.5);
    /* told by events, without grChanged, and the program's gRdB left as it was (Q13) */
    CHECK(t.r.l.count(&Block::gr) == 0 && t.r.gr() == start_gr);
    {
        std::lock_guard<std::mutex> lock(t.r.l.mutex);

        CHECK(std::abs(static_cast<int>(t.r.l.events.back().gain.gRdB) - 40) <= 3);
    }
    /* one step did it, and steady: no more changes */
    const size_t changes = t.r.l.count(sdrplay_api_GainChange);

    CHECK(changes == 2);
    t.r.stream->delay = 3;

    (void) t.take(4000000);
    CHECK(t.r.l.count(sdrplay_api_GainChange) == changes);

    /* a retune goes through as without it */
    t.r.rf() = 101e6;
    CHECK(t.r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(t.r.l.wait_flag(&Block::rf, 1));

    /* off: the program's gRdB again, when it names it */
    agc.enable = sdrplay_api_AGC_DISABLE;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_Agc | sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
    CHECK(t.r.l.wait([&] {
        return !t.r.l.events.empty() && t.r.l.events.back().gain.gRdB == static_cast<unsigned int>(start_gr);
    }));
    /* a set point P 2.5.3 does not allow at this rate */
    agc.enable = sdrplay_api_AGC_5HZ;
    agc.setPoint_dBfs = -80;
    CHECK(t.r.update(sdrplay_api_Update_Ctrl_Agc) == sdrplay_api_OutOfRange);
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* T15b: the set point is the level of what the program gets. Here a stronger tone outside
   the 200 kHz the program gets is in the raw samples, and must not hold the gain back */
static void agc_in_band()
{
    Tones t;
    auto &agc = t.c().ctrlParams.agc;
    const int start_gr = 59;

    t.r.fs() = 2e6;
    t.r.gr() = start_gr;
    t.c().tunerParams.bwType = sdrplay_api_BW_0_200;
    agc.enable = sdrplay_api_AGC_50HZ;
    agc.setPoint_dBfs = -20;
    /* in band -30 dBfs at gRdB 59, and outside it, at 600 kHz, -24 */
    t.r.stream->signal = [&](uint64_t n, int &i, int &q) {
        const double g = t.r.stream->baseband - (MAX_BB_GR - start_gr);
        const double in = 32768 * std::pow(10, (-30 + g) / 20.0), out = 32768 * std::pow(10, (-24 + g) / 20.0);
        const double k = static_cast<double>(n % 1000000);
        const double a = 2 * Tones::pi * 0.01 * k, b = 2 * Tones::pi * 0.3 * k;

        i = static_cast<int>(std::lround(in * std::cos(a) + out * std::cos(b)));
        q = static_cast<int>(std::lround(in * std::sin(a) + out * std::sin(b)));
    };
    CHECK(t.r.init() == sdrplay_api_Success);
    CHECK(t.r.l.wait([&] { return t.r.l.counted(sdrplay_api_GainChange) >= 2; }, milliseconds(20000)));
    (void) t.take(2000000);

    const double level = Tones::level(t.take(40000), 0.01) - 20 * std::log10(32768.0);

    CHECK(std::fabs(level - -20) <= 3);
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* T19: the gain the set point wants clips on a strong signal outside the band. One try, then
   it stays under the set point, without turns of clip and step */
static void agc_clip_outside()
{
    Tones t;
    auto &agc = t.c().ctrlParams.agc;
    const int start_gr = 59;

    t.r.fs() = 2e6;
    t.r.gr() = start_gr;
    t.c().tunerParams.bwType = sdrplay_api_BW_0_200;
    agc.enable = sdrplay_api_AGC_50HZ;
    agc.setPoint_dBfs = -20;
    /* in band -30 at 59; outside it -8 at 59, at full scale 8 dB higher */
    t.r.stream->signal = [&](uint64_t n, int &i, int &q) {
        const double g = t.r.stream->baseband - (MAX_BB_GR - start_gr);
        const double in = 32768 * std::pow(10, (-30 + g) / 20.0);
        const double out = std::min(32600.0, 32768 * std::pow(10, (-8 + g) / 20.0));
        const double k = static_cast<double>(n % 1000000);
        const double a = 2 * Tones::pi * 0.01 * k, b = 2 * Tones::pi * 0.3 * k;

        i = static_cast<int>(std::clamp(std::lround(in * std::cos(a) + out * std::cos(b)), -32767L, 32767L));
        q = static_cast<int>(std::clamp(std::lround(in * std::sin(a) + out * std::sin(b)), -32767L, 32767L));
    };
    CHECK(t.r.init() == sdrplay_api_Success);
    /* 3 s, in pieces that a slow build need not deliver without a loss */
    for (int k = 0; k < 12; k++) (void) t.take(500000);
    /* the first event, the step up, the step back */
    CHECK(t.r.l.count(sdrplay_api_GainChange) <= 3);
    {
        std::lock_guard<std::mutex> lock(t.r.l.mutex);

        CHECK(t.r.l.overloads.size() == 1);
    }
    CHECK(t.r.uninit() == sdrplay_api_Success);
}

/* 4.11, 4.12, 5.1, 5.3 to 5.6, 5.9, 5.10, 7.4.1 */
static void plain(double fs, sdrplay_api_TransferModeT mode, bool eight)
{
    Radio1 r;

    r.fs() = fs;
    r.p->devParams->mode = mode;
    if (eight) r.l.samples_mask = 0xffff;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.stream->eight_bits() == eight);
    CHECK(r.p->devParams->samplesPerPkt == Delivery::block);
    CHECK(r.init() == sdrplay_api_AlreadyInitialised);
    /* by what has come, not by the clock: a slow build gets a slower receiver */
    CHECK(r.l.wait([&] {
        uint64_t got = 0;

        for (const Block &b : r.l.blocks) got += b.count;
        return static_cast<double>(got) > fs * 0.12;
    }, milliseconds(20000)));
    CHECK(r.uninit() == sdrplay_api_Success);

    const size_t blocks = r.l.blocks.size();

    CHECK(r.uninit() == sdrplay_api_NotInitialised);
    CHECK(r.l.check_numbers() == 0);
    CHECK(blocks > 20);
    if (!blocks) return;

    const Block &first = r.l.blocks[0];
    Clock::duration longest{0};
    uint64_t samples = 0;

    CHECK(first.reset && first.number == 0 && !first.rf && !first.gr && !first.fs);
    /* what came while the tuner settled */
    CHECK(first.sample == ((r.stream->runs().back() + static_cast<uint64_t>(fs * 0.002)) & r.l.samples_mask));
    CHECK(r.l.count(&Block::reset) == 1);
    CHECK(r.l.count(&Block::rf) == 0 && r.l.count(&Block::gr) == 0 && r.l.count(&Block::fs) == 0);
    for (size_t k = 0; k < blocks; k++) {
        if (k) longest = std::max(longest, r.l.blocks[k].at - r.l.blocks[k - 1].at);
        samples += r.l.blocks[k].count;
    }
    CHECK(longest < milliseconds(20));
    CHECK(static_cast<double>(samples) > fs * 0.1);

    CHECK(r.l.events.size() == 1 && first.events == 1);
    if (r.l.events.size() == 1) {
        const auto &e = r.l.events[0];
        const auto &g = r.p->rxChannelA->tunerParams.gain;

        CHECK(e.what == sdrplay_api_GainChange && e.tuner == sdrplay_api_Tuner_A);
        CHECK(e.gain.gRdB == 50 && e.gain.lnaGRdB == 0);
        CHECK(std::abs(g.gainVals.curr - e.gain.currGain) < 0.01);
        CHECK(std::abs(g.gainVals.max - e.gain.currGain - 30) < 0.01);
    }
    /* a second start counts from 0 again */
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));
    CHECK(r.uninit() == sdrplay_api_Success);
    CHECK(r.l.blocks[blocks].reset && r.l.blocks[blocks].number == 0);
}

/* 5.7, 5.8, 5.5 and the answer to Q2: retunes leave the settling out, and nothing more */
static void retunes(double fs, sdrplay_api_TransferModeT mode, bool with_losses)
{
    Radio1 r;
    const int n = 60;
    std::vector<double> took;
    size_t losses = 0;

    r.fs() = fs;
    r.p->devParams->mode = mode;
    /* so are the limits in time below: in the stream's own time they stay the same */
    r.stream->slower = unhurried;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));
    for (int k = 0; k < n; k++) {
        const bool gain_too = k % 3 == 1;

        r.stream->delay = 1 + k % 5;
        if (with_losses) {
            r.stream->lose_at_flip = 1 + k % 4;
            losses++;
        }
        r.rf() = 100e6 + 50e3 * k;
        if (gain_too) r.gr() = 30 + k % 20;

        const auto asked = Clock::now();

        CHECK(r.update(sdrplay_api_Update_Tuner_Frf | (gain_too ? sdrplay_api_Update_Tuner_Gr : sdrplay_api_Update_None)) == sdrplay_api_Success);
        CHECK(r.l.wait_flag(&Block::rf, static_cast<size_t>(k) + 1));
        took.push_back(seconds_since(asked));
        CHECK(r.l.wait_blocks(2));
    }
    CHECK(r.uninit() == sdrplay_api_Success);

    const auto tunes = r.stream->tunes();
    const unsigned int step = r.stream->packet();
    const uint64_t missing = r.l.check_numbers();
    std::vector<Block> flagged;

    for (const Block &b : r.l.blocks)
        if (b.rf) flagged.push_back(b);
    CHECK(flagged.size() == static_cast<size_t>(n));
    CHECK(tunes.size() == static_cast<size_t>(n) + 1);
    CHECK(r.l.count(&Block::gr) == static_cast<size_t>(n) / 3);
    CHECK(r.l.count(sdrplay_api_GainChange) == static_cast<size_t>(n) / 3 + 1);
    if (flagged.size() != static_cast<size_t>(n) || tunes.size() != static_cast<size_t>(n) + 1) return;

    uint64_t most = 0;

    for (int k = 0; k < n; k++) {
        const uint64_t shows = tunes[static_cast<size_t>(k) + 1].shows;
        const Block &b = flagged[static_cast<size_t>(k)];

        CHECK(tunes[static_cast<size_t>(k) + 1].config.frequency == static_cast<uint32_t>(100e6 + 50e3 * k));
        CHECK(b.gr == (k % 3 == 1));
        /* the new one only when settled, 0.25 ms after at least, and in good time */
        CHECK(b.sample >= shows + static_cast<uint64_t>(fs * 0.00025));
        CHECK(b.sample <= shows + static_cast<uint64_t>(fs * 0.0006) + (with_losses ? 5 * step : 0));
        /* nothing of the old one from the packet in which it was made */
        for (const Block &x : r.l.blocks) {
            if (x.sample + x.count > shows - step && x.sample < b.sample) CHECK(!"a block from in between");
            if (x.sample + x.count <= shows - step) most = std::max(most, x.sample + x.count);
        }
        if (!with_losses) CHECK(most == shows - step);
    }
    CHECK(missing < static_cast<uint64_t>(n * (fs * 0.0006 + 2 * step)) + losses * 5 * step);
    std::sort(took.begin(), took.end());
    /* with nothing but the computer in the way: 100 ms are for an overloaded one */
    CHECK(took[took.size() / 2] < 0.02 * unhurried);
    CHECK(took.back() < 0.1 * unhurried);
    std::printf("%g MS/s%s: request to rfChanged %.1f ms median, %.1f ms most\n", fs / 1e6, with_losses ? ", losses" : "",
                1e3 * took[took.size() / 2], 1e3 * took.back());
}

/* The answer to Q2: a gain change costs no sample, or with the switch what a retune costs */
static void gain_changes(bool gap)
{
#ifdef _WIN32
    _putenv_s("SIMPLERSP_GAIN_GAP", gap ? "1" : "");
#else
    setenv("SIMPLERSP_GAIN_GAP", gap ? "1" : "0", 1);
#endif
    Radio1 r;

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));
    for (int k = 0; k < 30; k++) {
        r.gr() = 20 + k;
        CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
        CHECK(r.l.wait_flag(&Block::gr, static_cast<size_t>(k) + 1));
    }
    /* the same gain again: flag and event all the same */
    CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::gr, 31));
    CHECK(r.uninit() == sdrplay_api_Success);
    CHECK((r.l.check_numbers() > 0) == gap);
    CHECK(r.l.count(&Block::gr) == 31 && r.l.count(&Block::rf) == 0);
    CHECK(r.l.events.size() == 32);

    const auto tunes = r.stream->tunes();

    CHECK(tunes.size() == 31);
    size_t k = 0;

    for (const Block &b : r.l.blocks) {
        if (!b.gr) continue;
        k++;
        /* its event just before it, with the new figures */
        CHECK(b.events == k + 1);
        if (b.events <= r.l.events.size()) {
            const auto &now = r.l.events[b.events - 1].gain, &before = r.l.events[b.events - 2].gain;

            CHECK(now.gRdB == (k < 31 ? 19 + k : 49));
            CHECK(std::abs(now.currGain + now.gRdB - before.currGain - before.gRdB) < 0.1);
        }
        if (k < tunes.size()) {
            CHECK(b.sample >= tunes[k].shows);
            CHECK(b.sample < tunes[k].shows + 1000);
            CHECK(tunes[k].config.gain.baseband == static_cast<int>(59 - (19 + k)));
        }
    }
#ifdef _WIN32
    _putenv_s("SIMPLERSP_GAIN_GAP", "");
#else
    unsetenv("SIMPLERSP_GAIN_GAP");
#endif
}

/* 6.5, 5.8: from several threads and from the callback */
/* 7.1 to 7.4, as libmirisdr's stages make them for each model, without a receiver or a stream */
static void gain_tables()
{
    static const struct {
        unsigned char model;
        int board;
        bool ordered;
    } models[] = {
        {SDRPLAY_RSP1_ID, MIRISDR_HW_DEFAULT, false},   {SDRPLAY_RSP1A_ID, MIRISDR_HW_RSP1A, true},
        {SDRPLAY_RSP1B_ID, MIRISDR_HW_RSP1B, true},     {SDRPLAY_RSP2_ID, MIRISDR_HW_RSP2, false},
        {SDRPLAY_RSPduo_ID, MIRISDR_HW_RSPDUO, true},   {SDRPLAY_RSPdx_ID, MIRISDR_HW_RSPDXR2, true},
        {SDRPLAY_RSPdxR2_ID, MIRISDR_HW_RSPDXR2, true},
    };
    static const double at[] = {0.5e6, 1.9e6,  11.9e6, 12e6,  29e6,  30e6,   49.9e6, 50e6,   55e6,  59.9e6,
                                60e6,  100e6,  249e6,  250e6, 300e6, 419e6,  420e6,  600e6,  999e6, 1000e6,
                                1500e6, 2000e6};
    int states = 0, near = 0;
    double worst = 0;

    /* the rows and where they begin: 7.2 */
    CHECK(Planner::lna_states(SDRPLAY_RSP1_ID, 419.9e6) == std::vector<int>({0, 24, 19, 43}));
    CHECK(Planner::lna_states(SDRPLAY_RSP1_ID, 420e6) == std::vector<int>({0, 7, 19, 26}));
    CHECK(Planner::lna_states(SDRPLAY_RSP1_ID, 1000e6) == std::vector<int>({0, 5, 19, 24}));
    CHECK(Planner::lna_states(SDRPLAY_RSP1A_ID, 59.9e6).size() == 7 && Planner::lna_states(SDRPLAY_RSP1A_ID, 60e6).size() == 10);
    CHECK(Planner::lna_states(SDRPLAY_RSPduo_ID, 59.9e6).size() == 7 && Planner::lna_states(SDRPLAY_RSPduo_ID, 60e6).size() == 10);
    CHECK(Planner::lna_states(SDRPLAY_RSP1B_ID, 49.9e6).size() == 7 && Planner::lna_states(SDRPLAY_RSP1B_ID, 50e6).size() == 10);
    CHECK(Planner::lna_states(SDRPLAY_RSP1A_ID, 100e6) == std::vector<int>({0, 6, 12, 18, 20, 26, 32, 38, 57, 62}));
    CHECK(Planner::lna_states(SDRPLAY_RSP1A_ID, 420e6).back() == 64 && Planner::lna_states(SDRPLAY_RSP1A_ID, 1000e6).size() == 9);
    CHECK(Planner::lna_states(SDRPLAY_RSP2_ID, 100e6) == std::vector<int>({0, 10, 15, 21, 24, 34, 39, 45, 64}));
    CHECK(Planner::lna_states(SDRPLAY_RSP2_ID, 420e6) == std::vector<int>({0, 7, 10, 17, 22, 41}));
    CHECK(Planner::lna_states(SDRPLAY_RSP2_ID, 1500e6) == std::vector<int>({0, 5, 21, 15, 15, 34}));
    {
        static const struct { double hz; size_t count; int sixth, last; } dx[] = {
            {1e6, 19, 15, 60},   {12e6, 20, 15, 60},  {50e6, 25, 20, 80},   {60e6, 27, 15, 84},
            {250e6, 28, 15, 84}, {420e6, 21, 19, 67}, {1000e6, 19, 17, 65},
        };

        for (const auto &row : dx)
            for (int id : {SDRPLAY_RSPdx_ID, SDRPLAY_RSPdxR2_ID}) {
                const unsigned char model = static_cast<unsigned char>(id);
                const std::vector<int> &off = Planner::lna_states(model, row.hz);

                CHECK(off.size() == row.count && off[0] == 0 && off[5] == row.sixth && off.back() == row.last);
                CHECK(Planner::lna_states(model, row.hz - 1).size() != row.count || row.hz == 1e6);
            }
    }
    CHECK(Planner::filter_loss(1536000) == 0 && Planner::filter_loss(5000000) == 8 && Planner::filter_loss(6000000) == 9.7
          && Planner::filter_loss(7000000) == 11 && Planner::filter_loss(8000000) == 12.2);

    for (const auto &m : models) {
        Planner planner(m.board, 0, m.model);

        for (double hz : at) {
            const std::vector<int> &off = Planner::lna_states(m.model, hz);
            Wanted w;
            double top = 0, before = 0, least = 0;

            w.fs_hz = 2e6;
            w.rf_hz = hz;
            w.bandwidth_khz = 1536;
            w.gr_db = 40;
            w.min_gr_db = 20;
            for (size_t k = 0; k < off.size(); k++) {
                w.lna_state = static_cast<int>(k);

                const Plan p = planner.plan(w, true);

                if (!k) top = least = p.gain.now;
                /* 7.3: within 1 dB where the board can, and never far off. The furthest is the
                   last state of the RSP1A and RSPduo just under 1 GHz, where their amplifier has
                   5 dB less to take off than the table wants */
                const double miss = std::abs(top - p.gain.now - off[k]);

                states++;
                near += miss <= 1;
                worst = std::max(worst, miss);
                CHECK(miss <= 5);
                CHECK(p.gain.lna_gr == off[k] && p.gain.gr == 40 && p.lna_state == w.lna_state);
                if (m.ordered && k) CHECK(p.gain.now <= before);
                before = p.gain.now;
                least = std::min(least, p.gain.now);
                /* 7.4.7 */
                CHECK(p.gain.most == top + 20);
                CHECK(p.tune.gain.baseband == 19);
            }
            /* the least there is in the band, at the most reduction of the IF too */
            w.lna_state = 0;
            CHECK(planner.plan(w, true).gain.least == least - 19);

            /* 7.4.3 */
            for (int gr = 20; gr <= 59; gr++) {
                w.gr_db = gr;
                CHECK(std::abs(planner.plan(w, true).gain.now + gr - top - 40) < 0.1);
            }
            w.gr_db = 40;

            /* 7.1: a state the band does not have. Named, it is a mistake. Left over from
               another band, the last one takes its place */
            w.lna_state = static_cast<int>(off.size());
            try {
                (void) planner.plan(w, true);
                CHECK(!"refused");
            } catch (const Refused &e) {
                CHECK(e.err == sdrplay_api_OutOfRange);
            }
            const Plan last = planner.plan(w, false);

            CHECK(last.lna_state == static_cast<int>(off.size()) - 1 && last.gain.lna_gr == off.back());

            /* 7.4.5: a wide filter costs gain, and the figure says so */
            w.lna_state = 0;
            w.fs_hz = 8e6;
            w.bandwidth_khz = 8000;
            CHECK(std::abs(planner.plan(w, true).gain.now - (top - 12.2)) < 0.01);
        }
    }
    /* The tester's report 2, T7: the RSPdx's amplifier has 4 dB less from 60 to 250 MHz than
       libmirisdr's figure, which is the RSPdx-R2's. Elsewhere, and on the R2, nothing changes */
    {
        Planner dx(MIRISDR_HW_RSPDXR2, 0, SDRPLAY_RSPdx_ID), r2(MIRISDR_HW_RSPDXR2, 0, SDRPLAY_RSPdxR2_ID);
        Wanted w;

        w.fs_hz = 2e6;
        w.bandwidth_khz = 1536;
        w.gr_db = w.min_gr_db = 20;
        for (double hz : {59e6, 60e6, 162.4e6, 249e6, 250e6, 600e6}) {
            const bool less = hz >= 60e6 && hz < 250e6;

            w.rf_hz = hz;
            w.lna_state = 0;
            CHECK(r2.plan(w, true).gain.now - dx.plan(w, true).gain.now == (less ? 4 : 0));
            /* each state stays as near to the table, counted from its own top */
            for (size_t k = 0; k < Planner::lna_states(SDRPLAY_RSPdx_ID, hz).size(); k++) {
                w.lna_state = static_cast<int>(k);
                CHECK(std::abs(dx.plan(w, true).gain.now + Planner::lna_states(SDRPLAY_RSPdx_ID, hz)[k] - (dx.plan(w, true).gain.most)) <= 1);
            }
        }
    }
    CHECK(near * 10 >= states * 9);
    std::printf("LNA states: %d of %d within 1 dB of the table, the worst %.0f dB off\n", near, states, worst);
}

/* 7.1 to 7.4 on a stream: states, their events, a band with fewer of them, a wider filter */
static void lna_states()
{
    Radio1 r(SDRPLAY_RSPdx_ID);
    auto &gain = r.p->rxChannelA->tunerParams.gain;
    const std::vector<int> off = Planner::lna_states(SDRPLAY_RSPdx_ID, 100e6);
    const auto last = [&] { std::lock_guard<std::mutex> lock(r.l.mutex); return r.l.events.back().gain; };

    r.fs() = 6e6;
    r.rf() = 100e6;
    r.gr() = 40;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));

    const double top = last().currGain;

    CHECK(last().lnaGRdB == 0 && last().gRdB == 40);
    CHECK(gain.gainVals.curr == static_cast<float>(top) && gain.gainVals.max == static_cast<float>(top + 20));
    for (size_t k = 1; k < off.size(); k++) {
        gain.LNAstate = static_cast<unsigned char>(k);
        CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
        CHECK(r.l.wait_flag(&Block::gr, k));
        CHECK(last().lnaGRdB == static_cast<unsigned int>(off[k]) && last().gRdB == 40);
        CHECK(std::abs(top - last().currGain - off[k]) <= 1);
        CHECK(gain.gainVals.curr == static_cast<float>(last().currGain));
    }
    CHECK(gain.gainVals.min == static_cast<float>(last().currGain - 19));
    /* the pads and the amplifier went to the receiver with them */
    CHECK(r.stream->tunes().back().config.frontend.attenuator > 0 && r.stream->tunes().back().config.gain.amp_bypass == 1);

    /* one too many: refused, and nothing happens */
    const size_t tunes = r.stream->tunes().size(), events = r.l.count(sdrplay_api_GainChange);

    gain.LNAstate = static_cast<unsigned char>(off.size());
    CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_OutOfRange);
    gain.LNAstate = static_cast<unsigned char>(off.size() - 1);

    /* inside the band the gain stays, and no event says otherwise */
    r.rf() = 101e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 1));
    CHECK(r.l.count(sdrplay_api_GainChange) == events);
    CHECK(r.stream->tunes().size() == tunes + 1);

    /* to a band with fewer states: its last one, and the event tells */
    const std::vector<int> uhf = Planner::lna_states(SDRPLAY_RSPdx_ID, 600e6);

    CHECK(uhf.size() < off.size());
    r.rf() = 600e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 2));
    CHECK(r.l.count(sdrplay_api_GainChange) == events + 1);
    CHECK(last().lnaGRdB == static_cast<unsigned int>(uhf.back()));
    /* the program has not corrected its state yet, and now names it */
    CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_OutOfRange);
    gain.LNAstate = 2;
    CHECK(r.update(sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::gr, off.size()));
    CHECK(last().lnaGRdB == static_cast<unsigned int>(uhf[2]));

    /* 6.9, 7.4.5: a wider filter without a restart, and the gain figure follows */
    const double narrow = last().currGain;

    r.p->rxChannelA->tunerParams.bwType = sdrplay_api_BW_8_000;
    CHECK(r.update(sdrplay_api_Update_Tuner_BwType) == sdrplay_api_Success);
    CHECK(r.l.wait([&] { return r.l.events.size() == events + 3; }));
    CHECK(std::abs(last().currGain - (narrow - 12.2)) < 0.01);
    CHECK(r.stream->tunes().back().config.bandwidth == 8000000);

    CHECK(r.uninit() == sdrplay_api_Success);
    CHECK(r.l.count(&Block::reset) == 1 && r.stream->runs().size() == 1);
    /* 5.x, Q2: gain steps alone leave nothing out. The two retunes do */
    CHECK(r.l.count(&Block::gr) == off.size() && r.l.count(&Block::rf) == 2);
}

static void many_updates()
{
    Radio1 r;
    std::vector<std::thread> threads;
    std::atomic<int> refused{0}, from_callback{0};

    CHECK(r.init() == sdrplay_api_Success);
    {
        std::lock_guard<std::mutex> lock(r.l.mutex);

        r.l.on_block = [&] {
            if (from_callback < 100) refused += r.update(sdrplay_api_Update_Tuner_Gr) != sdrplay_api_Success;
            from_callback++;
        };
    }
    r.rf() = 123e6;
    for (int t = 0; t < 4; t++)
        threads.emplace_back([&] {
            for (int k = 0; k < 200; k++) {
                const auto t0 = Clock::now();

                refused += r.update(sdrplay_api_Update_Tuner_Frf) != sdrplay_api_Success;
                if (seconds_since(t0) > 0.5) refused++;
            }
        });
    for (std::thread &t : threads) t.join();
    CHECK(refused == 0);
    CHECK(r.l.wait([&] { return from_callback >= 100; }));

    /* the last one wins, and is confirmed */
    const size_t flags = r.l.count(&Block::rf);

    CHECK(flags >= 1 && flags <= 800);
    r.rf() = 124e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait([&] { return !r.stream->tunes().empty() && r.stream->tunes().back().config.frequency == 124000000; }));
    CHECK(r.l.wait_blocks(40));
    CHECK(r.uninit() == sdrplay_api_Success);
    (void) r.l.check_numbers();

    /* after its tune exactly one block with the flag, and then no more */
    uint64_t shows = 0;
    size_t after = 0;

    for (const auto &t : r.stream->tunes())
        if (t.config.frequency == 124000000 && !shows) shows = t.shows;
    for (const Block &b : r.l.blocks) after += b.rf && b.sample >= shows;
    CHECK(after == 1);
}

/* 5.8, 6.8: faster than the receiver can follow. Later ones overtake, none gets stuck */
static void rapid_updates(bool with_losses)
{
    Radio1 r;
    double longest = 0;
    const int n = 400;

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));
    for (int k = 1; k <= n; k++) {
        if (with_losses && k % 20 == 0) r.stream->lose = 3;
        r.rf() = 100e6 + 10e3 * k;
        if (k % 2) r.gr() = 20 + k % 40;

        const auto t = Clock::now();

        CHECK(r.update(k % 2 ? sdrplay_api_Update_Tuner_Frf | sdrplay_api_Update_Tuner_Gr : sdrplay_api_Update_Tuner_Frf)
              == sdrplay_api_Success);
        longest = std::max(longest, seconds_since(t));
        sleep_on_time(Clock::now() + std::chrono::microseconds(300));
    }
    const auto asked = Clock::now();

    CHECK(r.l.wait([&] { return r.stream->tunes().back().config.frequency == 100e6 + 10e3 * n; }));
    const auto tunes = r.stream->tunes();
    const uint64_t last = tunes.back().shows;

    CHECK(r.l.wait([&] { return !r.l.blocks.empty() && r.l.blocks.back().sample > last + 2000; }));
    CHECK(seconds_since(asked) < 0.1);
    CHECK(r.uninit() == sdrplay_api_Success);
    (void) r.l.check_numbers();

    /* a flag for each tune the program got samples of, at the first of them */
    CHECK(tunes.size() > 50 && tunes.size() < static_cast<size_t>(n));
    for (size_t k = 1; k < tunes.size(); k++) {
        const uint64_t end = k + 1 < tunes.size() ? tunes[k + 1].shows : UINT64_MAX;
        int flags = 0, blocks = 0;

        for (const Block &b : r.l.blocks)
            if (b.sample >= tunes[k].shows && b.sample < end) {
                CHECK(b.rf == (blocks == 0));
                blocks++;
                flags += b.rf;
            }
        CHECK(flags == (blocks > 0));
    }
    CHECK(r.stream->runs().size() == 1);
    std::printf("400 updates in a hurry%s: %zu tunes, longest call %.2f ms\n", with_losses ? ", losses" : "", tunes.size(),
                1e3 * longest);
}

/* 5.3, 5.5, 10.4 */
static void losses_and_slow_callbacks()
{
    Radio1 r;

    r.fs() = 10e6;
    r.l.samples_mask = 0xffff;
    /* every sample has to get through here, in the slowest build too */
    r.stream->slower = 8;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(3));
    for (int n : {1, 2, 15, 16, 17, 40}) {
        r.stream->lose = n;
        CHECK(r.l.wait_blocks(30));
    }
    CHECK(r.l.check_numbers() == (1 + 2 + 15 + 16 + 17 + 40) * 504);
    r.stream->slower = unhurried;

    /* 25 ms now and then costs nothing: the ring holds 200 ms. Both longer when the stream is slower */
    std::atomic<int> slow{0}, ms{25 * unhurried};
    {
        std::lock_guard<std::mutex> lock(r.l.mutex);

        r.l.on_block = [&] {
            if (slow > 0) {
                slow--;
                std::this_thread::sleep_for(milliseconds(ms));
            }
        };
    }
    for (int k = 0; k < 5; k++) {
        slow = 1;
        std::this_thread::sleep_for(milliseconds(150 * unhurried));
    }
    CHECK(r.l.check_numbers() == (1 + 2 + 15 + 16 + 17 + 40) * 504);

    /* half a second does. The change meanwhile is not forgotten */
    r.stream->slower = 1;
    ms = 500;
    slow = 1;
    std::this_thread::sleep_for(milliseconds(20));
    r.rf() = 99e6;
    r.gr() = 33;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf | sdrplay_api_Update_Tuner_Gr) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 1));
    /* until it has caught up */
    std::this_thread::sleep_for(milliseconds(800));
    CHECK(r.l.check_numbers() > 1000000);
    CHECK(r.l.count(&Block::rf) == 1 && r.l.count(&Block::gr) == 1 && r.l.count(&Block::reset) == 1);
    CHECK(r.l.count(sdrplay_api_GainChange) == 2);
    CHECK(r.uninit() == sdrplay_api_Success);
}

/* 5.6, 6.9, the answer to Q8 */
static void rates()
{
    Radio1 r;

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(20));

    /* with a frequency in the same call: all on one block */
    const auto before = Clock::now();

    r.fs() = 6e6;
    r.rf() = 77e6;
    CHECK(r.update(sdrplay_api_Update_Dev_Fs | sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::fs, 1));

    const double took = seconds_since(before);

    CHECK(r.l.wait_blocks(5));
    {
        std::lock_guard<std::mutex> lock(r.l.mutex);

        for (size_t k = 1; k < r.l.blocks.size(); k++) {
            const Block &a = r.l.blocks[k - 1], &b = r.l.blocks[k];

            if (!b.fs) continue;
            CHECK(b.reset && b.rf && !b.gr);
            /* goes on, with the time without samples counted */
            CHECK(b.number > a.number + a.count);
            CHECK(b.number - a.number - a.count < static_cast<uint32_t>(6e6 * took));
        }
    }
    /* the same rate again: no restart, but the flag */
    CHECK(r.update(sdrplay_api_Update_Dev_Fs) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::fs, 2));
    CHECK(r.l.count(&Block::reset) == 2 && r.l.count(&Block::fs) == 2 && r.l.count(&Block::rf) == 1);

    /* S11: a clock that runs fast is told less */
    r.p->devParams->ppm = 100;
    CHECK(r.update(sdrplay_api_Update_Dev_Ppm) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::fs, 3));
    CHECK(r.l.count(&Block::reset) == 3);
    CHECK(r.stream->tunes().back().config.frequency == 76992301);
    CHECK(r.stream->runs().size() == 3);
    CHECK(r.uninit() == sdrplay_api_Success);
    (void) r.l.check_numbers();
}

/* As a C program can */
template <typename E> static void put(E &field, int value)
{
    static_assert(sizeof value == sizeof field, "enums are ints");
    std::memcpy(&field, &value, sizeof value);
}

/* 4.11, 5.1, 6.1 to 6.4 and 2.6: what is refused, and that it changes nothing */
static void wrong_values()
{
    Radio1 r(SDRPLAY_RSP1A_ID);
    sdrplay_api_DeviceParamsT &p = *r.p;
    sdrplay_api_TunerParamsT &t = p.rxChannelA->tunerParams;
    const sdrplay_api_DevParamsT good_d = *p.devParams;
    const sdrplay_api_RxChannelParamsT good_c = *p.rxChannelA;
    const double nan = std::nan("");

    struct Case {
        sdrplay_api_ErrT err;
        unsigned int reasons;
        std::function<void()> set;
    };
    const std::vector<Case> cases = {
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Dev_Fs, [&] { r.fs() = 1999999; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Dev_Fs, [&] { r.fs() = 10660001; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Dev_Fs, [&] { r.fs() = nan; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Dev_Ppm, [&] { p.devParams->ppm = 1001; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Dev_Ppm, [&] { p.devParams->ppm = nan; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Frf, [&] { r.rf() = 0; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Frf, [&] { r.rf() = -1; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Frf, [&] { r.rf() = 2000000001.0; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Frf, [&] { r.rf() = nan; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Gr, [&] { r.gr() = 19; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_Gr, [&] { r.gr() = 60; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_GrLimits,
         [&] { put(t.gain.minGr, 10); }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_BwType, [&] { t.bwType = sdrplay_api_BW_Undefined; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Tuner_IfType, [&] { t.ifType = sdrplay_api_IF_Undefined; }},
        {sdrplay_api_OutOfRange, sdrplay_api_Update_Ctrl_Decimation, [&] {
             p.rxChannelA->ctrlParams.decimation.enable = 1;
             p.rxChannelA->ctrlParams.decimation.decimationFactor = 3;
         }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Tuner_LoMode, [&] { t.loMode = sdrplay_api_LO_120MHz; }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Dev_SyncUpdate, [&] { p.devParams->syncUpdate.period = 1; }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Tuner_Frf, [&] { t.rfFreq.syncUpdate = 1; }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Tuner_Gr, [&] { t.gain.syncUpdate = 1; }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Dev_Fs, [&] { p.devParams->fsFreq.syncUpdate = 1; }},
        {sdrplay_api_NotEnabled, sdrplay_api_Update_Ctrl_AdsbMode,
         [&] { p.rxChannelA->ctrlParams.adsbMode = sdrplay_api_ADSB_NO_DECIMATION_LOWPASS; }},
    };
    const auto put_back = [&] {
        const unsigned int packet = p.devParams->samplesPerPkt;
        const auto values = t.gain.gainVals;

        *p.devParams = good_d;
        *p.rxChannelA = good_c;
        p.devParams->samplesPerPkt = packet;
        t.gain.gainVals = values;
    };

    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_NotInitialised);
    for (const Case &c : cases) {
        c.set();
        CHECK(r.init() == c.err);
        CHECK(*sdrplay_api_GetLastError(&r.d)->message);
        put_back();
    }
    put(p.devParams->mode, 7);
    CHECK(r.init() == sdrplay_api_OutOfRange);
    put_back();
    {
        sdrplay_api_CallbackFnsT none = {};

        CHECK(sdrplay_api_Init(r.d.dev, &none, nullptr) == sdrplay_api_InvalidParam);
    }
    /* the receiver has heard nothing of all this: only, at SelectDevice, that its bias-T is off */
    CHECK(r.stream->tunes().size() == 1 && r.stream->runs().empty());
    CHECK(!r.stream->tunes().empty() && !r.stream->tunes()[0].config.frontend.bias);

    CHECK(r.init() == sdrplay_api_Success);
    for (const Case &c : cases) {
        c.set();
        /* a good one next to it does not count either (6.2) */
        p.rxChannelA->tunerParams.bwType = c.reasons == sdrplay_api_Update_Tuner_BwType ? t.bwType : sdrplay_api_BW_8_000;
        CHECK(r.update(c.reasons | sdrplay_api_Update_Tuner_BwType) == c.err);
        put_back();
    }
    CHECK(r.update(sdrplay_api_Update_Rsp2_BiasTControl) == sdrplay_api_InvalidParam);
    CHECK(r.update(sdrplay_api_Update_Master_Spare_1) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_A, sdrplay_api_Update_None, sdrplay_api_Update_RspDx_HdrBw)
          == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_B, sdrplay_api_Update_Tuner_Frf, sdrplay_api_Update_Ext1_None)
          == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_Neither, sdrplay_api_Update_Tuner_Frf,
                             sdrplay_api_Update_Ext1_None) == sdrplay_api_InvalidParam);

    /* 6.1: only what is named. The frequency is changed, and wrong, but not named */
    r.rf() = -5;
    r.gr() = 40;
    CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_Both, sdrplay_api_Update_Tuner_Gr, sdrplay_api_Update_Ext1_None)
          == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::gr, 1));
    /* 6.10: accepted, without effect */
    CHECK(r.update(sdrplay_api_Update_Dev_ResetFlags | sdrplay_api_Update_Ctrl_OverloadMsgAck
                   | sdrplay_api_Update_Tuner_DcOffset) == sdrplay_api_Success);
    CHECK(r.update(sdrplay_api_Update_None) == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(10));
    CHECK(r.uninit() == sdrplay_api_Success);

    const auto tunes = r.stream->tunes();

    /* at SelectDevice, Init and the gain */
    CHECK(tunes.size() == 3);
    if (tunes.size() == 3) {
        CHECK(tunes[2].config.frequency == 200000000 && tunes[2].config.bandwidth == 1536000);
        CHECK(tunes[2].config.gain.baseband == 19);
    }
    CHECK(r.l.count(&Block::rf) == 0 && r.stream->runs().size() == 1);

    /* both ends of the ranges */
    put_back();
    for (const double f : {1.0, 2000000000.0}) {
        r.rf() = f;
        p.devParams->ppm = f > 1 ? -1000 : 1000;
        t.gain.minGr = sdrplay_api_EXTENDED_MIN_GR;
        r.gr() = f > 1 ? 0 : 59;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.uninit() == sdrplay_api_Success);
    }
}

/* 4.12, 4.13, the answers to S3 and Q5 */
static void ends()
{
    {
        Radio1 r;
        std::atomic<int> tried{0}, as_expected{0};
        std::atomic<bool> returned{false};

        {
            std::lock_guard<std::mutex> lock(r.l.mutex);

            r.l.on_block = [&] {
                if (tried++) {
                    /* a long callback, which the Uninit below falls into */
                    std::this_thread::sleep_for(milliseconds(300));
                    returned = true;
                    return;
                }
                sdrplay_api_DeviceT same = r.d;

                as_expected += r.uninit() == sdrplay_api_Fail;
                as_expected += r.init() == sdrplay_api_Fail;
                as_expected += sdrplay_api_ReleaseDevice(&same) == sdrplay_api_Fail;
                as_expected += sdrplay_api_Close() == sdrplay_api_Fail;
            };
        }
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait([&] { return tried >= 2; }));
        CHECK(as_expected == 4);
        CHECK(r.uninit() == sdrplay_api_Success);
        CHECK(returned && r.l.inside == 0);

        const size_t n = r.l.blocks.size();

        std::this_thread::sleep_for(milliseconds(50));
        CHECK(r.l.blocks.size() == n);

        /* a receiver that does not let go */
        r.l.on_block = nullptr;
        r.stream->ignore_cancel = 2500;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait_blocks(2));

        const auto t = Clock::now();

        CHECK(r.uninit() == sdrplay_api_Success);
        CHECK(seconds_since(t) < 2);
        CHECK(r.l.inside == 0);
        r.stream->ignore_cancel = 0;
        CHECK(r.init() == sdrplay_api_Success); /* it has let go by now */
        CHECK(r.l.wait_blocks(2));
        /* and Close with the stream on, in a callback that waits for the library */
        std::lock_guard<std::mutex> lock(r.l.mutex);

        r.l.on_block = [] {
            sdrplay_api_DeviceT d[4];
            unsigned int k;

            (void) sdrplay_api_GetDevices(d, &k, 4);
        };
    }
    {
        Radio1 r;

        CHECK(r.init() == sdrplay_api_Success);
        CHECK(sdrplay_api_ReleaseDevice(&r.d) == sdrplay_api_Success);
        const size_t n = r.l.blocks.size();

        std::this_thread::sleep_for(milliseconds(20));
        CHECK(r.l.blocks.size() == n);
        r.d = r.select(1);
        r.plain_samples();
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait_blocks(2));
    }
    Radio1 r;

    for (int k = 0; k < 50; k++) {
        CHECK(r.init() == sdrplay_api_Success);
        if (k % 2) CHECK(r.l.wait_blocks(1));
        CHECK(r.uninit() == sdrplay_api_Success);
    }
}

/* 10.2, 10.3 as far as they are built, and the answer to Q4 */
static void failures()
{
    Radio1 r;

    /* one lost setting is made good */
    CHECK(r.init() == sdrplay_api_Success);
    r.stream->refuse = 1;
    r.rf() = 101e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 1));
    CHECK(r.l.count(&Block::reset) == 1);

    /* two: a restart, and the program still gets its flag */
    r.stream->refuse = 2;
    r.rf() = 102e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 2));
    CHECK(r.l.count(&Block::reset) == 2);
    CHECK(std::strstr(sdrplay_api_GetLastError(&r.d)->message, "did not take a change") != nullptr);
    CHECK(r.stream->tunes().back().config.frequency == 102000000);

    /* no samples for 1 s, then they come again */
    CHECK(r.l.wait_blocks(5));
    const auto stalled = Clock::now();

    r.stream->stall = true;
    std::this_thread::sleep_for(milliseconds(1200));
    r.stream->stall = false;
    CHECK(r.l.wait_flag(&Block::reset, 3));
    CHECK(r.l.wait_blocks(2));
    {
        std::lock_guard<std::mutex> lock(r.l.mutex);

        for (size_t k = 1; k < r.l.blocks.size(); k++) {
            const Block &a = r.l.blocks[k - 1], &b = r.l.blocks[k];

            if (!b.reset || b.at < stalled) continue;
            const double gap = (b.number - a.number - a.count) / 2e6;

            CHECK(gap > 1.0 && gap < seconds_since(stalled));
            CHECK(!b.rf && !b.gr && !b.fs);
        }
    }

    /* for good: one event */
    r.stream->stall = true;
    CHECK(r.l.wait([&] {
        return std::any_of(r.l.events.begin(), r.l.events.end(),
                           [](const auto &e) { return e.what == sdrplay_api_DeviceFailure; });
    }, milliseconds(8000)));
    std::this_thread::sleep_for(milliseconds(1200));
    CHECK(r.l.count(sdrplay_api_DeviceFailure) == 1);
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Fail);
    CHECK(r.uninit() == sdrplay_api_Success);

    /* 4.11: an Init that fails, and one that works */
    r.stream->stall = false;
    r.stream->die = 3;
    CHECK(r.init() == sdrplay_api_HwError);
    CHECK(std::strstr(sdrplay_api_GetLastError(&r.d)->message, "USB stream ended") != nullptr);
    CHECK(r.uninit() == sdrplay_api_NotInitialised);
    r.stream->die = 1;
    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(2));
    CHECK(r.uninit() == sdrplay_api_Success);
}

/* 10.2: a second failure in a row opens the receiver again */
static void reopen()
{
    Radio1 r;

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(r.l.wait_blocks(5));
    CHECK(r.usb->at("1:1").opens == 1);
    /* the stall is one failure, the run that dies at once a second */
    r.stream->die = 1;
    r.stream->stall = true;
    std::this_thread::sleep_for(milliseconds(1100));
    r.stream->stall = false;
    CHECK(r.l.wait_flag(&Block::reset, 2));
    CHECK(r.l.wait_blocks(3));
    CHECK(r.usb->at("1:1").opens == 2 && r.usb->at("1:1").closes == 1);
    CHECK(r.l.count(sdrplay_api_DeviceFailure) == 0);
    /* with everything set again */
    CHECK(r.stream->tunes().back().config.frequency == static_cast<uint32_t>(r.rf()));
    CHECK(r.uninit() == sdrplay_api_Success);
}

/* 10.1 */
static void unplugged()
{
    {
        Radio1 r(SDRPLAY_RSPdx_ID);

        r.p->devParams->rspDxParams.biasTEnable = 1;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait_blocks(5));

        const auto at = Clock::now();
        const size_t tunes = r.stream->tunes().size();

        r.stream->unplugged = true;
        CHECK(r.l.wait([&] { return r.l.counted(sdrplay_api_DeviceRemoved) == 1; }, milliseconds(3000)));
        CHECK(seconds_since(at) < 1.0);
        std::this_thread::sleep_for(milliseconds(1500));
        CHECK(r.l.count(sdrplay_api_DeviceRemoved) == 1 && r.l.count(sdrplay_api_DeviceFailure) == 0);
        /* nothing more sent to it, and not opened again */
        CHECK(r.stream->tunes().size() == tunes && r.usb->at("1:1").opens == 1);
        r.rf() = 101e6;
        CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Fail);
        CHECK(std::strstr(sdrplay_api_GetLastError(&r.d)->message, "unplugged") != nullptr);
        CHECK(r.uninit() == sdrplay_api_Success);
        /* an Init now says why it cannot */
        CHECK(r.init() == sdrplay_api_HwError);
        CHECK(std::strstr(sdrplay_api_GetLastError(&r.d)->message, "unplugged") != nullptr);
        CHECK(sdrplay_api_ReleaseDevice(&r.d) == sdrplay_api_Success);

        /* and it is not listed */
        sdrplay_api_DeviceT list[4];
        unsigned int n = 9;

        CHECK(sdrplay_api_GetDevices(list, &n, 4) == sdrplay_api_Success);
        CHECK(n == 0);
        /* plugged in again: there, and it works */
        r.stream->unplugged = false;
        CHECK(sdrplay_api_GetDevices(list, &n, 4) == sdrplay_api_Success);
        CHECK(n == 1);
        r.d = r.select(1);
        r.plain_samples();
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait_blocks(3));
        CHECK(r.uninit() == sdrplay_api_Success);
    }
    {
        /* while Init waits */
        Radio1 r;

        r.stream->unplugged = true;
        CHECK(r.init() == sdrplay_api_HwError);
        CHECK(r.l.count(sdrplay_api_DeviceRemoved) == 0);
    }
}

/* 2.5, 8, P 3.18 to 3.20: the RSPduo in single tuner mode */
static void duo()
{
    {
        Radio1 r(SDRPLAY_RSPduo_ID);
        const auto last = [&] { return r.stream->tunes().back(); };
        auto &a = *r.p->rxChannelA;
        auto &b = *r.p->rxChannelB;

        /* not before Init */
        CHECK(sdrplay_api_SwapRspDuoActiveTuner(r.d.dev, &r.d.tuner, sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_NotInitialised);

        a.tunerParams.rfFreq.rfHz = 7.1e6;
        a.tunerParams.gain.gRdB = 33;
        a.tunerParams.gain.LNAstate = 2;
        a.rspDuoTunerParams.tuner1AmPortSel = sdrplay_api_RspDuo_AMPORT_1;
        CHECK(r.init() == sdrplay_api_Success);
        CHECK(r.l.wait_blocks(3));
        CHECK(last().config.frontend.antenna == MIRISDR_ANTENNA_HIZ);

        /* A on its Hi-Z to B: the same settings, without the Hi-Z, which B has not */
        CHECK(sdrplay_api_SwapRspDuoActiveTuner(r.d.dev, &r.d.tuner, sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_Success);
        CHECK(r.d.tuner == sdrplay_api_Tuner_B);
        CHECK(b.tunerParams.rfFreq.rfHz == 7.1e6 && b.tunerParams.gain.gRdB == 33 && b.tunerParams.gain.LNAstate == 2);
        CHECK(last().config.frequency == 7100000 && last().config.frontend.antenna != MIRISDR_ANTENNA_HIZ);
        CHECK(r.stream->runs().size() == 2);
        CHECK(r.l.wait_flag(&Block::reset, 2));
        /* the program names tuner B now, and A is refused */
        b.tunerParams.rfFreq.rfHz = 7.2e6;
        CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_B, sdrplay_api_Update_Tuner_Frf, sdrplay_api_Update_Ext1_None)
              == sdrplay_api_Success);
        CHECK(r.l.wait_flag(&Block::rf, 1));
        CHECK(r.update(sdrplay_api_Update_Tuner_Frf) != sdrplay_api_Success);
        /* tuner 2's bias-T */
        b.rspDuoTunerParams.biasTEnable = 1;
        CHECK(sdrplay_api_Update(r.d.dev, sdrplay_api_Tuner_B, sdrplay_api_Update_RspDuo_BiasTControl,
                                 sdrplay_api_Update_Ext1_None) == sdrplay_api_Success);
        CHECK(r.l.wait([&] { return r.stream->tunes().back().config.frontend.bias == 1; }));

        /* back to A, onto its Hi-Z: the bias-T stays behind, off */
        CHECK(sdrplay_api_SwapRspDuoActiveTuner(r.d.dev, &r.d.tuner, sdrplay_api_RspDuo_AMPORT_1) == sdrplay_api_Success);
        CHECK(r.d.tuner == sdrplay_api_Tuner_A);
        CHECK(last().config.frequency == 7200000 && last().config.frontend.antenna == MIRISDR_ANTENNA_HIZ);
        CHECK(!last().config.frontend.bias);
        CHECK(r.l.wait_blocks(3));

        /* a new mode is refused: master and slave are not offered, and dual is not built */
        sdrplay_api_DeviceParamsT *q = nullptr;

        CHECK(sdrplay_api_SwapRspDuoMode(&r.d, &q, sdrplay_api_RspDuoMode_Dual_Tuner, 8e6, sdrplay_api_Tuner_Both,
                                         sdrplay_api_BW_1_536, sdrplay_api_IF_Zero, sdrplay_api_RspDuo_AMPORT_2)
              == sdrplay_api_InvalidMode);
        CHECK(sdrplay_api_SwapRspDuoMode(&r.d, &q, sdrplay_api_RspDuoMode_Master, 8e6, sdrplay_api_Tuner_A,
                                         sdrplay_api_BW_1_536, sdrplay_api_IF_Zero, sdrplay_api_RspDuo_AMPORT_2)
              == sdrplay_api_InvalidMode);
        double rate = 6e6;

        CHECK(sdrplay_api_SwapRspDuoDualTunerModeSampleRate(r.d.dev, &rate, 8e6) == sdrplay_api_InvalidParam);

        /* single tuner mode, with what it names: tuner B at 6 MS/s, its bandwidth 5 MHz */
        CHECK(sdrplay_api_SwapRspDuoMode(&r.d, &q, sdrplay_api_RspDuoMode_Single_Tuner, 6e6, sdrplay_api_Tuner_B,
                                         sdrplay_api_BW_5_000, sdrplay_api_IF_Zero, sdrplay_api_RspDuo_AMPORT_2)
              == sdrplay_api_Success);
        CHECK(q == r.p && r.d.tuner == sdrplay_api_Tuner_B && r.d.rspDuoMode == sdrplay_api_RspDuoMode_Single_Tuner);
        CHECK(r.fs() == 6e6 && b.tunerParams.bwType == sdrplay_api_BW_5_000 && b.tunerParams.ifType == sdrplay_api_IF_Zero);
        CHECK(last().config.frequency == 7200000);
        CHECK(r.l.wait_blocks(3));

        /* one the Init inside refuses: nothing changes, and the stream goes on as it was */
        const size_t runs = r.stream->runs().size();

        CHECK(sdrplay_api_SwapRspDuoMode(&r.d, &q, sdrplay_api_RspDuoMode_Single_Tuner, 20e6, sdrplay_api_Tuner_A,
                                         sdrplay_api_BW_1_536, sdrplay_api_IF_Zero, sdrplay_api_RspDuo_AMPORT_2)
              == sdrplay_api_OutOfRange);
        CHECK(r.d.tuner == sdrplay_api_Tuner_B && r.fs() == 6e6);
        CHECK(r.stream->runs().size() == runs + 1);
        CHECK(r.l.wait_blocks(3));
        CHECK(r.uninit() == sdrplay_api_Success);
    }
    /* not an RSPduo */
    Radio1 one;

    CHECK(one.init() == sdrplay_api_Success);
    CHECK(sdrplay_api_SwapRspDuoActiveTuner(one.d.dev, &one.d.tuner, sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_InvalidParam);
    CHECK(one.uninit() == sdrplay_api_Success);
}

/* 2.4 */
static void two_at_once()
{
    Radio1 r(SDRPLAY_RSPdx_ID, 1);
    Listener other;
    auto second = r.select(2);
    {
        sdrplay_api_DeviceParamsT *p = nullptr;

        CHECK(sdrplay_api_GetDeviceParams(second.dev, &p) == sdrplay_api_Success);
        p->rxChannelA->ctrlParams.dcOffset.DCenable = p->rxChannelA->ctrlParams.dcOffset.IQenable = 0;
        p->rxChannelA->tunerParams.bwType = sdrplay_api_BW_1_536;
    }

    CHECK(r.init() == sdrplay_api_Success);
    CHECK(Radio1::init(second, other) == sdrplay_api_Success);
    r.rf() = 90e6;
    CHECK(r.update(sdrplay_api_Update_Tuner_Frf) == sdrplay_api_Success);
    CHECK(r.l.wait_flag(&Block::rf, 1));
    CHECK(other.wait_blocks(10));
    CHECK(sdrplay_api_Uninit(second.dev) == sdrplay_api_Success);
    CHECK(other.check_numbers() == 0 && other.count(&Block::rf) == 0);
    CHECK(r.l.wait_blocks(10));
    CHECK(r.uninit() == sdrplay_api_Success);
    CHECK(sdrplay_api_ReleaseDevice(&second) == sdrplay_api_Success);
}

/* The delivery by itself, for what would take the made-up receiver too long: 2^32 samples */
static void wrap_around()
{
    Listener l;
    sdrplay_api_GainValuesT values;
    const std::vector<int16_t> zeros(2 * 4032);
    auto d = std::make_shared<Delivery>(
        &l, Delivery::Program{{Listener::stream, nullptr, nullptr}, &l, sdrplay_api_Tuner_A, &values, {}, {}}, 100000,
        [](const std::string &) { CHECK(!"failed"); });
    Item run(Item::What::run);
    const uint64_t far = (1ull << 32) - 4032 - 100;

    run.rate = 2e6;
    run.packet = 252;
    l.samples_mask = 0; /* the samples are no numbers here */
    d->start(nullptr);
    d->pipe.tell(run);
    for (const uint64_t pos : {uint64_t(0), far, far + 4032, far + 8064}) d->pipe.write(pos, zeros.data(), 4032, Clock::now());
    CHECK(l.wait([&] { return l.blocks.size() >= 9; }));
    d->stop();
    CHECK(d->wait_stopped(Clock::now() + std::chrono::seconds(5)));
    d->join();

    uint64_t at = 0;
    bool through = false;

    for (const Block &b : l.blocks) {
        if (at == 4032) at = far;
        CHECK(b.number == static_cast<uint32_t>(at));
        through = through || (at >> 32 && b.number < 10000);
        at += b.count;
    }
    CHECK(through);
}

/* T18: a change that needs no tune, made while one that did is still ahead of the delivery,
   is the later of the two. The samples after both must say so, or the AGC never hears them */
static void targets_in_order()
{
    Listener l;
    sdrplay_api_GainValuesT values;
    const std::vector<int16_t> zeros(2 * 4032);
    std::atomic<uint64_t> heard{0};
    auto d = std::make_shared<Delivery>(
        &l,
        Delivery::Program{{Listener::stream, nullptr, nullptr}, &l, sdrplay_api_Tuner_A, &values,
                          [&](const short *, const short *, size_t, uint64_t target, bool) { heard = target; },
                          {}},
        100000, [](const std::string &) { CHECK(!"failed"); });
    Item run(Item::What::run), clean(Item::What::clean), now(Item::What::now);

    run.rate = 2e6;
    run.packet = 252;
    run.change.target = 1;
    clean.pos = 6 * 4032;
    clean.change.target = 2;
    now.change.target = 3;
    l.samples_mask = 0;
    d->start(nullptr);
    d->pipe.tell(run);
    d->pipe.write(0, zeros.data(), 4032, Clock::now());
    CHECK(l.wait([&] { return l.blocks.size() >= 2; }));
    CHECK(heard == 1);
    d->pipe.tell(clean);
    d->pipe.tell(now);
    for (uint64_t pos = 4032; pos < 12 * 4032; pos += 4032) d->pipe.write(pos, zeros.data(), 4032, Clock::now());
    CHECK(l.wait([&] { return l.blocks.size() >= 22; }));
    CHECK(heard == 3);
    d->stop();
    CHECK(d->wait_stopped(Clock::now() + std::chrono::seconds(5)));
    d->join();
}

#ifndef _WIN32
/* 4.1, 8: a program that ends while it listens, without a word to the library. The receiver
   is closed all the same, and nothing hangs or crashes */
static int leave(bool from_callback)
{
    /* both have to outlive main */
    static Radio1 &r = *new Radio1;

    r.usb->set([](auto &all) {
        all["1:1"].on_close = [] {
            std::printf("closed\n");
            std::fflush(stdout);
        };
    });
    CHECK(sdrplay_api_ReleaseDevice(&r.d) == sdrplay_api_Success);
    r.d = r.select(1);
    r.plain_samples();
    std::printf("again\n");
    if (from_callback) r.l.on_block = [] { std::exit(checks_bad ? 1 : 0); };
    CHECK(r.init() == sdrplay_api_Success);
    if (from_callback) std::this_thread::sleep_for(std::chrono::seconds(20));
    CHECK(r.l.wait_blocks(5));
    std::exit(checks_bad ? 1 : 0);
}

static void leaving(const std::string &self)
{
    for (const char *how : {"leave", "leave-callback"}) {
        const auto t = Clock::now();
        FILE *const f = popen(("\"" + self + "\" " + how).c_str(), "r");
        char line[100];
        std::string said;

        CHECK(f != nullptr);
        if (!f) return;
        while (std::fgets(line, sizeof line, f)) said += line;
        CHECK(pclose(f) == 0);
        CHECK(said.size() >= 7 && said.substr(said.size() - 7) == "closed\n");
        CHECK(said.find("again") != std::string::npos);
        CHECK(seconds_since(t) < 6);
    }
}
#endif

int main(int argc, char **argv)
{
#ifdef _WIN32
    prefix = "Local\\";
#else
    const char *const folder = std::getenv("TMPDIR");

    prefix = std::string(folder && *folder ? folder : "/tmp") + "/";
#endif
    prefix += "simplersp-stream-" + std::to_string(getpid()) + "-";
#ifndef _WIN32
    if (argc == 2) return leave(argv[1] == std::string("leave-callback"));
    leaving(argv[0]);
#else
    (void) argc;
    (void) argv;
#endif

    if (const char *only = std::getenv("SIMPLERSP_TEST_ONLY")) {
        /* one part alone, to look into it */
        if (std::strchr(only, 'l')) low_if();
        if (std::strchr(only, 'd')) decimation();
        if (std::strchr(only, 'c')) corrections();
        if (std::strchr(only, 'f')) { failures(); reopen(); unplugged(); }
        if (std::strchr(only, 'b')) board();
        if (std::strchr(only, 'u')) duo();
        if (std::strchr(only, 'o')) { overload(); overload_and_retunes(); agc_and_retunes(); }
        if (std::strchr(only, 'a')) { agc(); agc_in_band(); agc_clip_outside(); }
        if (std::strchr(only, 't')) targets_in_order();
        if (std::strchr(only, 'r')) {
            retunes(2e6, sdrplay_api_ISOCH, false);
            retunes(7.68e6, sdrplay_api_BULK, false);
            retunes(2e6, sdrplay_api_ISOCH, true);
        }
        if (std::strchr(only, 'h')) { rapid_updates(false); rapid_updates(true); }
        if (std::strchr(only, 's')) losses_and_slow_callbacks();
        return check_result();
    }
    plain(2e6, sdrplay_api_ISOCH, false);
    plain(6e6, sdrplay_api_ISOCH, false);
    plain(7.68e6, sdrplay_api_BULK, false);
    plain(10e6, sdrplay_api_ISOCH, true);
    retunes(2e6, sdrplay_api_ISOCH, false);
    retunes(7.68e6, sdrplay_api_BULK, false);
    retunes(2e6, sdrplay_api_ISOCH, true);
    gain_changes(false);
    gain_changes(true);
    gain_tables();
    lna_states();
    many_updates();
    rapid_updates(false);
    rapid_updates(true);
    losses_and_slow_callbacks();
    rates();
    wrong_values();
    low_if();
    decimation();
    corrections();
    board();
    overload();
    overload_and_retunes();
    agc_and_retunes();
    agc();
    agc_in_band();
    agc_clip_outside();
    ends();
    failures();
    reopen();
    unplugged();
    duo();
    two_at_once();
    wrap_around();
    targets_in_order();
#ifndef _WIN32
    if (std::system(("rm -f \"" + prefix + "\"*.lock").c_str())) {}
#endif
    return check_result();
}
