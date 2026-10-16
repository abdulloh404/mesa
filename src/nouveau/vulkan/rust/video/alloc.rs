// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

// Unused until the session object moves to Rust.
#![expect(dead_code)]

use std::ptr::NonNull;

use crate::ffi;
use crate::Result;

/// The application allocator as the runtime takes it: the given one, or
/// NULL for the device's.
fn allocator_ptr(
    allocator: Option<&ffi::VkAllocationCallbacks>,
) -> *const ffi::VkAllocationCallbacks {
    allocator.map_or(std::ptr::null(), std::ptr::from_ref)
}

/// Object memory for a `T`, from the device allocator and the
/// application's.
///
/// The memory is `size_of::<T>()` bytes, aligned for `T`, and starts zeroed,
/// which in general is not a valid `T`. The guard owns it and frees it with
/// the same allocators when dropped, without dropping a `T`.
pub(crate) struct Alloc<'a, T> {
    ptr: NonNull<T>,
    dev: &'a ffi::nvk_device,
    allocator: Option<&'a ffi::VkAllocationCallbacks>,
}

impl<'a, T> Alloc<'a, T> {
    /// Allocates zeroed memory for a `T`.
    pub(crate) fn zeroed(
        dev: &'a ffi::nvk_device,
        allocator: Option<&'a ffi::VkAllocationCallbacks>,
    ) -> Result<Self> {
        // SAFETY: the device allocator is valid for the device's lifetime,
        // and the application allocator, if given, for the call.
        let ptr = unsafe {
            ffi::vk_zalloc2(
                &dev.vk.alloc,
                allocator_ptr(allocator),
                std::mem::size_of::<T>(),
                std::mem::align_of::<T>(),
                ffi::VK_SYSTEM_ALLOCATION_SCOPE_OBJECT,
            )
        };
        let ptr =
            NonNull::new(ptr.cast()).ok_or(ffi::VK_ERROR_OUT_OF_HOST_MEMORY)?;
        Ok(Self {
            ptr,
            dev,
            allocator,
        })
    }

    /// Takes back memory released with [`Alloc::into_raw`].
    ///
    /// # Safety
    ///
    /// `ptr` must come from [`Alloc::into_raw`] on an `Alloc` of `dev`,
    /// `allocator` must be compatible with the allocator it was allocated
    /// with, and the `T` in it must have been dropped or finished.
    pub(crate) unsafe fn from_raw(
        dev: &'a ffi::nvk_device,
        allocator: Option<&'a ffi::VkAllocationCallbacks>,
        ptr: NonNull<T>,
    ) -> Self {
        Self {
            ptr,
            dev,
            allocator,
        }
    }

    /// The memory.
    pub(crate) fn as_ptr(&self) -> *mut T {
        self.ptr.as_ptr()
    }

    /// Releases the memory, for a Vulkan handle to hold.
    pub(crate) fn into_raw(self) -> NonNull<T> {
        let ptr = self.ptr;
        std::mem::forget(self);
        ptr
    }
}

impl<T> Drop for Alloc<'_, T> {
    fn drop(&mut self) {
        // SAFETY: the guard owns the memory, which came from vk_zalloc2()
        // with these allocators.
        unsafe {
            ffi::vk_free2(
                &self.dev.vk.alloc,
                allocator_ptr(self.allocator),
                self.ptr.as_ptr().cast(),
            )
        };
    }
}
