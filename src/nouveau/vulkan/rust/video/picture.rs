// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use crate::ffi;
use crate::video::GpuAddr;

/// Identity of a DPB picture, usable as a hash key across frames.
///
/// Two video picture resources match if they refer to the same image
/// subresource and specify the same coded offset and extent, whichever image
/// views name them. With a "layered" DPB a single array image view backs every
/// picture and the array layer selects the picture, so the layer is part of
/// the key. The image pointer is kept as an integer and never dereferenced.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub(crate) struct PictureKey {
    image: usize,
    level: usize,
    layer: u32,
    coded_offset: (i32, i32),
    coded_extent: (u32, u32),
}

/// A DPB or output picture: the image it lives in, and the level, array
/// layer and coded rectangle that select it.
#[derive(Clone, Copy)]
pub(crate) struct Picture<'a> {
    img: &'a ffi::nvk_image,
    levels: [&'a ffi::nil_image_level; 3],
    level: usize,
    layer: u32,
    coded_offset: (i32, i32),
    coded_extent: (u32, u32),
}

impl<'a> Picture<'a> {
    /// Resolves a Vulkan picture resource to the driver image behind it.
    pub(crate) fn new(res: &'a ffi::VkVideoPictureResourceInfoKHR) -> Self {
        // SAFETY: the image view a picture resource names is valid for the
        // call per valid usage, and so is its image, an nvk_image that starts
        // with its vk_image.
        let (view, img) = unsafe {
            let view = &*ffi::nvk_image_view_from_handle(res.imageViewBinding);
            (view, &*view.vk.image.cast::<ffi::nvk_image>())
        };
        let level = usize::try_from(view.vk.base_mip_level).unwrap();
        assert!(level < usize::try_from(img.planes[0].nil.num_levels).unwrap());

        Picture {
            img,
            levels: img.planes.each_ref().map(|p| &p.nil.levels[level]),
            level,
            layer: view.vk.base_array_layer + res.baseArrayLayer,
            coded_offset: (res.codedOffset.x, res.codedOffset.y),
            coded_extent: (res.codedExtent.width, res.codedExtent.height),
        }
    }

    /// The picture's identity for DPB tracking.
    pub(crate) fn key(&self) -> PictureKey {
        PictureKey {
            image: std::ptr::from_ref(self.img).addr(),
            level: self.level,
            layer: self.layer,
            coded_offset: self.coded_offset,
            coded_extent: self.coded_extent,
        }
    }

    /// Base address of plane `P` for this picture's level and array layer.
    /// For a "separated" DPB the layer is 0. For a "layered" DPB the layer
    /// selects the picture within the array image.
    pub(crate) fn plane_base<const P: usize>(&self) -> GpuAddr {
        const { assert!(P < 3, "plane out of bounds") };
        let plane = &self.img.planes[P];
        GpuAddr(
            plane.addr
                + self.levels[P].offset_B
                + u64::from(self.layer) * plane.nil.array_stride_B,
        )
    }

    /// Row stride in bytes of plane `P` at this picture's level.
    pub(crate) fn pitch<const P: usize>(&self) -> u32 {
        const { assert!(P < 3, "plane out of bounds") };
        self.levels[P].row_stride_B
    }

    /// log2 of the GOB height of plane 0's tiling at this picture's level.
    pub(crate) fn y_log2(&self) -> u8 {
        self.levels[0].tiling.y_log2
    }
}
