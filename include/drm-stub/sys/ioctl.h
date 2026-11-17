#pragma once

#include "util/macros.h"

#ifndef O_CLOEXEC
#define O_CLOEXEC	02000000	/* set close_on_exec */
#endif

#include "ioctl_linux.h"

static inline int ioctl(int fildes, int request, ... /* arg */) {
    UNREACHABLE("ioctl");
    return -1;
}
