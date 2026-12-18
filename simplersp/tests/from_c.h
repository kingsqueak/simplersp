/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef SIMPLERSP_FROM_C_H
#define SIMPLERSP_FROM_C_H

#include "sdrplay_api.h"

#ifdef __cplusplus
extern "C" {
#endif

const char *error_string_from_c(int err);
sdrplay_api_ErrT debug_enable_from_c(HANDLE dev, int level);

#ifdef __cplusplus
}
#endif

#endif
