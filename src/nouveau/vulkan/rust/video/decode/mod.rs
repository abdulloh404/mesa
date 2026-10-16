// Copyright © 2024 Collabora, Ltd
// SPDX-License-Identifier: MIT

use crate::ffi;
use crate::video::catch_panic;
use crate::video::cmd_buffer::nv_push_append;
use crate::video::cmd_buffer::CmdBufferExt;
use crate::video::session::bound_decoder;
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
    /// The decoder for a session with the codec operation `op`, or `None` if
    /// NVK does not support it.
    pub(crate) fn new(op: ffi::VkVideoCodecOperationFlagsKHR) -> Option<Self> {
        match op {
            ffi::VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR => {
                Some(Decoder::H264(h264::Decoder::default()))
            }
            _ => None,
        }
    }

    /// The sizes of the memory of session `vk`, in bind index order.
    pub(crate) fn mem_sizes(&self, vk: &ffi::vk_video_session) -> [u32; 3] {
        match self {
            Decoder::H264(_) => {
                let sizes = h264::MemSizes::for_session(vk);
                [sizes.coloc(), sizes.mbhist(), sizes.history()]
            }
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
        // SAFETY: the decoder is only reached from here for this call.
        let decoder = unsafe { bound_decoder(cmd) };

        decoder.begin(cmd, pBeginInfo);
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
        // SAFETY: the decoder is only reached from here for this call.
        let decoder = unsafe { bound_decoder(cmd) };

        decoder.decode(cmd, pDecodeInfo)
    })
    .unwrap_or(Err(ffi::VK_ERROR_UNKNOWN));
    if let Err(error) = result {
        cmd.set_error(error);
    }
}
