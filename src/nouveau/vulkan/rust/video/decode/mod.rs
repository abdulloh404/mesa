// Copyright © 2024 Collabora, Ltd
// SPDX-License-Identifier: MIT

use crate::ffi;
use crate::video::catch_panic;
use crate::video::cmd_buffer::nv_push_append;
use crate::video::cmd_buffer::CmdBufferExt;
use crate::Result;
use nv_push_rs;
use nvidia_headers::classes::cl906f::mthd as cl906f;
use nvidia_headers::classes::clc5b0::NVC5B0_VIDEO_DECODER;
use nvidia_headers::Mthd;

mod h264;

/// The decoder state of a session, for the codec the session was created
/// for.
pub(crate) enum Decoder {
    H264(h264::Decoder),
}

impl Decoder {
    /// The decoder for a session with the codec operation `op`.
    fn new(op: ffi::VkVideoCodecOperationFlagsKHR) -> Self {
        match op {
            ffi::VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR => {
                Decoder::H264(h264::Decoder::default())
            }
            _ => panic!("unsupported video codec operation {op:#x}"),
        }
    }

    fn begin(
        &mut self,
        cmd: &mut ffi::nvk_cmd_buffer,
        begin_info: &ffi::VkVideoBeginCodingInfoKHR,
    ) {
        match self {
            Decoder::H264(d) => d.begin(cmd, begin_info),
        }
    }

    fn decode(
        &mut self,
        cmd: &mut ffi::nvk_cmd_buffer,
        frame_info: &ffi::VkVideoDecodeInfoKHR,
    ) -> Result {
        match self {
            Decoder::H264(d) => d.decode(cmd, frame_info),
        }
    }
}

struct SessionData {
    decoder: Decoder,
}

pub(crate) trait VideoDecoder {
    fn begin(
        &mut self,
        _cmd: &mut ffi::nvk_cmd_buffer,
        _begin_info: &ffi::VkVideoBeginCodingInfoKHR,
    ) {
    }

    fn decode(
        &mut self,
        cmd: &mut ffi::nvk_cmd_buffer,
        frame_info: &ffi::VkVideoDecodeInfoKHR,
    ) -> Result;
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_video_create_video_session(
    vid: &mut ffi::nvk_video_session,
) {
    vid.rust = Box::into_raw(Box::new(SessionData {
        decoder: Decoder::new(vid.vk.op),
    }))
    .cast();
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_video_destroy_video_session(
    vid: &mut ffi::nvk_video_session,
) {
    drop(unsafe { Box::from_raw(vid.rust.cast::<SessionData>()) });
}

/// Cast the opaque `nvk_video_session::rust` pointer to a mutable reference to
/// a `SessionData`.
///
/// # Safety:
///
/// The caller must ensure that the pointer is valid when accessing the
/// reference and that Rust's aliasing rules are followed.
///
fn to_session<'a>(cmd_buf: *mut ffi::nvk_cmd_buffer) -> &'a mut SessionData {
    unsafe {
        let video = (*cmd_buf).state.video;
        let rust_ptr = (*video.vid).rust.cast::<SessionData>();

        // SAFETY: Vulkan requires external synchronization for the command
        // buffer being recorded and for the video session bound to it
        // (vkCmdBeginVideoCodingKHR's videoSession parameter), so no other
        // thread can access this session concurrently. Each entry point drops
        // the returned reference before returning, so no two mutable
        // references ever coexist.
        &mut *rust_ptr
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_push_video_decode_state_init(
    _queue: &mut ffi::nvk_queue,
    p: &mut ffi::nv_push,
) -> ffi::VkResult {
    let mut push = nv_push_rs::Push::new();

    let set_object = cl906f::SetObject {
        nvclass: NVC5B0_VIDEO_DECODER.into(),
        engine: cl906f::SetObjectEngine::Sw,
    };
    push.push_mthd_bits(
        nv_push_rs::class_to_subc(NVC5B0_VIDEO_DECODER),
        cl906f::SetObject::ADDR,
        set_object.to_bits(),
    );
    nv_push_append(p, push);

    ffi::VK_SUCCESS
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_cmd_buffer_begin_video_decode(
    _cmd: &mut ffi::nvk_cmd_buffer,
    _begin_info: &ffi::VkCommandBufferBeginInfo,
) {
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_CmdBeginVideoCodingKHR(
    commandBuffer: ffi::VkCommandBuffer,
    pBeginInfo: &ffi::VkVideoBeginCodingInfoKHR,
) {
    // SAFETY: the command buffer is valid and externally synchronized for
    // the call, and the session and parameters handles of a valid begin info
    // name valid objects, or none for the parameters.
    let cmd = unsafe { &mut *ffi::nvk_cmd_buffer_from_handle(commandBuffer) };
    cmd.state.video = unsafe {
        ffi::nvk_video_state {
            vid: ffi::nvk_video_session_from_handle(pBeginInfo.videoSession),
            params: ffi::vk_video_session_parameters_from_handle(
                pBeginInfo.videoSessionParameters,
            ),
        }
    };

    let result = catch_panic(|| {
        let session = to_session(cmd);

        session.decoder.begin(cmd, pBeginInfo);
    });
    if result.is_none() {
        cmd.set_error(ffi::VK_ERROR_UNKNOWN);
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_CmdControlVideoCodingKHR(
    _commandBuffer: ffi::VkCommandBuffer,
    _pCodingControlInfo: &ffi::VkVideoCodingControlInfoKHR,
) {
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_CmdEndVideoCodingKHR(
    _commandBuffer: ffi::VkCommandBuffer,
    _pEndCodingInfo: &ffi::VkVideoEndCodingInfoKHR,
) {
}

#[unsafe(no_mangle)]
pub extern "C" fn nvk_CmdDecodeVideoKHR(
    commandBuffer: ffi::VkCommandBuffer,
    pDecodeInfo: &ffi::VkVideoDecodeInfoKHR,
) {
    // SAFETY: the command buffer is valid and externally synchronized for
    // the call.
    let cmd = unsafe { &mut *ffi::nvk_cmd_buffer_from_handle(commandBuffer) };

    let result = catch_panic(|| {
        let session = to_session(cmd);

        session.decoder.decode(cmd, pDecodeInfo)
    })
    .unwrap_or(Err(ffi::VK_ERROR_UNKNOWN));
    if let Err(error) = result {
        cmd.set_error(error);
    }
}
