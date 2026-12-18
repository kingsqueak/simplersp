/*
 * Listing, selecting and releasing, the parameters and their defaults, and the locks between
 * programs (sections 2.4, 2.5, 3.4, 4 and 10.6), on made-up receivers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define popen _popen
#define pclose _pclose
#define getpid _getpid
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "check.h"
#include "fake_usb.h"
#include "library.h"
#include "locks.h"
#include "sdrplay_api.h"

using namespace simplersp;
using std::chrono::milliseconds;

static std::string self, prefix;
static FakeUsb *usb;

/* A library with fresh receivers, open for as long as this lives */
struct Session {
    explicit Session(std::map<std::string, FakeReceiver> receivers, milliseconds open_wait = milliseconds(5000))
    {
        Settings s;

        s.usb.reset(usb = new FakeUsb);
        usb->set([&](auto &r) { r = std::move(receivers); });
        s.lock_prefix = prefix;
        s.api_lock_wait = milliseconds(300);
        s.open_wait = open_wait;
        Library::get().configure(std::move(s));
        CHECK(sdrplay_api_Open() == sdrplay_api_Success);
    }
    ~Session()
    {
        CHECK(sdrplay_api_Close() == sdrplay_api_Success);
        CHECK(usb->running() == 0);
    }
};

static FakeReceiver made(unsigned char model, const char *serial = "", const char *eeprom = "")
{
    FakeReceiver r;

    r.model = model;
    r.serial = serial;
    r.eeprom_serial = eeprom;
    return r;
}

static std::vector<sdrplay_api_DeviceT> devices(unsigned int max = SDRPLAY_MAX_DEVICES)
{
    std::vector<sdrplay_api_DeviceT> d(SDRPLAY_MAX_DEVICES);
    unsigned int n = 99;

    CHECK(sdrplay_api_GetDevices(d.data(), &n, max) == sdrplay_api_Success);
    CHECK(n <= max);
    d.resize(n <= max ? n : 0);
    return d;
}

/* "0000000001 A123" */
static std::string names()
{
    std::string s;

    for (const sdrplay_api_DeviceT &d : devices()) s += (s.empty() ? "" : " ") + std::string(d.SerNo);
    return s;
}

static sdrplay_api_DeviceT named(const char *serial, unsigned char model)
{
    sdrplay_api_DeviceT d = {};

    std::strcpy(d.SerNo, serial);
    d.hwVer = model;
    d.tuner = sdrplay_api_Tuner_A;
    return d;
}

/* This program once more, see other_program() */
static FILE *another_program(const std::string &role)
{
    std::string command = "\"" + self + "\" " + role + " \"" + prefix + "\"";

#ifdef _WIN32
    /* cmd takes the first and the last quote off */
    command = "\"" + command + "\"";
#endif
    return popen(command.c_str(), "r");
}

