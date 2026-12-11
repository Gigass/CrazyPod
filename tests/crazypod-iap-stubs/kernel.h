#ifndef TEST_CRAZYPOD_IAP_KERNEL_H
#define TEST_CRAZYPOD_IAP_KERNEL_H

#include "config.h"

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define TIME_AFTER(a, b) ((long)((b) - (a)) < 0)
#define TIME_BEFORE(a, b) ((long)((a) - (b)) < 0)

struct timeout {
    int (*callback)(struct timeout *tmo);
    long data;
    long expires;
};
typedef int (*timeout_cb_type)(struct timeout *tmo);
void timeout_register(struct timeout *tmo,
                      timeout_cb_type callback,
                      int ticks, long data);
void timeout_cancel(struct timeout *tmo);

extern long current_tick;
void sleep(int ticks);

#endif
