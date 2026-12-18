/*
 * Made-up receivers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef SIMPLERSP_FAKE_USB_H
#define SIMPLERSP_FAKE_USB_H

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "fake_stream.h"
#include "refused.h"
#include "usb.h"

struct FakeReceiver {
    unsigned char model = SDRPLAY_RSP1_ID;
    std::string serial;         /* what it declares */
    std::string eeprom_serial;  /* what it tells only when looked at */
    simplersp::Usb::State state = simplersp::Usb::State::free;
    std::chrono::milliseconds open_time{0}, close_time{0};
    std::function<void()> on_open, on_close; /* may throw, for a failure */

    std::shared_ptr<FakeStream> stream = std::make_shared<FakeStream>();

    int opens = 0, closes = 0, looks = 0;
};

class FakeUsb : public simplersp::Usb {
public:
    /* The tests change the receivers through this, under the lock */
    void set(const std::function<void(std::map<std::string, FakeReceiver> &)> &change)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        change(receivers_);
    }

    FakeReceiver at(const std::string &port)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return receivers_.at(port);
    }

    int running() { std::lock_guard<std::mutex> lock(mutex_); return running_; }
    std::function<void()> on_list;

    void start() override { std::lock_guard<std::mutex> lock(mutex_); CHECK(running_ == 0); running_++; }
    void stop() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        CHECK(running_ == 1);
        running_--;
        for (const auto &r : receivers_) CHECK(r.second.opens == r.second.closes);
    }

    std::vector<simplersp::Found> list() override
    {
        std::vector<simplersp::Found> found;

        if (on_list) on_list();
        std::lock_guard<std::mutex> lock(mutex_);
        CHECK(running_ == 1);
        /* backwards, as libusb promises no order */
        for (auto r = receivers_.rbegin(); r != receivers_.rend(); ++r)
            if (!r->second.stream->unplugged) found.push_back({r->first, r->second.serial, r->second.model});
        return found;
    }

    State look(simplersp::Found &receiver) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto r = receivers_.find(receiver.port);

        if (r == receivers_.end() || r->second.stream->unplugged) return State::gone;
        /* never at one in use here */
        CHECK(r->second.opens == r->second.closes);
        r->second.looks++;
        if (r->second.state == State::free && receiver.serial.empty()) receiver.serial = r->second.eeprom_serial;
        return r->second.state;
    }

    std::unique_ptr<simplersp::Radio> open(const simplersp::Found &receiver) override
    {
        FakeReceiver r;

        {
            std::lock_guard<std::mutex> lock(mutex_);

            r = receivers_.at(receiver.port);
            CHECK(r.opens == r.closes);
            if (r.stream->unplugged) REFUSE(sdrplay_api_HwError, "not on USB");
            receivers_.at(receiver.port).opens++;
        }
        std::unique_ptr<simplersp::Radio> radio(new FakeRadio(*this, receiver.port, r));

        std::this_thread::sleep_for(r.open_time);
        if (r.on_open) r.on_open();
        return radio;
    }

private:
    class FakeRadio : public simplersp::Radio {
    public:
        FakeRadio(FakeUsb &usb, const std::string &port, const FakeReceiver &r)
            : usb_(usb), port_(port), r_(r), thread_(std::this_thread::get_id()), dev_(null_receiver(r.model)) {}
        ~FakeRadio() override
        {
            /* libmirisdr wants one thread for a receiver */
            CHECK(thread_ == std::this_thread::get_id());
            std::this_thread::sleep_for(r_.close_time);
            if (r_.on_close) r_.on_close();
            std::lock_guard<std::mutex> lock(usb_.mutex_);
            usb_.receivers_.at(port_).closes++;
            mirisdr_close(dev_);
        }

        mirisdr_dev_t *device() const override { return dev_; }
        int set_stream(const mirisdr_stream_config_t &stream) override
        {
            CHECK(thread_ == std::this_thread::get_id());
            return r_.stream->set_stream(dev_, stream);
        }
        int tune(int tuner, const mirisdr_tune_config_t &tune) override
        {
            CHECK(thread_ == std::this_thread::get_id());
            return r_.stream->tune(dev_, tuner, tune);
        }
        int watch(mirisdr_change_cb_t changed, void *context) override
        {
            CHECK(thread_ == std::this_thread::get_id());
            return r_.stream->watch(dev_, changed, context);
        }
        int run(mirisdr_read_async_cb_t samples, void *context) override
        {
            return r_.stream->run(dev_, samples, context);
        }
        void cancel() override { r_.stream->cancel(); }

    private:
        static mirisdr_dev_t *null_receiver(unsigned char model)
        {
            mirisdr_dev_t *dev = nullptr;
            int board = MIRISDR_HW_DEFAULT;

            if (model == SDRPLAY_RSP1A_ID) board = MIRISDR_HW_RSP1A;
            if (model == SDRPLAY_RSP1B_ID) board = MIRISDR_HW_RSP1B;
            if (model == SDRPLAY_RSP2_ID) board = MIRISDR_HW_RSP2;
            if (model == SDRPLAY_RSPduo_ID) board = MIRISDR_HW_RSPDUO;
            if (model == SDRPLAY_RSPdx_ID || model == SDRPLAY_RSPdxR2_ID) board = MIRISDR_HW_RSPDXR2;
            CHECK(mirisdr_open_null(&dev, "252_S16") == 0);
            CHECK(mirisdr_set_hw_flavour(dev, static_cast<mirisdr_hw_flavour_t>(board)) == 0);
            return dev;
        }

        FakeUsb &usb_;
        const std::string port_;
        const FakeReceiver r_;
        const std::thread::id thread_;
        mirisdr_dev_t *const dev_;
    };

    std::mutex mutex_;
    std::map<std::string, FakeReceiver> receivers_;
    int running_ = 0;
};

#endif