static double seconds_for(const std::function<void()> &what)
{
    const auto start = Clock::now();

    what();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

static void listing()
{
    Session s({{"1:10", made(SDRPLAY_RSPdx_ID, "G-1")},
               {"1:2", made(SDRPLAY_RSP1A_ID, "H-1")},
               {"1:2.1", made(SDRPLAY_RSPduo_ID, "D-1")},
               {"2:1", made(SDRPLAY_RSPdxR2_ID, "", "C-1")}});

    /* in the order of the ports, with the serial of the one that does not tell it */
    CHECK(names() == "H-1 D-1 G-1 C-1");

    const auto d = devices();

    CHECK(d.size() == 4);
    if (d.size() == 4) {
        CHECK(d[0].hwVer == SDRPLAY_RSP1A_ID && d[2].hwVer == SDRPLAY_RSPdx_ID && d[3].hwVer == SDRPLAY_RSPdxR2_ID);
        CHECK(d[0].tuner == sdrplay_api_Tuner_A && d[0].rspDuoMode == sdrplay_api_RspDuoMode_Unknown);
        CHECK(d[1].tuner == sdrplay_api_Tuner_Both);
        CHECK(d[1].rspDuoMode == sdrplay_api_RspDuoMode_Single_Tuner);
        for (const auto &x : d) CHECK(x.valid == 1 && x.dev == nullptr);
    }
    CHECK(devices(2).size() == 2);
    CHECK(devices(0).empty());

    /* in use, forbidden or gone: not listed */
    usb->set([](auto &r) {
        r["1:2"].state = Usb::State::busy;
        r["1:10"].state = Usb::State::denied;
        r["2:1"].state = Usb::State::gone;
    });
    CHECK(!*sdrplay_api_GetLastError(nullptr)->message);
    CHECK(names() == "D-1");
    /* and for the forbidden one there is a reason to be found (S23) */
    CHECK(std::strstr(sdrplay_api_GetLastError(nullptr)->message, "1:10") != nullptr);
    /* and for the one another program has (the tester's report 2, T8) */
    CHECK(std::strstr(sdrplay_api_GetLastError(nullptr)->message, "another program is using the receiver on USB port 1:2")
          != nullptr);
    CHECK(std::strstr(sdrplay_api_GetLastError(nullptr)->message, "2:1") == nullptr);
    CHECK(!std::strcmp(sdrplay_api_GetLastError(nullptr)->function, "sdrplay_api_GetDevices"));

    /* longer than the structure holds */
    const std::string full(SDRPLAY_MAX_SER_NO_LEN - 1, 'x');

    usb->set([&](auto &r) { r = {{"1:1", made(SDRPLAY_RSP2_ID, (full + "yz").c_str())}}; });
    CHECK(names() == full);

    auto long_one = named(full.c_str(), SDRPLAY_RSP2_ID);

    CHECK(sdrplay_api_SelectDevice(&long_one) == sdrplay_api_Success);
}

/* 4.6 */
static void receivers_without_serial()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")},
               {"1:2", made(SDRPLAY_RSP1_ID)},
               {"1:3", made(SDRPLAY_RSP1_ID)},
               {"1:4", made(SDRPLAY_RSP1_ID)}});

    CHECK(names() == "G-1 0000000001 0000000002 0000000003");

    /* the numbers stay when one is in use, here or elsewhere */
    auto second = named("0000000002", SDRPLAY_RSP1_ID);

    CHECK(sdrplay_api_SelectDevice(&second) == sdrplay_api_Success);
    CHECK(usb->at("1:3").opens == 1);
    CHECK(names() == "G-1 0000000001 0000000003");
    usb->set([](auto &r) { r["1:2"].state = Usb::State::busy; });
    CHECK(names() == "G-1 0000000003");

    /* another model that cannot tell its serial takes none of their numbers */
    usb->set([](auto &r) { r["1:1"].serial = ""; });
    CHECK(names() == "0000000004 0000000003");

    /* nor does one declaring such a number lead to two of the same name */
    usb->set([](auto &r) {
        r["1:1"].serial = "0000000001";
        r["1:2"].state = Usb::State::free;
    });
    CHECK(names() == "0000000001 0000000002 0000000004");
}

