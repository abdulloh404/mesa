// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use std::marker::PhantomData;

use nvk_bindings_rs::VkBaseInStructure;
use nvk_bindings_rs::VkStructureType;

/// A Vulkan struct that starts with an `sType`/`pNext` header.
///
/// # Safety
///
/// `STYPE` must be the `sType` the Vulkan headers define for `Self`, and
/// `Self` must start with the `sType`/`pNext` header.
pub unsafe trait TaggedStruct: Sized {
    const STYPE: VkStructureType;

    /// The `pNext` chain of this struct.
    fn chain(&self) -> Chain<'_, Self> {
        let base = std::ptr::from_ref(self).cast::<VkBaseInStructure>();
        // SAFETY: Self starts with the sType/pNext header.
        let next = unsafe { (*base).pNext };
        Chain {
            next,
            _base: PhantomData,
        }
    }
}

/// `Self` may appear in the `pNext` chain of `B`, per its `structextends`
/// in the registry.
pub trait Extends<B> {}

/// The `pNext` chain of a struct of type `B`.
pub struct Chain<'a, B> {
    next: *const VkBaseInStructure,
    _base: PhantomData<&'a B>,
}

impl<'a, B> Chain<'a, B> {
    /// The first struct of type `T` in the chain.
    pub fn find<T: TaggedStruct + Extends<B>>(&self) -> Option<&'a T> {
        let mut cur = self.next;
        while !cur.is_null() {
            // SAFETY: every struct in the chain of a valid struct is valid
            // for as long as the struct at its head.
            let node = unsafe { &*cur };
            if node.sType == T::STYPE {
                // SAFETY: the sType says this struct is a T.
                return Some(unsafe { &*cur.cast::<T>() });
            }
            cur = node.pNext;
        }
        None
    }
}

/// A pointer and count pair as a slice. The pointer is not read when the
/// count is 0, as Vulkan specifies.
///
/// # Safety
///
/// When `count` is not 0, `ptr` must point to `count` valid `T`s that stay
/// valid for `'a`.
pub unsafe fn slice_from_vk<'a, T>(ptr: *const T, count: u32) -> &'a [T] {
    let len = usize::try_from(count).unwrap();
    if len == 0 {
        return &[];
    }
    assert!(!ptr.is_null());
    // SAFETY: per this function's contract.
    unsafe { std::slice::from_raw_parts(ptr, len) }
}
