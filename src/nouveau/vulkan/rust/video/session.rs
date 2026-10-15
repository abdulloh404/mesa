// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

use crate::ffi;
use crate::video::GpuAddr;

/// The bound video session of a command buffer.
fn bound_session(cmd: &ffi::nvk_cmd_buffer) -> &ffi::nvk_video_session {
    // SAFETY: vkCmdBeginVideoCodingKHR binds a valid session, which outlives
    // the commands recorded against it per valid usage.
    unsafe { cmd.state.video.vid.as_ref() }.unwrap()
}

/// The addresses of the bound session's memory: coloc, mbhist and history.
pub(crate) fn session_mems(cmd: &ffi::nvk_cmd_buffer) -> [GpuAddr; 3] {
    bound_session(cmd).mems.map(|m| GpuAddr(m.addr))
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
            &bound_session(cmd).vk,
            cmd.state.video.params,
            frame,
            h264,
            &mut sps,
            &mut pps,
        );
        (*sps.as_ref().unwrap(), *pps.as_ref().unwrap())
    }
}