static void selecting()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSP1_ID)}});
    const auto all = devices();

    CHECK(all.size() == 2);
    if (all.size() != 2) return;

    sdrplay_api_DeviceT a = all[0], b = all[1], again = all[0];
    sdrplay_api_DeviceParamsT *pa = nullptr, *pb = nullptr, *p = nullptr;

    /* two at once, each with its own parameters (2.4) */
    CHECK(sdrplay_api_SelectDevice(&a) == sdrplay_api_Success);
    CHECK(sdrplay_api_SelectDevice(&b) == sdrplay_api_Success);
    CHECK(a.dev && b.dev && a.dev != b.dev);
    CHECK(names() == "");
    CHECK(sdrplay_api_GetDeviceParams(a.dev, &pa) == sdrplay_api_Success);
    CHECK(sdrplay_api_GetDeviceParams(b.dev, &pb) == sdrplay_api_Success);
    CHECK(pa && pb && pa != pb && pa->devParams != pb->devParams && pa->rxChannelA != pb->rxChannelA);

    /* in use here */
    CHECK(sdrplay_api_SelectDevice(&again) == sdrplay_api_Fail);
    CHECK(again.dev == nullptr);
    CHECK(usb->at("1:1").opens == 1);

    /* the same pointers, with what the program wrote, until the release (4.10) */
    pa->devParams->fsFreq.fsHz = 8000000.0;
    CHECK(sdrplay_api_GetDeviceParams(a.dev, &p) == sdrplay_api_Success);
    CHECK(p == pa && p->devParams->fsFreq.fsHz == 8000000.0);

    /* not running yet */
    CHECK(sdrplay_api_Uninit(a.dev) == sdrplay_api_NotInitialised);
    CHECK(sdrplay_api_Update(a.dev, sdrplay_api_Tuner_A, sdrplay_api_Update_Tuner_Frf, sdrplay_api_Update_Ext1_None)
          == sdrplay_api_NotInitialised);

    /* released, it can be selected again at once, and starts from the defaults (4.9) */
    const HANDLE old = a.dev;

    CHECK(sdrplay_api_ReleaseDevice(&a) == sdrplay_api_Success);
    CHECK(a.dev == nullptr);
    CHECK(usb->at("1:1").closes == 1);
    CHECK(sdrplay_api_GetDeviceParams(old, &p) == sdrplay_api_NotInitialised);
    CHECK(sdrplay_api_ReleaseDevice(&a) == sdrplay_api_NotInitialised);
    CHECK(names() == "G-1");
    CHECK(sdrplay_api_SelectDevice(&again) == sdrplay_api_Success);
    CHECK(again.dev != old);
    CHECK(sdrplay_api_GetDeviceParams(again.dev, &p) == sdrplay_api_Success);
    CHECK(p && p->devParams->fsFreq.fsHz == 2000000.0);
    for (int i = 0; i < 100; i++) {
        CHECK(sdrplay_api_ReleaseDevice(&again) == sdrplay_api_Success);
        CHECK(sdrplay_api_SelectDevice(&again) == sdrplay_api_Success);
    }

    /* not there, or another model under that number */
    auto wrong = named("G-2", SDRPLAY_RSPdx_ID);

    CHECK(sdrplay_api_SelectDevice(&wrong) == sdrplay_api_Fail);
    CHECK(sdrplay_api_ReleaseDevice(&b) == sdrplay_api_Success);
    wrong = named("0000000001", SDRPLAY_RSP2_ID);
    CHECK(sdrplay_api_SelectDevice(&wrong) == sdrplay_api_Fail);

    /* a name that fills the structure without an end */
    std::memset(wrong.SerNo, 'x', sizeof wrong.SerNo);
    CHECK(sdrplay_api_SelectDevice(&wrong) == sdrplay_api_Fail);
    /* Close has one receiver left to release */
}

/* 2.5 */
static void rspduo()
{
    Session s({{"1:1", made(SDRPLAY_RSPduo_ID, "D-1")}});
    auto d = devices().at(0);

    for (auto mode : {sdrplay_api_RspDuoMode_Unknown, sdrplay_api_RspDuoMode_Master, sdrplay_api_RspDuoMode_Slave}) {
        d.rspDuoMode = mode;
        CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_InvalidMode);
    }
    d.rspDuoMode = sdrplay_api_RspDuoMode_Single_Tuner;
    d.tuner = sdrplay_api_Tuner_Neither;
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_InvalidParam);
    CHECK(usb->at("1:1").opens == 0);
    d.tuner = sdrplay_api_Tuner_B;
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
    CHECK(d.tuner == sdrplay_api_Tuner_B);
    CHECK(sdrplay_api_ReleaseDevice(&d) == sdrplay_api_Success);

    /* as listed, for a program that knows nothing of two tuners */
    d = devices().at(0);
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
    CHECK(d.tuner == sdrplay_api_Tuner_A && d.rspDuoMode == sdrplay_api_RspDuoMode_Single_Tuner);
}

/* Where each structure of the PDF is */
#define AT(type, device_at, channel_at) \
    static std::vector<const sdrplay_api_##type *> find_##type(const sdrplay_api_DevParamsT &d, \
                                                              const sdrplay_api_RxChannelParamsT &c) \
    { \
        (void) d; \
        (void) c; \
        return {device_at channel_at}; \
    }
