/*
 * Every function out of order, with NULL and with nonsense (sections 3.1, 4 and 10.6).
 * No receiver is listed or opened: every call here is one that has to be refused.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "from_c.h"
#include "sdrplay_api.h"

static int stale_target;

struct Args {
    sdrplay_api_DeviceT device = {};
    sdrplay_api_DeviceT list[4] = {};
    sdrplay_api_DeviceParamsT *params = nullptr;
    sdrplay_api_CallbackFnsT fns = {};
    sdrplay_api_TunerSelectT tuner = sdrplay_api_Tuner_A;
    double rate = 6000000.0;
    unsigned int n = 77;
};

/* Each call that takes a handle, with good arguments otherwise */
static std::vector<sdrplay_api_ErrT> with_handle(HANDLE dev)
{
    Args a;

    a.device.dev = dev;
    return {
        sdrplay_api_ReleaseDevice(&a.device),
        sdrplay_api_GetDeviceParams(dev, &a.params),
        sdrplay_api_Init(dev, &a.fns, nullptr),
        sdrplay_api_Uninit(dev),
        sdrplay_api_Update(dev, sdrplay_api_Tuner_A, sdrplay_api_Update_Tuner_Frf, sdrplay_api_Update_Ext1_None),
        sdrplay_api_SwapRspDuoActiveTuner(dev, &a.tuner, sdrplay_api_RspDuo_AMPORT_2),
        sdrplay_api_SwapRspDuoDualTunerModeSampleRate(dev, &a.rate, 8000000.0),
        sdrplay_api_SwapRspDuoMode(&a.device, &a.params, sdrplay_api_RspDuoMode_Single_Tuner, 6000000.0,
                                   sdrplay_api_Tuner_A, sdrplay_api_BW_1_536, sdrplay_api_IF_1_620,
                                   sdrplay_api_RspDuo_AMPORT_2),
    };
}

static void closed()
{
    Args a;
    float version = 1.0f;

    CHECK(sdrplay_api_Close() == sdrplay_api_Fail);
    CHECK(sdrplay_api_ApiVersion(&version) == sdrplay_api_Fail);
    CHECK(version == 1.0f);
    CHECK(sdrplay_api_LockDeviceApi() == sdrplay_api_Fail);
    CHECK(sdrplay_api_UnlockDeviceApi() == sdrplay_api_Fail);
    CHECK(sdrplay_api_GetDevices(a.list, &a.n, 4) == sdrplay_api_Fail);
    CHECK(a.n == 0);
    CHECK(sdrplay_api_SelectDevice(&a.device) == sdrplay_api_Fail);
    CHECK(sdrplay_api_DisableHeartbeat() == sdrplay_api_Fail);
    CHECK(sdrplay_api_DebugEnable(nullptr, sdrplay_api_DbgLvl_Verbose) == sdrplay_api_Fail);
    for (sdrplay_api_ErrT e : with_handle(nullptr)) CHECK(e == sdrplay_api_Fail);
    for (sdrplay_api_ErrT e : with_handle(&stale_target)) CHECK(e == sdrplay_api_Fail);
}

