// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use std::marker::PhantomData;
use std::ptr::NonNull;

use nv_push_rs::Push;

use crate::ffi;
use crate::video::GpuAddr;
use crate::Result;
use crate::VkError;

/// Appends `push` to `p`. The caller reserves `push.len()` dwords first.
pub(crate) fn nv_push_append(p: &mut ffi::nv_push, push: Push) {
    if push.is_empty() {
        return;
    }

    assert!(!p.end.is_null());
    let new_end = p.end.wrapping_add(push.len());
    assert!(new_end <= p.limit);

    // SAFETY: `end` to `limit` is the reserved part of the push buffer, and
    // the range is checked above.
    unsafe { std::ptr::copy_nonoverlapping(push.as_ptr(), p.end, push.len()) };
    p.end = new_end;
}

/// Upload heap memory of a command buffer.
///
/// `ptr` maps `len` bytes for the CPU, which the GPU sees at the 256-byte
/// aligned `addr`. The memory stays valid while the command buffer records,
/// and the `'a` borrow of the command buffer keeps it from being reset.
pub(crate) struct Upload<'a> {
    addr: GpuAddr,
    ptr: NonNull<u8>,
    len: usize,
    _cmd: PhantomData<&'a mut ffi::nvk_cmd_buffer>,
}

impl Upload<'_> {
    /// The GPU address of the memory.
    pub(crate) fn addr(&self) -> GpuAddr {
        self.addr
    }

    /// Copies `val` to the start of the memory.
    pub(crate) fn write<T: Copy>(&mut self, val: &T) {
        let size = std::mem::size_of::<T>();
        assert!(size <= self.len);
        // SAFETY: the memory has room for `size` bytes, checked above, and
        // `val` is a separate object.
        unsafe {
            std::ptr::copy_nonoverlapping(
                std::ptr::from_ref(val).cast::<u8>(),
                self.ptr.as_ptr(),
                size,
            )
        };
    }
}

/// Upload, push and error helpers on the command buffer of a video command.
pub(crate) trait CmdBufferExt {
    /// Suballocates `len` bytes of upload heap.
    fn upload(&mut self, len: u32) -> Result<Upload<'_>>;

    /// Suballocates upload heap for `val` and copies it in.
    fn upload_val<T: Copy>(&mut self, val: &T) -> Result<GpuAddr> {
        let mut upload =
            self.upload(std::mem::size_of::<T>().try_into().unwrap())?;
        upload.write(val);
        Ok(upload.addr())
    }

    /// Suballocates `len` bytes of upload heap without initializing them.
    fn upload_uninit(&mut self, len: u32) -> Result<GpuAddr> {
        Ok(self.upload(len)?.addr())
    }

    /// Appends `push` to the command buffer.
    fn push(&mut self, push: Push);

    /// Records `error` as the command buffer's error, as
    /// `vk_command_buffer_set_error()` does.
    fn set_error(&mut self, error: VkError);
}

impl CmdBufferExt for ffi::nvk_cmd_buffer {
    fn upload(&mut self, len: u32) -> Result<Upload<'_>> {
        let mut ptr = std::ptr::null_mut();
        let mut addr = 0;
        // SAFETY: the command buffer is externally synchronized for the call.
        let res = unsafe {
            ffi::nvk_cmd_buffer_upload_alloc(
                self, len, 256, &mut addr, &mut ptr,
            )
        };
        if res != ffi::VK_SUCCESS {
            return Err(res);
        }
        Ok(Upload {
            addr: GpuAddr(addr),
            ptr: NonNull::new(ptr.cast()).unwrap(),
            len: len.try_into().unwrap(),
            _cmd: PhantomData,
        })
    }

    fn push(&mut self, push: Push) {
        // SAFETY: the command buffer is externally synchronized for the call.
        let p = unsafe {
            ffi::nvk_cmd_buffer_push(self, push.len().try_into().unwrap())
        };
        // SAFETY: nvk_cmd_buffer_push() returns the command buffer's push,
        // with `push.len()` dwords reserved.
        nv_push_append(unsafe { &mut *p }, push);
    }

    fn set_error(&mut self, error: VkError) {
        // SAFETY: the command buffer is externally synchronized for the call,
        // and the file name is NUL-terminated.
        unsafe {
            ffi::__vk_command_buffer_set_error(
                &mut self.vk,
                error,
                concat!(file!(), "\0").as_ptr().cast(),
                line!().try_into().unwrap(),
            )
        };
    }
}