AT(DevParamsT, &d, )
AT(FsFreqT, &d.fsFreq, )
AT(SyncUpdateT, &d.syncUpdate, )
AT(ResetFlagsT, &d.resetFlags, )
AT(Rsp1aParamsT, &d.rsp1aParams, )
AT(Rsp2ParamsT, &d.rsp2Params, )
AT(RspDuoParamsT, &d.rspDuoParams, )
AT(RspDxParamsT, &d.rspDxParams, )
AT(TunerParamsT, , &c.tunerParams)
AT(GainT, , &c.tunerParams.gain)
AT(RfFreqT, , &c.tunerParams.rfFreq)
AT(DcOffsetTunerT, , &c.tunerParams.dcOffsetTuner)
AT(ControlParamsT, , &c.ctrlParams)
AT(DcOffsetT, , &c.ctrlParams.dcOffset)
AT(DecimationT, , &c.ctrlParams.decimation)
AT(AgcT, , &c.ctrlParams.agc)
AT(Rsp1aTunerParamsT, , &c.rsp1aTunerParams)
AT(Rsp2TunerParamsT, , &c.rsp2TunerParams)
AT(RspDuoTunerParamsT, , &c.rspDuoTunerParams)
AT(RspDuo_ResetSlaveFlagsT, , &c.rspDuoTunerParams.resetSlaveFlags)
AT(RspDxTunerParamsT, , &c.rspDxTunerParams)

/* 3.4 */
static void defaults()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSPduo_ID, "D-1")}});
    auto dx = devices().at(0), duo = devices().at(1);
    sdrplay_api_DeviceParamsT *p = nullptr;
    int n = 0;

    CHECK(sdrplay_api_SelectDevice(&dx) == sdrplay_api_Success);
    CHECK(sdrplay_api_GetDeviceParams(dx.dev, &p) == sdrplay_api_Success);
    CHECK(p && p->devParams && p->rxChannelA && !p->rxChannelB);

    CHECK(sdrplay_api_SelectDevice(&duo) == sdrplay_api_Success);
    CHECK(sdrplay_api_GetDeviceParams(duo.dev, &p) == sdrplay_api_Success);
    CHECK(p && p->devParams && p->rxChannelA && p->rxChannelB && p->rxChannelA != p->rxChannelB);
    if (!p || !p->rxChannelB) return;

    for (const sdrplay_api_RxChannelParamsT *c : {p->rxChannelA, p->rxChannelB}) {
#define DEFAULT(type, field, value) \
    for (const auto *x : find_##type(*p->devParams, *c)) { \
        n++; \
        CHECK(x->field == (value)); \
    }
#include "defaults.inc"
#undef DEFAULT
    }
    CHECK(n == 2 * 59);
}

/* 4.12 and 6.2 of the design: a receiver that does not answer holds up nobody */
static void slow_receivers()
{
    {
        Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSP1_ID)}});

        usb->set([](auto &r) { r["1:1"].close_time = milliseconds(2500); });

        auto d = devices().at(0);
        auto again = d;

        CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
        CHECK(seconds_for([&] { CHECK(sdrplay_api_ReleaseDevice(&d) == sdrplay_api_Success); }) < 2.0);

        /* busy until it is through, while the others work */
        CHECK(names() == "0000000001");
        CHECK(sdrplay_api_SelectDevice(&again) == sdrplay_api_Fail);
        std::this_thread::sleep_for(milliseconds(1500));
        CHECK(names() == "G-1 0000000001");
        usb->set([](auto &r) { r["1:1"].close_time = milliseconds(0); });
        CHECK(sdrplay_api_SelectDevice(&again) == sdrplay_api_Success);
    }
    {
        /* too slow to open. Close waits until it is closed again */
        Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}}, milliseconds(200));

        usb->set([](auto &r) { r["1:1"].open_time = milliseconds(700); });

        auto d = named("G-1", SDRPLAY_RSPdx_ID);

        CHECK(seconds_for([&] { CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Fail); }) < 0.6);
        CHECK(d.dev == nullptr);
        CHECK(names() == "");
    }
    {
        /* one that outlasts Close: the next Open goes on with it */
        Session *s = new Session({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}});

        usb->set([](auto &r) { r["1:1"].close_time = milliseconds(5500); });

        auto d = named("G-1", SDRPLAY_RSPdx_ID);

        CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
        CHECK(seconds_for([&] { CHECK(sdrplay_api_Close() == sdrplay_api_Success); }) < 4.5);
        CHECK(sdrplay_api_ReleaseDevice(&d) == sdrplay_api_Fail);
        CHECK(usb->running() == 1);
        CHECK(sdrplay_api_Open() == sdrplay_api_Success);
        CHECK(names() == "");
        delete s;
    }
}

