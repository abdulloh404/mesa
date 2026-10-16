// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use std::ptr::NonNull;

use nvk_video_vk_rs::slice_from_vk;
use nvk_video_vk_rs::OutArray;

use crate::ffi;
use crate::video::alloc::Alloc;
use crate::video::catch_panic;
use crate::video::decode::Decoder;
use crate::video::GpuAddr;
use crate::Result;

/// A video session.
///
/// The `VkVideoSessionKHR` handle points at `vk`, and so at the whole
/// session. `vk` is initialized from creation to destruction, the memory
/// sizes are set at creation, and `decoder` is for the codec of `vk.op`.
#[repr(C)]
pub(crate) struct Session {
    vk: ffi::vk_video_session,
    /// The coloc, mbhist and history memory, in bind index order.
    mems: [Mem; 3],
    decoder: Decoder,
}

/// A memory binding of a session.
///
/// `size_B` and `align_B` are set at creation and do not change, and `addr`
/// is 0 until the application binds memory.
#[derive(Debug, Clone, Copy)]
struct Mem {
    size_B: u64,
    align_B: u32,
    addr: u64,
}

fn create_video_session(
    dev: &ffi::nvk_device,
    create_info: &ffi::VkVideoSessionCreateInfoKHR,
    allocator: Option<&ffi::VkAllocationCallbacks>,
) -> Result<ffi::VkVideoSessionKHR> {
    let alloc = Alloc::<Session>::zeroed(dev, allocator)?;
    let vid = alloc.as_ptr();

    // SAFETY: `vid` is memory for a Session, and the runtime initializes
    // `vk` in place.
    let res = unsafe {
        ffi::vk_video_session_init(
            std::ptr::from_ref(&dev.vk).cast_mut(),
            &raw mut (*vid).vk,
            create_info,
        )
    };
    if res != ffi::VK_SUCCESS {
        return Err(res);
    }

    // SAFETY: `vk` was initialized above.
    let vk = unsafe { &(*vid).vk };
    let Some(decoder) = Decoder::new(vk.op) else {
        // SAFETY: as above.
        unsafe { ffi::vk_video_session_finish(&raw mut (*vid).vk) };
        return Err(ffi::VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR);
    };
    let mems = decoder.mem_sizes(vk).map(|size| Mem {
        size_B: size.into(),
        align_B: 256,
        addr: 0,
    });

    // SAFETY: `vid` is memory for a Session, and writing the fields does not
    // drop their zeroed contents.
    unsafe {
        (&raw mut (*vid).mems).write(mems);
        (&raw mut (*vid).decoder).write(decoder);
    }
    let vid = alloc.into_raw().as_ptr();
    // SAFETY: `vk` was initialized above.
    Ok(unsafe { ffi::vk_video_session_to_handle(&raw mut (*vid).vk) })
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_CreateVideoSessionKHR(
    device: ffi::VkDevice,
    pCreateInfo: &ffi::VkVideoSessionCreateInfoKHR,
    pAllocator: Option<&ffi::VkAllocationCallbacks>,
    pVideoSession: &mut ffi::VkVideoSessionKHR,
) -> ffi::VkResult {
    // SAFETY: the device is valid for the call.
    let dev = unsafe { &*ffi::nvk_device_from_handle(device) };

    catch_panic(
        || match create_video_session(dev, pCreateInfo, pAllocator) {
            Ok(vid) => {
                *pVideoSession = vid;
                ffi::VK_SUCCESS
            }
            Err(error) => error,
        },
    )
    .unwrap_or(ffi::VK_ERROR_UNKNOWN)
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_DestroyVideoSessionKHR(
    device: ffi::VkDevice,
    videoSession: ffi::VkVideoSessionKHR,
    pAllocator: Option<&ffi::VkAllocationCallbacks>,
) {
    // SAFETY: the handle is NULL or a session of the device, which is valid
    // for the call.
    let (dev, vid) = unsafe {
        (
            &*ffi::nvk_device_from_handle(device),
            ffi::vk_video_session_from_handle(videoSession).cast::<Session>(),
        )
    };
    let Some(vid) = NonNull::new(vid) else {
        return;
    };

    // SAFETY: the session came from create_video_session(), and no command
    // buffer using it is still pending, per the valid usage.
    unsafe {
        std::ptr::drop_in_place(&raw mut (*vid.as_ptr()).decoder);
        ffi::vk_video_session_finish(&raw mut (*vid.as_ptr()).vk);
        drop(Alloc::from_raw(dev, pAllocator, vid));
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_GetVideoSessionMemoryRequirementsKHR(
    device: ffi::VkDevice,
    videoSession: ffi::VkVideoSessionKHR,
    pMemoryRequirementsCount: &mut u32,
    pMemoryRequirements: *mut ffi::VkVideoSessionMemoryRequirementsKHR,
) -> ffi::VkResult {
    // SAFETY: the device and the session are valid for the call, and the
    // memory sizes do not change after creation.
    let (pdev, mems) = unsafe {
        let dev = ffi::nvk_device_from_handle(device);
        let vid = ffi::vk_video_session_from_handle(videoSession);
        (
            &*ffi::nvk_device_physical(dev),
            &(*vid.cast::<Session>()).mems,
        )
    };
    let mem_type_bits =
        u32::try_from((1_u64 << pdev.mem_type_count) - 1).unwrap();

    catch_panic(|| {
        // SAFETY: the count is valid, and the array is NULL or holds
        // `*pMemoryRequirementsCount` elements, per the valid usage.
        let mut out = unsafe {
            OutArray::new(pMemoryRequirementsCount, pMemoryRequirements)
        };
        for (i, mem) in mems.iter().enumerate() {
            if mem.size_B == 0 {
                continue;
            }
            out.append(|m| {
                m.memoryBindIndex = i.try_into().unwrap();
                m.memoryRequirements.size = mem.size_B;
                m.memoryRequirements.alignment = mem.align_B.into();
                m.memoryRequirements.memoryTypeBits = mem_type_bits;
            });
        }
        out.status()
    })
    .unwrap_or(ffi::VK_ERROR_UNKNOWN)
}

/// The GPU address of `offset` into `memory`.
fn memory_address(
    memory: ffi::VkDeviceMemory,
    offset: ffi::VkDeviceSize,
) -> GpuAddr {
    // SAFETY: the memory object is valid for the call, and its BO and VA
    // live as long as it does.
    let addr = unsafe {
        let mem = &*ffi::nvk_device_memory_from_handle(memory);
        (*(*mem.mem).va).addr
    };
    GpuAddr(addr + offset)
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_BindVideoSessionMemoryKHR(
    _device: ffi::VkDevice,
    videoSession: ffi::VkVideoSessionKHR,
    videoSessionBindMemoryCount: u32,
    pBindSessionMemoryInfos: *const ffi::VkBindVideoSessionMemoryInfoKHR,
) -> ffi::VkResult {
    // SAFETY: the session is valid and externally synchronized for the
    // call, and the bind infos are `videoSessionBindMemoryCount` valid
    // structs.
    let (mems, infos) = unsafe {
        let vid = ffi::vk_video_session_from_handle(videoSession);
        (
            &mut (*vid.cast::<Session>()).mems,
            slice_from_vk(pBindSessionMemoryInfos, videoSessionBindMemoryCount),
        )
    };

    catch_panic(|| {
        for info in infos {
            let idx = usize::try_from(info.memoryBindIndex).unwrap();
            debug_assert!(idx < mems.len());
            let Some(mem) = mems.get_mut(idx) else {
                continue;
            };
            mem.addr = memory_address(info.memory, info.memoryOffset).0;
        }
        ffi::VK_SUCCESS
    })
    .unwrap_or(ffi::VK_ERROR_UNKNOWN)
}

/// The video session bound to `cmd`, valid while `cmd` records.
fn bound_session(cmd: &ffi::nvk_cmd_buffer) -> *mut Session {
    let vid = cmd.state.video.vid;
    assert!(!vid.is_null());
    vid.cast()
}

/// The decoder of the video session bound to `cmd`.
///
/// # Safety
///
/// The returned reference must not outlive the current command, and no
/// other reference to the decoder may exist while it lives.
pub(crate) unsafe fn bound_decoder<'a>(
    cmd: &ffi::nvk_cmd_buffer,
) -> &'a mut Decoder {
    // SAFETY: the bound session is valid while `cmd` records, and it is
    // externally synchronized with `cmd`, so no other thread uses it. The
    // caller keeps the reference unique.
    unsafe { &mut (*bound_session(cmd)).decoder }
}

/// The addresses of the bound session's memory: coloc, mbhist and history.
pub(crate) fn session_mems(cmd: &ffi::nvk_cmd_buffer) -> [GpuAddr; 3] {
    // SAFETY: vkCmdBeginVideoCodingKHR binds a valid session, which outlives
    // the commands recorded against it per valid usage.
    let mems = unsafe { &(*bound_session(cmd)).mems };
    mems.map(|m| GpuAddr(m.addr))
}

/// The SPS and PPS of a decode, through `vk_video_get_h264_parameters()`,
/// which honors inline session parameters (`VK_KHR_video_maintenance2`) and
/// falls back to the bound parameters object. Returns copies, so the two paths
/// give the same thing.
pub(crate) fn h264_parameters(
    cmd: &ffi::nvk_cmd_buffer,
    frame: &ffi::VkVideoDecodeInfoKHR,
    h264: &ffi::VkVideoDecodeH264PictureInfoKHR,
) -> (
    ffi::StdVideoH264SequenceParameterSet,
    ffi::StdVideoH264PictureParameterSet,
) {
    let mut sps: *const ffi::StdVideoH264SequenceParameterSet =
        std::ptr::null();
    let mut pps: *const ffi::StdVideoH264PictureParameterSet = std::ptr::null();
    // SAFETY: the session, the bound parameters object and the decode info
    // are valid for the call. The helper returns NULL or pointers into the
    // parameters object or the decode info, which are read before returning.
    unsafe {
        ffi::vk_video_get_h264_parameters(
            &raw const (*bound_session(cmd)).vk,
            cmd.state.video.params,
            frame,
            h264,
            &mut sps,
            &mut pps,
        );
        (*sps.as_ref().unwrap(), *pps.as_ref().unwrap())
    }
}
