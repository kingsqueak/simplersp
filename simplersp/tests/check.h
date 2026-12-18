/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef SIMPLERSP_CHECK_H
#define SIMPLERSP_CHECK_H

#include <atomic>
#include <cstdio>

/* From any thread */
inline std::atomic<int> checks_bad{0}, checks_done{0};

#define CHECK(what) \
    do { \
        checks_done++; \
        if (!(what)) { \
            checks_bad++; \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #what); \
        } \
    } while (0)

inline int check_result()
{
    std::printf("%d checks, %d failed\n", checks_done.load(), checks_bad.load());
    return checks_bad ? 1 : 0;
}

#endif
