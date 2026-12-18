/*
 * The stream of a made-up receiver. It writes USB packets as the hardware does and feeds
 * them to libmirisdr's null receiver, so everything from the packet headers up is the real
 * code. Each sample is its own number, so a test sees which one came out where.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef SIMPLERSP_FAKE_STREAM_H
#define SIMPLERSP_FAKE_STREAM_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "mirisdr.h"
#include "pace.h"

class FakeStream {
public:
    /* What a test makes go wrong, at any time */
    std::atomic<int> lose{0};         /* so many packets, from the next on */
    std::atomic<int> lose_at_flip{0}; /* so many, from the one before a change shows */
    std::atomic<double> slower{1};    /* times slower than its rate says, for what a slow build cannot follow */
    std::atomic<int> refuse{0};       /* so many settings */
    std::atomic<bool> stall{false};   /* no samples, but the run goes on */
    std::atomic<bool> unplugged{false}; /* gone from USB: runs end, settings fail */
    std::atomic<int> die{0};          /* so many runs end by themselves */
    std::atomic<int> ignore_cancel{0}; /* ms */
    std::atomic<int> delay{3};        /* packets from a setting to where it shows */
    /* What the converters see at a sample, in 16 bits, in place of its number. Set before Init */
    std::function<void(uint64_t, int &, int &)> signal;
    /* The tuner's baseband gain in force at the sample being written, for a signal that follows it */
    std::atomic<int> baseband{0};
    /* The first sample that shows the setting in force at the sample being written, for a signal
       that upsets the converters after each change */
    std::atomic<uint64_t> shown{0};

    /* A setting the receiver took */
    struct Tune {
        uint64_t shows; /* the first sample of the packet that shows it. It was made in the one before */
        mirisdr_tune_config_t config;
        bool running;   /* while samples came */
    };

    std::vector<Tune> tunes() { std::lock_guard<std::mutex> lock(mutex_); return tunes_; }
    std::vector<uint64_t> runs() { std::lock_guard<std::mutex> lock(mutex_); return runs_; }
    unsigned int packet() { std::lock_guard<std::mutex> lock(mutex_); return step_; }
    bool eight_bits() { return packet() == 504; }

    int set_stream(mirisdr_dev_t *dev, const mirisdr_stream_config_t &stream)
    {
        if (refused()) return -1;

        const int r = mirisdr_set_stream(dev, &stream, nullptr);
        const std::string format = mirisdr_get_sample_format_selected(dev);
        std::lock_guard<std::mutex> lock(mutex_);

        CHECK(!running_);
        step_ = static_cast<unsigned int>(std::atoi(format.c_str()));
        CHECK(step_ == 252 || step_ == 336 || step_ == 384 || format == "504_S16");
        rate_ = mirisdr_get_sample_rate(dev);
        return r;
    }

    int tune(mirisdr_dev_t *dev, int tuner, const mirisdr_tune_config_t &config)
    {
        if (refused()) return -1;

        const int r = mirisdr_tune(dev, tuner, &config, nullptr);
        std::lock_guard<std::mutex> lock(mutex_);

        CHECK(r >= 0);
        /* one change on its way at a time: the core tells two apart only while no packet is lost */
        if (watched_ && running_) CHECK(flips_.empty());
        if (watched_) flips_.push_back(next_ + static_cast<uint64_t>(delay) * step_);
        tunes_.push_back({next_ + static_cast<uint64_t>(delay) * step_, config, running_});
        /* one made before the stream starts is there from its first sample */
        if (!running_) baseband = static_cast<int>(config.gain.baseband);
        if (watched_ && lose_at_flip) {
            lose_from_ = flips_.back() - step_;
            lose_to_ = lose_from_ + static_cast<uint64_t>(lose_at_flip) * step_;
        }
        return r;
    }

    int watch(mirisdr_dev_t *dev, mirisdr_change_cb_t changed, void *context)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);

            watched_ = changed != nullptr;
        }
        return mirisdr_set_change_callback(dev, changed, context);
    }

    int run(mirisdr_dev_t *dev, mirisdr_read_async_cb_t samples, void *context)
    {
        using Clock = std::chrono::steady_clock;
        constexpr int packets = 16; /* in a transfer */
        std::vector<uint8_t> transfer;
        auto due = Clock::now();

        cancelled_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);

            CHECK(!running_);
            running_ = true;
            /* the marker is set when a run begins, so these cannot show any more */
            for (; !flips_.empty(); flips_.pop_front()) level_ = !level_;
            runs_.push_back(next_);
        }
        if (die > 0) {
            die--;
            return end(-1);
        }
        while (!cancelled_) {
            if (unplugged) return end(-1);
            if (stall) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                due = Clock::now();
                continue;
            }
            transfer.clear();
            for (int k = 0; k < packets; k++) packet(transfer);
            if (!transfer.empty())
                CHECK(mirisdr_feed_bulk(dev, samples, context, 0, transfer.data(),
                                        static_cast<uint32_t>(transfer.size())) == 0);
            due += std::chrono::nanoseconds(static_cast<int64_t>(1e9 * slower * packets * step_ / rate_));
            /* a computer that cannot keep up gets a slower receiver */
            if (due < Clock::now() - std::chrono::milliseconds(20)) due = Clock::now();
            sleep_on_time(due);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(ignore_cancel));
        return end(0);
    }

    void cancel() { cancelled_ = true; }

