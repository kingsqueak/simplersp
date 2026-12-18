/*
 * simplersp_handback: gives idle receivers back to SDRplay's own software.
 *
 * simplersp leaves its firmware running on a receiver, and SDRplay's service cannot use one in
 * that state. This opens each receiver nobody is using and closes it in the way that returns
 * it to its ROM, as after a replug. It uses simplersp like any program, so it keeps away from
 * a receiver that is in use.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* for setenv, which glibc leaves out of plain C11 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200112L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdrplay_api.h"

static const char *model (unsigned char hw)
{
    switch (hw)
    {
    case SDRPLAY_RSP1_ID:    return "RSP1";
    case SDRPLAY_RSP1A_ID:   return "RSP1A";
    case SDRPLAY_RSP1B_ID:   return "RSP1B";
    case SDRPLAY_RSP2_ID:    return "RSP2";
    case SDRPLAY_RSPduo_ID:  return "RSPduo";
    case SDRPLAY_RSPdx_ID:   return "RSPdx";
    case SDRPLAY_RSPdxR2_ID: return "RSPdx-R2";
    default:                 return "receiver";
    }
}

static const char *reason (sdrplay_api_DeviceT *d)
{
    const sdrplay_api_ErrorInfoT *e = sdrplay_api_GetLastError(d);

    return (e && e->message[0]) ? e->message : "no reason given";
}

int main (int argc, char **argv)
{
    sdrplay_api_DeviceT all[SDRPLAY_MAX_DEVICES];
    unsigned int n = 0, i;
    int k, failed = 0, back = 0, named = argc - 1;
    char unlisted[1024] = "";
    sdrplay_api_ErrT err;

    if ((argc > 1) && (argv[1][0] == '-'))
    {
        printf("usage: %s [serial ...]\n\n"
               "Returns receivers that no program is using to the state they have after a\n"
               "replug, so that SDRplay's own software can use them. All of them, or those\n"
               "with the serial numbers given. It takes about two seconds for each.\n\n"
               "To have simplersp do this each time a program closes a receiver, set\n"
               "SIMPLERSP_ROM_ON_CLOSE=1 in that program's environment.\n", argv[0]);
        return strcmp(argv[1], "-h") && strcmp(argv[1], "--help") ? 2 : 0;
    }

    /* what makes simplersp close a receiver that way */
#ifdef _WIN32
    _putenv_s("SIMPLERSP_ROM_ON_CLOSE", "1");
#else
    setenv("SIMPLERSP_ROM_ON_CLOSE", "1", 1);
#endif

    if ((err = sdrplay_api_Open()) != sdrplay_api_Success)
    {
        fprintf(stderr, "simplersp does not start: %s\n", sdrplay_api_GetErrorString(err));
        return 1;
    }

    /* held to the end, so no other program takes one in between */
    if ((sdrplay_api_LockDeviceApi() != sdrplay_api_Success) ||
        (sdrplay_api_GetDevices(all, &n, SDRPLAY_MAX_DEVICES) != sdrplay_api_Success))
    {
        fprintf(stderr, "The receivers cannot be listed: %s\n", reason(NULL));
        sdrplay_api_Close();
        return 1;
    }

    /* why a receiver is not in the list: in use, or not this user's to open. The next call
       would overwrite it */
    {
        const sdrplay_api_ErrorInfoT *e = sdrplay_api_GetLastError(NULL);

        if (e && e->message[0]) snprintf(unlisted, sizeof unlisted, "%s", e->message);
    }

    for (i = 0; i < n; i++)
    {
        for (k = 1; (k < argc) && strcmp(argv[k], all[i].SerNo); k++) ;
        if (named && (k == argc)) continue;

        if (all[i].hwVer == SDRPLAY_RSPduo_ID)
        {
            all[i].rspDuoMode = sdrplay_api_RspDuoMode_Single_Tuner;
            all[i].tuner = sdrplay_api_Tuner_A;
        }

        if (sdrplay_api_SelectDevice(&all[i]) != sdrplay_api_Success)
        {
            printf("%s %s: left alone, %s\n", model(all[i].hwVer), all[i].SerNo, reason(NULL));
            failed++;
        }
        else if (sdrplay_api_ReleaseDevice(&all[i]) != sdrplay_api_Success)
        {
            printf("%s %s: it did not close, %s\n", model(all[i].hwVer), all[i].SerNo, reason(NULL));
            failed++;
        }
        else
        {
            printf("%s %s: handed back\n", model(all[i].hwVer), all[i].SerNo);
            back++;
        }
    }

    /* the ones named that were not in the list */
    for (k = 1; k < argc; k++)
    {
        for (i = 0; (i < n) && strcmp(argv[k], all[i].SerNo); i++) ;
        if (i < n) continue;
        printf("%s: left alone, it is not among the idle receivers\n", argv[k]);
        failed++;
    }
    if (unlisted[0]) printf("Not listed: %s\n", unlisted);
    if (!back && !failed) printf("No idle receiver.\n");

    sdrplay_api_UnlockDeviceApi();
    sdrplay_api_Close();

    /* not 0 when a receiver that was tried, or named, was not handed back */
    fflush(stdout);
    exit(failed ? 1 : 0);
}
