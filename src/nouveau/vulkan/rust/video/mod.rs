// Copyright © 2024 Collabora, Ltd.
// SPDX-License-Identifier: MIT
//
// Thanks to Averne for the work on the Nvdec tracer. None of the decode work
// would have been possible otherwise.

#![deny(clippy::as_conversions)]

use crate::ffi;

mod alloc;
mod cmd_buffer;
pub mod decode;
mod physical_device;
mod picture;
mod session;

fn align_u32(value: u32, alignment: u32) -> u32 {
    debug_assert!(alignment.is_power_of_two());
    (value + alignment - 1) & !(alignment - 1)
}

/// A GPU virtual address.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct GpuAddr(u64);

impl GpuAddr {
    /// The address in the form the engine's offset methods take: shifted
    /// right by 8, so the low 8 bits have to be zero for the address to
    /// survive the round trip.
    fn hi8(self) -> u32 {
        assert!(
            self.0 & 0xff == 0,
            "address {:#x} is not 256B aligned",
            self.0
        );
        (self.0 >> 8).try_into().unwrap()
    }
}

/// The GPU address of `offset` into `buffer`.
fn buffer_address(buffer: ffi::VkBuffer, offset: ffi::VkDeviceSize) -> GpuAddr {
    // SAFETY: the buffers a command names are valid for the call per valid
    // usage.
    let buffer = unsafe { &*ffi::nvk_buffer_from_handle(buffer) };
    // SAFETY: the buffer is valid, see above.
    GpuAddr(unsafe { ffi::vk_buffer_address(&buffer.vk, offset) })
}

/// Runs `f` and returns `None` if it panics, so that a panic in the video
/// code fails the call instead of aborting the process, as
/// `nak_compile_shader()` does.
fn catch_panic<R>(f: impl FnOnce() -> R) -> Option<R> {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(f)).ok()
}
