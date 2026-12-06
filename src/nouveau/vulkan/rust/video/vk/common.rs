// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use std::marker::PhantomData;

use nvk_bindings_rs::VkBaseInStructure;
use nvk_bindings_rs::VkBaseOutStructure;
use nvk_bindings_rs::VkResult;
use nvk_bindings_rs::VkStructureType;
use nvk_bindings_rs::VK_INCOMPLETE;
use nvk_bindings_rs::VK_SUCCESS;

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

    /// The `pNext` chain of this struct, for filling the structs in it.
    fn chain_mut(&mut self) -> ChainMut<'_, Self> {
        let base = std::ptr::from_mut(self).cast::<VkBaseOutStructure>();
        // SAFETY: Self starts with the sType/pNext header.
        let next = unsafe { (*base).pNext };
        ChainMut {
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

/// The `pNext` chain of a struct of type `B` that the driver fills.
///
/// The structs in the chain are separate from `B` and from each other, and
/// at most one of them is borrowed at a time: [`ChainMut::find_mut`]
/// consumes the chain.
pub struct ChainMut<'a, B> {
    next: *mut VkBaseOutStructure,
    _base: PhantomData<&'a mut B>,
}

impl<'a, B> ChainMut<'a, B> {
    /// The first struct of type `T` in the chain.
    pub fn find_mut<T: TaggedStruct + Extends<B>>(self) -> Option<&'a mut T> {
        let mut cur = self.next;
        while !cur.is_null() {
            // SAFETY: every struct in the chain of a valid struct is valid
            // for as long as the struct at its head.
            let node = unsafe { &*cur };
            if node.sType == T::STYPE {
                // SAFETY: the sType says this struct is a T, and consuming
                // the chain keeps this the only reference into it.
                return Some(unsafe { &mut *cur.cast::<T>() });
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

/// The count and array of a Vulkan query that returns an array, as
/// `vk_outarray` does in C.
///
/// `*count` is the number of elements filled so far, and never exceeds the
/// capacity the application passed. With a NULL array, nothing is written
/// and `*count` counts every element appended.
pub struct OutArray<'a, T> {
    data: Option<&'a mut [T]>,
    count: &'a mut u32,
    wanted: u32,
}

impl<'a, T> OutArray<'a, T> {
    /// # Safety
    ///
    /// When `data` is not NULL, it must point to `*count` valid `T`s that
    /// stay valid for `'a`.
    pub unsafe fn new(count: &'a mut u32, data: *mut T) -> Self {
        let data = if data.is_null() {
            None
        } else {
            let len = usize::try_from(*count).unwrap();
            // SAFETY: per this function's contract.
            Some(unsafe { std::slice::from_raw_parts_mut(data, len) })
        };
        *count = 0;
        Self {
            data,
            count,
            wanted: 0,
        }
    }

    /// Appends an element, set by `f`, if there is room for it.
    pub fn append(&mut self, f: impl FnOnce(&mut T)) {
        self.wanted += 1;
        let Some(data) = &mut self.data else {
            *self.count += 1;
            return;
        };
        if let Some(elem) = data.get_mut(usize::try_from(*self.count).unwrap())
        {
            f(elem);
            *self.count += 1;
        }
    }

    /// `VK_INCOMPLETE` if some elements did not fit, else `VK_SUCCESS`.
    pub fn status(&self) -> VkResult {
        if *self.count < self.wanted {
            VK_INCOMPLETE
        } else {
            VK_SUCCESS
        }
    }
}