/* 10.6 and 4.15: whatever goes wrong below comes out as an error code, with its reason */
static void failures()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSP1_ID)}});
    auto d = devices().at(0), other = devices().at(1);
    sdrplay_api_DeviceT list[2];
    unsigned int n = 5;
    unsigned long long when;

    usb->on_list = [] { throw std::bad_alloc(); };
    CHECK(sdrplay_api_GetDevices(list, &n, 2) == sdrplay_api_OutOfMemError);
    CHECK(n == 0);
    usb->on_list = [] { throw 5; };
    CHECK(sdrplay_api_GetDevices(list, &n, 2) == sdrplay_api_Fail);
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Fail);
    usb->on_list = nullptr;

    usb->set([](auto &r) { r["1:1"].on_open = [] { throw std::bad_alloc(); }; });
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_OutOfMemError);
    usb->set([](auto &r) { r["1:1"].on_open = [] { throw std::runtime_error("no such luck"); }; });
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Fail);
    CHECK(!std::strcmp(sdrplay_api_GetLastError(&d)->message, "no such luck"));
    CHECK(!std::strcmp(sdrplay_api_GetLastError(&d)->function, "sdrplay_api_SelectDevice"));
    usb->set([](auto &r) { r["1:1"].on_open = [] { REFUSE(sdrplay_api_HwError, "it smells"); }; });
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_HwError);
    CHECK(usb->at("1:1").opens == usb->at("1:1").closes);
    CHECK(d.dev == nullptr);

    /* none of it stays */
    usb->set([](auto &r) { r["1:1"].on_open = nullptr; });
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
    CHECK(sdrplay_api_SelectDevice(&other) == sdrplay_api_Success);

    /* a receiver's errors are its own, and the library's last one too */
    CHECK(sdrplay_api_GetLastErrorByType(&d, 1, &when) == nullptr && when == 0);
    CHECK(sdrplay_api_Uninit(d.dev) == sdrplay_api_NotInitialised);
    CHECK(!std::strcmp(sdrplay_api_GetLastError(&d)->function, "sdrplay_api_Uninit"));
    CHECK(sdrplay_api_GetLastErrorByType(&d, 1, &when) != nullptr && when > 0);
    CHECK(sdrplay_api_GetLastErrorByType(&other, 1, nullptr) == nullptr);
    CHECK(!*sdrplay_api_GetLastError(&other)->message);
    CHECK(!std::strcmp(sdrplay_api_GetLastError(nullptr)->function, "sdrplay_api_Uninit"));
    CHECK(sdrplay_api_DebugEnable(d.dev, sdrplay_api_DbgLvl_Disable) == sdrplay_api_Success);
}

/* 4.3 */
static void locking()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSP1_ID)}});
    char line[64] = "";

    CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Success);
    CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Success);
    /* from another thread too, as it is the program's */
    std::thread([] { CHECK(sdrplay_api_UnlockDeviceApi() == sdrplay_api_Success); }).join();
    CHECK(sdrplay_api_UnlockDeviceApi() == sdrplay_api_Fail);

    /* another program takes both locks, and ends after a second without giving them back */
    FILE *child = another_program("hold");

    CHECK(child != nullptr);
    if (!child) return;
    CHECK(std::fgets(line, sizeof line, child) && !std::strncmp(line, "held", 4));

    const int looks = usb->at("1:1").looks;

    CHECK(seconds_for([] { CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Fail); }) >= 0.3);
    CHECK(names() == "0000000001");
    auto d = named("G-1", SDRPLAY_RSPdx_ID);

    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Fail);
    /* nobody went near it */
    CHECK(usb->at("1:1").looks == looks && usb->at("1:1").opens == 0);

    pclose(child);
    CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Success);
    CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);

    /* and the other way round: this program's lock and receiver are seen over there */
    child = another_program("try");
    CHECK(child != nullptr);
    if (!child) return;
    CHECK(std::fgets(line, sizeof line, child) && !std::strncmp(line, "api elsewhere, usb elsewhere", 28));
    pclose(child);

    /* Close gives the lock back */
    CHECK(sdrplay_api_Close() == sdrplay_api_Success);
    std::unique_ptr<ProcessLock> lock;

    CHECK(ProcessLock::take(prefix + "api", lock) == ProcessLock::Result::held);
    lock.reset();
    CHECK(sdrplay_api_Open() == sdrplay_api_Success);
}

