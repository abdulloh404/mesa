// Copyright 2026 Arm Ltd.
// SPDX-License-Identifier: MIT

#[cfg(rusticl_perfetto)]
use mesa_rust_gen::{rusticl_perfetto_trace_begin, rusticl_perfetto_trace_end};
use std::ffi::CStr;

pub(super) struct PerfettoTrace {
    #[cfg(rusticl_perfetto)]
    enabled: bool,
}

impl PerfettoTrace {
    #[inline]
    pub(super) fn new(name: &'static CStr) -> Self {
        #[cfg(rusticl_perfetto)]
        {
            let enabled = unsafe { rusticl_perfetto_trace_begin(name.as_ptr()) };
            Self { enabled }
        }
        #[cfg(not(rusticl_perfetto))]
        {
            let _ = name;
            Self {}
        }
    }
}

impl Drop for PerfettoTrace {
    fn drop(&mut self) {
        #[cfg(rusticl_perfetto)]
        {
            unsafe { rusticl_perfetto_trace_end(self.enabled) };
        }
    }
}
