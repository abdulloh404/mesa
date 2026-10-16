// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use nvk_video_vk_rs::OutArray;
use nvk_video_vk_rs::TaggedStruct;

use crate::ffi;
use crate::video::catch_panic;
use crate::Result;

/// `VK_MAKE_VIDEO_STD_VERSION()`, which bindgen cannot evaluate.
const fn make_video_std_version(major: u32, minor: u32, patch: u32) -> u32 {
    (major << 22) | (minor << 12) | patch
}

/// `VK_STD_VULKAN_VIDEO_CODEC_H264_DECODE_SPEC_VERSION`.
const H264_DECODE_SPEC_VERSION: u32 = make_video_std_version(1, 0, 0);

fn video_capabilities(
    profile: &ffi::VkVideoProfileInfoKHR,
    caps: &mut ffi::VkVideoCapabilitiesKHR,
) -> Result {
    caps.flags = 0;
    caps.minBitstreamBufferOffsetAlignment = 256;
    caps.minBitstreamBufferSizeAlignment = 256;
    caps.pictureAccessGranularity.width = ffi::VK_VIDEO_H264_MACROBLOCK_WIDTH;
    caps.pictureAccessGranularity.height = ffi::VK_VIDEO_H264_MACROBLOCK_HEIGHT;
    caps.minCodedExtent.width = 48;
    caps.minCodedExtent.height = ffi::VK_VIDEO_H264_MACROBLOCK_HEIGHT;
    caps.maxCodedExtent.width = 4096;
    caps.maxCodedExtent.height = 4096;

    if let Some(dec_caps) = caps
        .chain_mut()
        .find_mut::<ffi::VkVideoDecodeCapabilitiesKHR>()
    {
        dec_caps.flags =
            ffi::VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR;
    }

    // H264 allows different luma and chroma bit depths
    if profile.lumaBitDepth != profile.chromaBitDepth {
        return Err(ffi::VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR);
    }

    if profile.chromaSubsampling != ffi::VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR
    {
        return Err(ffi::VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR);
    }

    match profile.videoCodecOperation {
        ffi::VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR => {
            let h264_profile = profile
                .chain()
                .find::<ffi::VkVideoDecodeH264ProfileInfoKHR>()
                .unwrap();
            if ![
                ffi::STD_VIDEO_H264_PROFILE_IDC_BASELINE,
                ffi::STD_VIDEO_H264_PROFILE_IDC_MAIN,
                ffi::STD_VIDEO_H264_PROFILE_IDC_HIGH,
            ]
            .contains(&h264_profile.stdProfileIdc)
            {
                return Err(
                    ffi::VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR,
                );
            }

            if profile.lumaBitDepth
                != ffi::VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR
            {
                return Err(
                    ffi::VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR,
                );
            }

            let h264_caps = caps
                .chain_mut()
                .find_mut::<ffi::VkVideoDecodeH264CapabilitiesKHR>()
                .unwrap();
            h264_caps.fieldOffsetGranularity.x = 0;
            h264_caps.fieldOffsetGranularity.y = 0;
            h264_caps.maxLevelIdc = ffi::STD_VIDEO_H264_LEVEL_IDC_5_2;

            caps.flags =
                ffi::VK_VIDEO_CAPABILITY_SEPARATE_REFERENCE_IMAGES_BIT_KHR;
            caps.maxDpbSlots = 17;
            caps.maxActiveReferencePictures = 16;
            let name =
                ffi::VK_STD_VULKAN_VIDEO_CODEC_H264_DECODE_EXTENSION_NAME;
            for (d, s) in
                caps.stdHeaderVersion.extensionName.iter_mut().zip(name)
            {
                *d = std::ffi::c_char::from_ne_bytes([*s]);
            }
            caps.stdHeaderVersion.specVersion = H264_DECODE_SPEC_VERSION;
            Ok(())
        }
        _ => Err(ffi::VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_GetPhysicalDeviceVideoCapabilitiesKHR(
    _physicalDevice: ffi::VkPhysicalDevice,
    pVideoProfile: &ffi::VkVideoProfileInfoKHR,
    pCapabilities: &mut ffi::VkVideoCapabilitiesKHR,
) -> ffi::VkResult {
    catch_panic(|| match video_capabilities(pVideoProfile, pCapabilities) {
        Ok(()) => ffi::VK_SUCCESS,
        Err(error) => error,
    })
    .unwrap_or(ffi::VK_ERROR_UNKNOWN)
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_GetPhysicalDeviceVideoFormatPropertiesKHR(
    _physicalDevice: ffi::VkPhysicalDevice,
    pVideoFormatInfo: &ffi::VkPhysicalDeviceVideoFormatInfoKHR,
    pVideoFormatPropertyCount: &mut u32,
    pVideoFormatProperties: *mut ffi::VkVideoFormatPropertiesKHR,
) -> ffi::VkResult {
    catch_panic(|| {
        // SAFETY: the count is valid, and the array is NULL or holds
        // `*pVideoFormatPropertyCount` elements, per the valid usage.
        let mut out = unsafe {
            OutArray::new(pVideoFormatPropertyCount, pVideoFormatProperties)
        };

        let decode_usage = ffi::VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR
            | ffi::VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR;

        let video_usage = pVideoFormatInfo.imageUsage
            & (decode_usage
                | ffi::VK_IMAGE_USAGE_VIDEO_DECODE_SRC_BIT_KHR
                | ffi::VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR
                | ffi::VK_IMAGE_USAGE_VIDEO_ENCODE_DST_BIT_KHR
                | ffi::VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR);

        // imageUsage names the usages the returned formats have to support,
        // so a usage we cannot serve has to fail the query: there is no
        // encode support, and decode sources are buffers, not images.
        if video_usage & !decode_usage != 0 {
            return ffi::VK_ERROR_IMAGE_USAGE_NOT_SUPPORTED_KHR;
        }

        if video_usage == 0 {
            return ffi::VK_ERROR_IMAGE_USAGE_NOT_SUPPORTED_KHR;
        }

        out.append(|p| {
            p.format = ffi::VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
            p.imageType = ffi::VK_IMAGE_TYPE_2D;
            p.imageTiling = ffi::VK_IMAGE_TILING_OPTIMAL;
            // Report the create flags video images actually support.
            p.imageCreateFlags = ffi::VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT
                | ffi::VK_IMAGE_CREATE_EXTENDED_USAGE_BIT
                | ffi::VK_IMAGE_CREATE_ALIAS_BIT;
            // Only VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR
            // is advertised, so DPB and decode output usage always come
            // together on the same image.
            p.imageUsageFlags = pVideoFormatInfo.imageUsage
                | decode_usage
                | ffi::VK_IMAGE_USAGE_SAMPLED_BIT
                | ffi::VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                | ffi::VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        });
        out.status()
    })
    .unwrap_or(ffi::VK_ERROR_UNKNOWN)
}