static void null_arguments()
{
    Args a;
    const HANDLE dev = &stale_target;

    CHECK(sdrplay_api_ApiVersion(nullptr) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_GetDevices(nullptr, &a.n, 4) == sdrplay_api_InvalidParam);
    CHECK(a.n == 0);
    CHECK(sdrplay_api_GetDevices(a.list, nullptr, 4) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_SelectDevice(nullptr) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_ReleaseDevice(nullptr) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_GetDeviceParams(dev, nullptr) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_Init(dev, nullptr, nullptr) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_SwapRspDuoActiveTuner(dev, nullptr, sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_SwapRspDuoDualTunerModeSampleRate(dev, nullptr, 8e6) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_SwapRspDuoMode(nullptr, &a.params, sdrplay_api_RspDuoMode_Single_Tuner, 6e6, sdrplay_api_Tuner_A,
                                     sdrplay_api_BW_1_536, sdrplay_api_IF_1_620,
                                     sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_InvalidParam);
    CHECK(sdrplay_api_SwapRspDuoMode(&a.device, nullptr, sdrplay_api_RspDuoMode_Single_Tuner, 6e6, sdrplay_api_Tuner_A,
                                     sdrplay_api_BW_1_536, sdrplay_api_IF_1_620,
                                     sdrplay_api_RspDuo_AMPORT_2) == sdrplay_api_InvalidParam);
}

static void not_selected()
{
    sdrplay_api_DeviceParamsT *params = reinterpret_cast<sdrplay_api_DeviceParamsT *>(&stale_target);

    for (HANDLE dev : {static_cast<HANDLE>(nullptr), static_cast<HANDLE>(&stale_target),
                       reinterpret_cast<HANDLE>(static_cast<size_t>(1)), reinterpret_cast<HANDLE>(~static_cast<size_t>(0))})
        for (sdrplay_api_ErrT e : with_handle(dev)) CHECK(e == sdrplay_api_NotInitialised);

    CHECK(sdrplay_api_GetDeviceParams(&stale_target, &params) == sdrplay_api_NotInitialised);
    CHECK(params == nullptr);
    CHECK(sdrplay_api_DebugEnable(&stale_target, sdrplay_api_DbgLvl_Disable) == sdrplay_api_NotInitialised);
}

static void error_strings()
{
    std::set<std::string> seen;

    for (int i = 0; i <= 24; i++) {
        const char *s = error_string_from_c(i);

        CHECK(s && *s);
        if (s) seen.insert(s);
    }
    CHECK(seen.size() == 25);
    for (int i : {-1, 25, 1000, 0x7fffffff, static_cast<int>(0x80000000u)}) {
        const char *s = error_string_from_c(i);

        CHECK(s && *s);
    }
}

static void last_error()
{
    Args a;
    unsigned long long when = 5;
    sdrplay_api_ErrorInfoT *e;

    /* a fresh Open has nothing to report, and GetLastError gives no NULL even so */
    CHECK(sdrplay_api_GetLastErrorByType(nullptr, 0, &when) == nullptr);
    CHECK(when == 0);
    e = sdrplay_api_GetLastError(nullptr);
    CHECK(e && !*e->message && !*e->file && e->line == 0);

    CHECK(sdrplay_api_ApiVersion(nullptr) == sdrplay_api_InvalidParam);
    e = sdrplay_api_GetLastError(nullptr);
    CHECK(e && !std::strcmp(e->function, "sdrplay_api_ApiVersion"));
    CHECK(e && !std::strcmp(e->file, "api.cpp"));
    CHECK(e && e->line > 0 && *e->message);
    e = sdrplay_api_GetLastError(&a.device);
    CHECK(e && !std::strcmp(e->function, "sdrplay_api_ApiVersion"));

    /* after 2020, so ms since 1970 */
    e = sdrplay_api_GetLastErrorByType(nullptr, 0, &when);
    CHECK(e && *e->message && when > 1577836800000ull);
    CHECK(sdrplay_api_GetLastErrorByType(nullptr, 0, nullptr) != nullptr);
    for (int type : {1, 2, 3, 4, -1}) {
        CHECK(sdrplay_api_GetLastErrorByType(nullptr, type, &when) == nullptr);
        CHECK(sdrplay_api_GetLastErrorByType(&a.device, type, nullptr) == nullptr);
    }

    /* a call that works leaves it */
    float version;
    CHECK(sdrplay_api_ApiVersion(&version) == sdrplay_api_Success);
    e = sdrplay_api_GetLastError(nullptr);
    CHECK(e && !std::strcmp(e->function, "sdrplay_api_ApiVersion"));

    /* what one thread holds does not change when another fails */
    std::thread([] { sdrplay_api_SelectDevice(nullptr); }).join();
    CHECK(e && !std::strcmp(e->function, "sdrplay_api_ApiVersion"));
    e = sdrplay_api_GetLastError(nullptr);
    CHECK(e && !std::strcmp(e->function, "sdrplay_api_SelectDevice"));
}

static void sessions()
{
    float version = 0.0f;

    CHECK(sdrplay_api_ApiVersion(&version) == sdrplay_api_Success);
    CHECK(version == SDRPLAY_API_VERSION);
    CHECK(sdrplay_api_DisableHeartbeat() == sdrplay_api_Success);
    CHECK(sdrplay_api_UnlockDeviceApi() == sdrplay_api_Fail);

    for (int level = 0; level <= 4; level++)
        CHECK(debug_enable_from_c(nullptr, level) == sdrplay_api_Success);
    CHECK(sdrplay_api_DebugEnable(nullptr, sdrplay_api_DbgLvl_Disable) == sdrplay_api_Success);
    for (int level : {-1, 5, 99})
        CHECK(debug_enable_from_c(nullptr, level) == sdrplay_api_InvalidParam);

    /* the second Open changes nothing, and the first Close closes */
    CHECK(sdrplay_api_Open() == sdrplay_api_Success);
    CHECK(sdrplay_api_Close() == sdrplay_api_Success);
}

/* Programs call from several threads, and their shutdown can race with them */
static void many_threads()
{
    std::vector<std::thread> threads;

    for (int t = 0; t < 8; t++)
        threads.emplace_back([t] {
            for (int i = 0; i < 2000; i++) {
                float version;

                if (t == 0) sdrplay_api_Open();
                if (t == 1) sdrplay_api_Close();
                sdrplay_api_ApiVersion(&version);
                sdrplay_api_Uninit(&stale_target);
                sdrplay_api_DebugEnable(nullptr, sdrplay_api_DbgLvl_Disable);
                if (!sdrplay_api_GetLastError(nullptr)) std::abort();
            }
        });
    for (std::thread &t : threads) t.join();
    sdrplay_api_Close();
}

int main()
{
    closed();
    error_strings();

    CHECK(sdrplay_api_Open() == sdrplay_api_Success);
    last_error();
    null_arguments();
    not_selected();
    sessions();

    closed();
    CHECK(sdrplay_api_Open() == sdrplay_api_Success);
    not_selected();
    CHECK(sdrplay_api_Close() == sdrplay_api_Success);

    many_threads();
    closed();

    return check_result();
}
