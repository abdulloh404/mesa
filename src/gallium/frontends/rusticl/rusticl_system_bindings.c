/*
 * Copyright 2022 LingMan
 *
 * SPDX-License-Identifier: MIT
 */

#include "rusticl_system_bindings.h"

#include "git_sha1.h"
#include "util/perf/u_perfetto.h"

FILE *
stdout_ptr(void)
{
    return stdout;
}

FILE *
stderr_ptr(void)
{
    return stderr;
}

const char*
mesa_version_string(void)
{
    return PACKAGE_VERSION MESA_GIT_SHA1;
}

bool
rusticl_perfetto_trace_begin(const char *name)
{
    util_perfetto_init();
    bool enabled = util_perfetto_is_tracing_enabled();

    if (enabled)
        util_perfetto_trace_begin(name);

    return enabled;
}

void
rusticl_perfetto_trace_end(bool enabled)
{
    if (enabled)
        util_perfetto_trace_end();
}