private:
    bool refused()
    {
        if (unplugged) return true;
        if (refuse <= 0) return false;
        refuse--;
        return true;
    }

    int end(int result)
    {
        std::lock_guard<std::mutex> lock(mutex_);

        running_ = false;
        return result;
    }

    /* The next one, unless it gets lost */
    void packet(std::vector<uint8_t> &to)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t first = next_;
        const size_t at = to.size();

        for (; !flips_.empty() && flips_.front() <= first; flips_.pop_front()) level_ = !level_;
        for (; applied_ < tunes_.size() && tunes_[applied_].shows <= first; applied_++) {
            baseband = static_cast<int>(tunes_[applied_].config.gain.baseband);
            shown = tunes_[applied_].shows;
        }
        next_ += step_;
        if (lose > 0) {
            lose--;
            return;
        }
        if (first >= lose_from_ && first < lose_to_) return;

        to.resize(at + 1024);
        uint8_t *const p = &to[at];

        for (int k = 0; k < 4; k++) p[k] = static_cast<uint8_t>(first >> (8 * k));
        p[5] = level_ ? 1 << 3 : 0;
        std::memcpy(p + 8, "BVDB", 4);
        for (unsigned int k = 0; k < step_; k++) {
            const uint64_t n = first + k;

            unsigned int i = n & 0x3fff, q = (n >> 14) & 0x3fff;

            if (signal) {
                int si = 0, sq = 0;

                signal(n, si, sq);
                i = static_cast<unsigned int>(si) & 0xffff;
                q = static_cast<unsigned int>(sq) & 0xffff;
                if (step_ == 252) i >>= 2, q >>= 2;
            }
            if (step_ == 336) {
                /* 12 bits each, in three bytes */
                if (!signal) i <<= 4, q <<= 4;
                p[16 + 3 * k] = static_cast<uint8_t>(i >> 4);
                p[17 + 3 * k] = static_cast<uint8_t>((i >> 12) | (q & 0xf0));
                p[18 + 3 * k] = static_cast<uint8_t>(q >> 8);
            } else if (step_ == 384) {
                /* 10 bits each, four pairs in ten bytes. After every 64 pairs come four
                   bytes that say how far each eight values were shifted: here, all the way */
                uint8_t *const b = p + 16 + 164 * (k / 64) + 10 * (k % 64 / 4);
                const unsigned int a = (signal ? i >> 6 : i) & 0x3ff, c = (signal ? q >> 6 : q) & 0x3ff;

                if (k % 64 == 0) std::memset(p + 16 + 164 * (k / 64) + 160, 0xff, 4);
                if (k % 2 == 0) {
                    uint8_t *const h = b + (k % 4 ? 5 : 0);

                    h[0] = static_cast<uint8_t>(a);
                    h[1] = static_cast<uint8_t>((a >> 8) | (c << 2));
                    h[2] = static_cast<uint8_t>(c >> 6);
                } else {
                    uint8_t *const h = b + (k % 4 == 3 ? 5 : 0);

                    h[2] = static_cast<uint8_t>(h[2] | (a << 4));
                    h[3] = static_cast<uint8_t>((a >> 4) | (c << 6));
                    h[4] = static_cast<uint8_t>(c >> 2);
                }
            } else if (step_ == 252) {
                /* 14 bits each for I and Q */

                p[16 + 4 * k] = static_cast<uint8_t>(i);
                p[17 + 4 * k] = static_cast<uint8_t>(i >> 8);
                p[18 + 4 * k] = static_cast<uint8_t>(q);
                p[19 + 4 * k] = static_cast<uint8_t>(q >> 8);
            } else {
                p[16 + 2 * k] = static_cast<uint8_t>(n);
                p[17 + 2 * k] = static_cast<uint8_t>(n >> 8);
            }
        }
    }

    std::atomic<bool> cancelled_{false};

    std::mutex mutex_;
    bool running_ = false, watched_ = false, level_ = false;
    uint64_t next_ = 0; /* the number of the next sample. Goes on from run to run */
    unsigned int step_ = 252;
    double rate_ = 2e6;
    uint64_t lose_from_ = 0, lose_to_ = 0;
    std::deque<uint64_t> flips_;
    std::vector<Tune> tunes_;
    size_t applied_ = 0;
    std::vector<uint64_t> runs_;
};

/* The number in a sample, as far as it fits */
inline uint64_t sample_number(short i, short q, bool eight_bits)
{
    const uint16_t a = static_cast<uint16_t>(i), b = static_cast<uint16_t>(q);

    return eight_bits ? (a >> 8) | (b & 0xff00u) : (a >> 2) | static_cast<uint64_t>(b >> 2) << 14;
}

#endif
