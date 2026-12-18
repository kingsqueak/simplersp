/*
 * The header in C: every check of section 3, as the program's compiler sees it, and each
 * function through the pointer type programs load it with.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "abi_checks.h"

#include <stdio.h>

/* volatile, or the compiler knows the answer and the library need not have the function */
#define HAVE(name) do { sdrplay_api_##name##_t volatile f = sdrplay_api_##name; n += f != 0; } while (0)

int main(void)
{
    int n = 0;

    HAVE(Open);
    HAVE(Close);
    HAVE(ApiVersion);
    HAVE(LockDeviceApi);
    HAVE(UnlockDeviceApi);
    HAVE(GetDevices);
    HAVE(SelectDevice);
    HAVE(ReleaseDevice);
    HAVE(GetErrorString);
    HAVE(GetLastError);
    HAVE(GetLastErrorByType);
    HAVE(DisableHeartbeat);
    HAVE(DebugEnable);
    HAVE(GetDeviceParams);
    HAVE(Init);
    HAVE(Uninit);
    HAVE(Update);
    HAVE(SwapRspDuoActiveTuner);
    HAVE(SwapRspDuoDualTunerModeSampleRate);
    HAVE(SwapRspDuoMode);

    printf("%d functions\n", n);
    return n == 20 ? 0 : 1;
}