#ifndef _WIN32
/* S26 */
static void lock_files()
{
    const std::string name = prefix + "file", path = name + ".lock", other = name + ".other";
    const mode_t mask = umask(077);
    std::unique_ptr<ProcessLock> a, b;
    struct stat s;

    /* for every user, whatever the umask */
    CHECK(ProcessLock::take(name, a) == ProcessLock::Result::held);
    umask(mask);
    CHECK(lstat(path.c_str(), &s) == 0 && (s.st_mode & 0777) == 0644 && s.st_nlink == 1);
    CHECK(ProcessLock::take(name, b) == ProcessLock::Result::elsewhere);

    /* cleaned up under the holder: the next one gets a file of its own, and knows its lock
       to be on it. A third then finds that one held */
    CHECK(unlink(path.c_str()) == 0);
    CHECK(ProcessLock::take(name, b) == ProcessLock::Result::held);
    a.reset();
    CHECK(ProcessLock::take(name, a) == ProcessLock::Result::elsewhere);
    b.reset();

    /* many at once, with the file not there: only one has it at a time */
    std::atomic<int> holders{0}, most{0}, got{0};
    std::vector<std::thread> threads;

    for (int t = 0; t < 8; t++)
        threads.emplace_back([&] {
            for (int i = 0; i < 300; i++) {
                std::unique_ptr<ProcessLock> l;

                if (ProcessLock::take(name, l) != ProcessLock::Result::held) continue;
                got++;
                if (++holders > 1) most = 2;
                holders--;
            }
        });
    for (std::thread &t : threads) t.join();
    CHECK(got > 0 && most == 0);

    /* not through a symbolic link, and not on what is no file */
    CHECK(rename(path.c_str(), other.c_str()) == 0 && symlink(other.c_str(), path.c_str()) == 0);
    CHECK(ProcessLock::take(name, a) == ProcessLock::Result::impossible);
    CHECK(unlink(path.c_str()) == 0 && mkdir(path.c_str(), 0755) == 0);
    CHECK(ProcessLock::take(name, a) == ProcessLock::Result::impossible);
    CHECK(rmdir(path.c_str()) == 0 && unlink(other.c_str()) == 0);
}
#endif

/* A program the system keeps from making the files still gets its receivers. Only the lock
   itself is refused, as it would be no lock */
static void no_locks()
{
    const std::string real = prefix;

#ifdef _WIN32
    prefix = "No\\such\\place\\";
#else
    prefix = "/nowhere/";
#endif
    {
        Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}});
        auto d = devices().at(0);

        CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Fail);
        CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
    }
    prefix = real;
}

static void many_threads()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")},
               {"1:2", made(SDRPLAY_RSP1_ID)},
               {"1:3", made(SDRPLAY_RSPduo_ID, "D-1")}});
    std::vector<std::thread> threads;
    std::atomic<int> selected{0};

    for (int t = 0; t < 6; t++)
        threads.emplace_back([t, &selected] {
            static const struct { const char *name; unsigned char model; } who[] = {
                {"G-1", SDRPLAY_RSPdx_ID}, {"0000000001", SDRPLAY_RSP1_ID}, {"D-1", SDRPLAY_RSPduo_ID}};

            for (int i = 0; i < 150; i++) {
                auto d = named(who[t % 3].name, who[t % 3].model);
                sdrplay_api_DeviceParamsT *p = nullptr;

                d.rspDuoMode = sdrplay_api_RspDuoMode_Single_Tuner;
                devices();
                if (sdrplay_api_SelectDevice(&d) != sdrplay_api_Success) continue;
                selected++;
                CHECK(sdrplay_api_GetDeviceParams(d.dev, &p) == sdrplay_api_Success);
                if (p) p->devParams->fsFreq.fsHz += 1.0;
                CHECK(sdrplay_api_ReleaseDevice(&d) == sdrplay_api_Success);
            }
        });
    for (std::thread &t : threads) t.join();
    CHECK(selected > 0);
    CHECK(names() == "G-1 0000000001 D-1");
}

