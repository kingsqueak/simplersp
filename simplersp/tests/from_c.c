/*
 * Calls with numbers that are in no enum. A C program can make them, C++ may not.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "from_c.h"

const char *error_string_from_c(int err)
{
    return sdrplay_api_GetErrorString((sdrplay_api_ErrT) err);
}

sdrplay_api_ErrT debug_enable_from_c(HANDLE dev, int level)
{
    return sdrplay_api_DebugEnable(dev, (sdrplay_api_DbgLvl_t) level);
}
