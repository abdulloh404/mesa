// Copyright © 2024 Collabora, Ltd.
// SPDX-License-Identifier: MIT

mod ffi {
    pub use nvk_bindings_rs::*;
}

/// A Vulkan error code. Never VK_SUCCESS.
pub(crate) type VkError = ffi::VkResult;
pub(crate) type Result<T = ()> = core::result::Result<T, VkError>;

mod video;