/* While a receiver is slow to open, another one's calls go on at once */
static void no_waiting_for_another()
{
    Session s({{"1:1", made(SDRPLAY_RSPdx_ID, "G-1")}, {"1:2", made(SDRPLAY_RSP1_ID)}});
    auto slow = devices().at(0), running = devices().at(1);

    usb->set([](auto &r) { r["1:1"].open_time = milliseconds(800); });
    CHECK(sdrplay_api_SelectDevice(&running) == sdrplay_api_Success);

    std::thread opener([&] { CHECK(sdrplay_api_SelectDevice(&slow) == sdrplay_api_Success); });

    std::this_thread::sleep_for(milliseconds(200));
    CHECK(seconds_for([&] {
        sdrplay_api_DeviceParamsT *p;

        CHECK(sdrplay_api_GetDeviceParams(running.dev, &p) == sdrplay_api_Success);
        CHECK(sdrplay_api_Update(running.dev, sdrplay_api_Tuner_A, sdrplay_api_Update_None, sdrplay_api_Update_Ext1_None)
              == sdrplay_api_NotInitialised);
    }) < 0.1);
    opener.join();
}

#ifndef _WIN32
/* Section 8 and the design's 6.3: a program that ends without Close */
static void leaving()
{
    FILE *child = another_program("leave");
    char line[64] = "";

    CHECK(child != nullptr);
    if (!child) return;
    CHECK(std::fgets(line, sizeof line, child) && !std::strncmp(line, "closed", 6));
    CHECK(pclose(child) == 0);
}
#endif

/* What this program does as "another program" */
static int other_program(const std::string &role)
{
    std::unique_ptr<ProcessLock> api, port;
    const auto text = [](ProcessLock::Result r) {
        return r == ProcessLock::Result::held ? "held" : r == ProcessLock::Result::elsewhere ? "elsewhere" : "impossible";
    };

    if (role == "leave") {
        FakeReceiver r = made(SDRPLAY_RSPdx_ID, "G-1");

        r.on_close = [] {
            std::printf("closed\n");
            std::fflush(stdout);
        };
        Session *s = new Session({{"1:1", r}});
        auto d = named("G-1", SDRPLAY_RSPdx_ID);

        (void) s;
        CHECK(sdrplay_api_SelectDevice(&d) == sdrplay_api_Success);
        std::exit(checks_bad ? 1 : 0);
    }

    const auto a = ProcessLock::take(prefix + "api", api), b = ProcessLock::take(prefix + "usb-1-1", port);

    if (role == "hold") {
        std::printf("%s\n", a == ProcessLock::Result::held && b == a ? "held" : "not held");
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(1));
        std::_Exit(1);
    }
    std::printf("api %s, usb %s\n", text(a), text(b));
    return 0;
}

int main(int argc, char **argv)
{
    self = argv[0];
    if (argc == 3) {
        prefix = argv[2];
        return other_program(argv[1]);
    }
    /* neither real programs' locks nor those of the same test in another build */
#ifdef _WIN32
    prefix = "Local\\";
#else
    const char *const folder = std::getenv("TMPDIR");

    prefix = std::string(folder && *folder ? folder : "/tmp") + "/";
#endif
    prefix += "simplersp-test-" + std::to_string(getpid()) + "-";

    listing();
    receivers_without_serial();
    selecting();
    rspduo();
    defaults();
    slow_receivers();
    failures();
    locking();
    no_locks();
#ifndef _WIN32
    lock_files();
#endif
    many_threads();
    no_waiting_for_another();
#ifndef _WIN32
    leaving();
    /* a real program's lock files stay, these would pile up */
    if (std::system(("rm -f \"" + prefix + "\"*.lock").c_str())) {}
#endif
    return check_result();
}
