// Copyright © 2024 Collabora, Ltd and Red Hat, Inc.
// SPDX-License-Identifier: MIT

//! H264 decode implementation. Takes inspiration from the early C version
//! written by Dave Airlie.

#![forbid(unsafe_code)]

use rustc_hash::FxHashMap;
use rustc_hash::FxHashSet;

use nv_push_rs::*;
use nvidia_headers::classes::clc5b0::mthd as clc5b0;
use nvk_video_vk_rs::*;

use crate::ffi;
use crate::ffi::StdVideoDecodeH264PictureInfo;
use crate::ffi::VkVideoBeginCodingInfoKHR;
use crate::ffi::_nvdec_h264_pic_s;
use crate::ffi::nvk_cmd_buffer;
use crate::video::align_u32;
use crate::video::buffer_address;
use crate::video::cmd_buffer::CmdBufferExt;
use crate::video::decode::VideoDecoder;
use crate::video::picture::Picture;
use crate::video::picture::PictureKey;
use crate::video::session::h264_parameters;
use crate::video::session::session_mems;
use crate::Result;

/// The type of picture being decoded.
#[derive(Debug, Default, Clone, Copy)]
enum PictureType {
    /// Top field has been decoded.
    Top,
    /// Bottom field has been decoded.
    Bottom,
    /// A frame, i.e.: either progressive content or both fields have
    /// been decoded.
    #[default]
    Frame,
}

/// The DPB entry state the engine takes for each picture type.
impl From<PictureType> for u32 {
    fn from(ty: PictureType) -> u32 {
        match ty {
            PictureType::Top => 1,
            PictureType::Bottom => 2,
            PictureType::Frame => 3,
        }
    }
}

#[derive(Debug, Default)]
struct FrameData {
    /// The `pic_idx` value associated with this frame.
    pic_idx: Option<u32>,
    /// The `dpb_idx` value associated with this frame.
    dpb_idx: Option<u32>,
    /// Is this the first field or a complementary field for a given picture?
    first_field_or_complementary: bool,
    /// The type of picture being decoded. This keeps track of what we have seen
    /// so far.
    picture_ty: PictureType,
}

/// The sizes of the session's coloc, mbhist and history buffers, in bytes.
///
/// coloc and mbhist are multiples of 256 bytes, and history of 512 bytes.
#[derive(Debug, Clone, Copy)]
pub(crate) struct MemSizes {
    coloc: u32,
    mbhist: u32,
    history: u32,
}

impl MemSizes {
    /// The worst case for session `vk`: pictures of its largest coded
    /// extent, with every reference picture in the DPB.
    pub(crate) fn for_session(vk: &ffi::vk_video_session) -> Self {
        Self::new(
            vk.max_coded.width / 16,
            vk.max_coded.height / 16,
            vk.max_active_ref_pics + 1,
        )
    }

    /// The sizes for pictures of `width_in_mbs` by `height_in_map_units`,
    /// with `refs_plus_current` pictures in the DPB, counting the one being
    /// decoded.
    fn new(
        width_in_mbs: u32,
        height_in_map_units: u32,
        refs_plus_current: u32,
    ) -> Self {
        let coloc = align_u32(
            align_u32(height_in_map_units, 2) * width_in_mbs * 64 - 63,
            0x100,
        ) * refs_plus_current;

        Self {
            coloc,
            mbhist: align_u32(width_in_mbs * 104, 0x100),
            history: align_u32(width_in_mbs * 0x300, 0x200),
        }
    }

    pub(crate) fn coloc(&self) -> u32 {
        self.coloc
    }

    pub(crate) fn mbhist(&self) -> u32 {
        self.mbhist
    }

    pub(crate) fn history(&self) -> u32 {
        self.history
    }
}

static EOS_ARRAY: [u8; 16] = [
    0x0, 0x0, 0x1, 0xb, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0xb, 0x0, 0x0, 0x0,
    0x0,
];

/// The two's complement bit pattern of `v`, for hardware fields that are
/// unsigned but hold signed values.
#[expect(clippy::as_conversions)]
fn i32_to_bits(v: i32) -> u32 {
    v as u32
}

/// The H.264 decoder state of a session.
#[derive(Default, Debug)]
pub(crate) struct Decoder {
    /// Data associated with each DPB picture (image view + array layer).
    slots: FxHashMap<PictureKey, FrameData>,
    /// A counter for the frame number. Note that the hardware wants a u32.
    frame_num: u32,
    /// The free picture slots, as a bitmask (bit `i` set means slot `i` is
    /// free).
    free_pic_slots: u32,
    /// The free DPB slots, as a bitmask (bit `i` set means slot `i` is free).
    free_dpb_slots: u32,
}

impl Decoder {
    fn remove_invalid_slots(&mut self, begin_info: &VkVideoBeginCodingInfoKHR) {
        // Mark the pictures the application still plans to use, then sweep
        // away everything else, rather than scanning the planned slots once
        // per tracked picture.
        let slots = begin_info.reference_slots();
        let mut keep = FxHashSet::with_capacity_and_hasher(
            slots.len(),
            Default::default(),
        );

        for slot in slots {
            // A NULL pPictureResource with a non-negative slotIndex
            // deactivates the DPB slot, so its picture is not kept.
            if let (true, Some(res)) =
                (slot.slotIndex >= 0, slot.picture_resource())
            {
                keep.insert(Picture::new(res).key());
            }
        }

        self.slots.retain(|key, _| keep.contains(key));

        // i.e.: everything is free. Picture slots are 0..=16, DPB slots 0..16.
        self.free_pic_slots = 0x1ffff;
        self.free_dpb_slots = 0xffff;
        for frame_slot in self.slots.values() {
            if let Some(pic_idx) = frame_slot.pic_idx {
                self.free_pic_slots &= !(1 << pic_idx);
            }
            if let Some(dpb_idx) = frame_slot.dpb_idx {
                self.free_dpb_slots &= !(1 << dpb_idx);
            }
        }
    }

    /// Forcibly find a frame. If the frame has not been submitted, it's an
    /// application error.
    fn find_submitted_frame<'a>(
        slots: &'a mut FxHashMap<PictureKey, FrameData>,
        key: PictureKey,
    ) -> &'a mut FrameData {
        slots.get_mut(&key).expect(
            "Frame data not found. Either this picture was not submitted or invalidated.",
        )
    }

    /// Get the `pic_idx` value associated with the given DPB picture. If this is
    /// the first time we are seeing this picture, then allocate a new `pic_idx`
    /// value.
    ///
    /// `pic_idx` selects the picture's colocated-MV buffer, which the firmware
    /// reads for temporal prediction, so it must not be reused while the
    /// picture is still referenced. The application's DPB slot index already
    /// has that lifetime, so prefer it when that index is free. Pictures
    /// without a DPB slot, and pictures whose slot index is already held by
    /// another live picture (interlaced field decoding hits this), fall back
    /// to the lowest free index.
    fn get_pic_idx(&mut self, key: PictureKey, slot_index: i32) -> u32 {
        if let Some(frame_data) = self.slots.get(&key) {
            if let Some(pic_idx) = frame_data.pic_idx {
                return pic_idx;
            }
        }

        // Prefer the stable application DPB slot as the colMv slot. Fall back to
        // a free slot only for pictures with no DPB slot (slot_index < 0).
        let pic_idx = if slot_index >= 0
            && self.free_pic_slots & (1 << slot_index) != 0
        {
            slot_index.try_into().unwrap()
        } else {
            assert!(self.free_pic_slots != 0, "Bad DPB management");
            self.free_pic_slots.trailing_zeros()
        };

        self.free_pic_slots &= !(1 << pic_idx);

        let frame_data = FrameData {
            pic_idx: Some(pic_idx),
            ..Default::default()
        };

        self.slots.insert(key, frame_data);

        pic_idx
    }

    /// Get the `dpb_idx` value associated with the given DPB picture or assign
    /// one if needed. This picture *must* have been submitted already.
    fn get_dpb_idx(&mut self, key: PictureKey) -> u32 {
        let frame_data = Self::find_submitted_frame(&mut self.slots, key);

        if let Some(dpb_idx) = frame_data.dpb_idx {
            return dpb_idx;
        } else {
            assert!(self.free_dpb_slots != 0, "Bad DPB management");
            let dpb_idx = self.free_dpb_slots.trailing_zeros();

            self.free_dpb_slots &= !(1 << dpb_idx);

            frame_data.dpb_idx = Some(dpb_idx);

            dpb_idx
        }
    }

    fn is_field(&mut self, key: PictureKey) -> bool {
        Self::find_submitted_frame(&mut self.slots, key)
            .first_field_or_complementary
    }

    fn set_field(&mut self, key: PictureKey, is_field: bool) {
        Self::find_submitted_frame(&mut self.slots, key)
            .first_field_or_complementary = is_field;
    }

    fn get_picture_type(&mut self, key: PictureKey) -> PictureType {
        Self::find_submitted_frame(&mut self.slots, key).picture_ty
    }

    fn set_picture_type(&mut self, key: PictureKey, picture_ty: PictureType) {
        Self::find_submitted_frame(&mut self.slots, key).picture_ty =
            picture_ty;
    }

    fn set_reference_frames(
        &mut self,
        nvh264: &mut ffi::nvdec_h264_pic_s,
        frame_info: &ffi::VkVideoDecodeInfoKHR,
        (luma_base, chroma_base): (&mut [u32; 17], &mut [u32; 17]),
    ) {
        for vk_ref_slot in frame_info.reference_slots() {
            let pic = Picture::new(vk_ref_slot.picture_resource().unwrap());
            let key = pic.key();

            let dpb_slot = vk_ref_slot
                .chain()
                .find::<ffi::VkVideoDecodeH264DpbSlotInfoKHR>()
                .unwrap();

            let vk_ref_info = dpb_slot.std_reference_info();

            let pic_idx = self.get_pic_idx(key, vk_ref_slot.slotIndex);
            let dpb_idx = self.get_dpb_idx(key);

            let is_field = self.is_field(key);
            let picture_ty = self.get_picture_type(key);

            let marking =
                if vk_ref_info.flags.used_for_long_term_reference() != 0 {
                    2
                } else {
                    1
                };

            let top_field_marking = match picture_ty {
                PictureType::Top | PictureType::Frame => marking,
                _ => 0,
            };

            let bottom_field_marking = match picture_ty {
                PictureType::Bottom | PictureType::Frame => marking,
                _ => 0,
            };

            let dpb_entry = &mut nvh264.dpb[usize::try_from(dpb_idx).unwrap()];

            dpb_entry.set_index(pic_idx);
            dpb_entry.set_col_idx(pic_idx);
            dpb_entry.set_is_field(is_field.into());
            dpb_entry.set_state(picture_ty.into());
            dpb_entry.set_top_field_marking(top_field_marking);
            dpb_entry.set_bottom_field_marking(bottom_field_marking);

            dpb_entry.FieldOrderCnt[0] =
                if vk_ref_info.PicOrderCnt[0] != i32::MAX {
                    i32_to_bits(vk_ref_info.PicOrderCnt[0])
                } else {
                    i32_to_bits(vk_ref_info.PicOrderCnt[1])
                };

            dpb_entry.FieldOrderCnt[1] =
                if vk_ref_info.PicOrderCnt[1] != i32::MAX {
                    i32_to_bits(vk_ref_info.PicOrderCnt[1])
                } else {
                    i32_to_bits(vk_ref_info.PicOrderCnt[0])
                };

            dpb_entry.FrameIdx = vk_ref_info.FrameNum.try_into().unwrap();

            dpb_entry.set_is_long_term(
                vk_ref_info.flags.used_for_long_term_reference(),
            );

            dpb_entry.set_not_existing(vk_ref_info.flags.is_non_existing());

            let idx = usize::try_from(pic_idx).unwrap();
            luma_base[idx] = pic.plane_base::<0>().hi8();
            chroma_base[idx] = pic.plane_base::<1>().hi8();
        }
    }

    fn set_current_picture_slot(
        &mut self,
        key: PictureKey,
        slot_index: i32,
        std_pic_info: &StdVideoDecodeH264PictureInfo,
        interlaced: bool,
    ) -> u32 {
        if !interlaced {
            assert!(
                !self.slots.contains_key(&key),
                "This slot is in use, the application should have invalidated it"
            );
        }

        let pic_idx = self.get_pic_idx(key, slot_index);

        let is_field_pic = std_pic_info.flags.field_pic_flag() != 0;
        let is_complementary_field_pair =
            std_pic_info.flags.complementary_field_pair() != 0;
        let is_bottom_field = std_pic_info.flags.bottom_field_flag() != 0;

        self.set_field(key, is_field_pic || is_complementary_field_pair);

        if is_field_pic {
            if is_complementary_field_pair {
                self.set_picture_type(key, PictureType::Frame);
            } else if is_bottom_field {
                self.set_picture_type(key, PictureType::Bottom);
            } else {
                self.set_picture_type(key, PictureType::Top);
            }
        } else {
            self.set_picture_type(key, PictureType::Frame);
        }

        pic_idx
    }
}

impl VideoDecoder for Decoder {
    fn begin(
        &mut self,
        _cmd: &mut nvk_cmd_buffer,
        begin_info: &ffi::VkVideoBeginCodingInfoKHR,
    ) {
        self.remove_invalid_slots(&begin_info);
    }

    fn decode(
        &mut self,
        cmd: &mut nvk_cmd_buffer,
        frame_info: &ffi::VkVideoDecodeInfoKHR,
    ) -> Result {
        let h264_pic_info = frame_info
            .chain()
            .find::<ffi::VkVideoDecodeH264PictureInfoKHR>()
            .unwrap();

        let std_pic_info = h264_pic_info.std_picture_info();

        let (sps, pps) = h264_parameters(cmd, frame_info, h264_pic_info);

        // I do not know why the size of the coloc buffer is not passed to the hardware.
        let mem_sizes = MemSizes::new(
            sps.pic_width_in_mbs_minus1 + 1,
            sps.pic_height_in_map_units_minus1 + 1,
            u32::from(sps.max_num_ref_frames) + 1,
        );

        let dst_pic = Picture::new(&frame_info.dstPictureResource);

        let mut nvh264 = _nvdec_h264_pic_s::default();

        nvh264.explicitEOSPresentFlag = 1;
        nvh264.eos = EOS_ARRAY;
        // Decode watchdog: gptimer_on is set in the control params, but the
        // firmware needs a non-zero timeout or the timer never fires and a
        // wedged decode hangs the engine forever. Matches the blob.
        nvh264.gptimer_timeout_value = 81000000;

        nvh264.slice_count = h264_pic_info.sliceCount.into();
        nvh264.stream_len = u32::try_from(frame_info.srcBufferRange).unwrap()
            + u32::try_from(std::mem::size_of_val(&EOS_ARRAY)).unwrap();

        nvh264.mbhist_buffer_size = mem_sizes.mbhist();
        nvh264.log2_max_pic_order_cnt_lsb_minus4 =
            sps.log2_max_pic_order_cnt_lsb_minus4.into();
        nvh264.delta_pic_order_always_zero_flag = sps
            .flags
            .delta_pic_order_always_zero_flag()
            .try_into()
            .unwrap();
        nvh264.frame_mbs_only_flag =
            sps.flags.frame_mbs_only_flag().try_into().unwrap();
        nvh264.PicWidthInMbs =
            (sps.pic_width_in_mbs_minus1 + 1).try_into().unwrap();

        nvh264.FrameHeightInMbs =
            (sps.pic_height_in_map_units_minus1 + 1).try_into().unwrap();
        if nvh264.frame_mbs_only_flag == 0 {
            nvh264.FrameHeightInMbs *= 2;
        }

        nvh264.set_tileFormat(1);

        nvh264.set_gob_height((dst_pic.y_log2() - 1).into());

        nvh264.entropy_coding_mode_flag =
            pps.flags.entropy_coding_mode_flag().try_into().unwrap();
        nvh264.pic_order_present_flag = pps
            .flags
            .bottom_field_pic_order_in_frame_present_flag()
            .try_into()
            .unwrap();
        nvh264.num_ref_idx_l0_active_minus1 =
            pps.num_ref_idx_l0_default_active_minus1.into();
        nvh264.num_ref_idx_l1_active_minus1 =
            pps.num_ref_idx_l1_default_active_minus1.into();
        nvh264.deblocking_filter_control_present_flag = pps
            .flags
            .deblocking_filter_control_present_flag()
            .try_into()
            .unwrap();
        nvh264.redundant_pic_cnt_present_flag = pps
            .flags
            .redundant_pic_cnt_present_flag()
            .try_into()
            .unwrap();
        nvh264.transform_8x8_mode_flag =
            pps.flags.transform_8x8_mode_flag().try_into().unwrap();
        nvh264.pitch_luma = dst_pic.pitch::<0>();
        nvh264.pitch_chroma = dst_pic.pitch::<1>();
        nvh264.luma_bot_offset =
            u32::try_from(nvh264.PicWidthInMbs).unwrap() * 16;
        assert!(nvh264.pitch_chroma % 2 == 0);
        nvh264.chroma_bot_offset = nvh264.pitch_chroma / 2;

        assert!(mem_sizes.history() & 0xff == 0);
        nvh264.HistBufferSize = mem_sizes.history() >> 8;

        let is_field = std_pic_info.flags.field_pic_flag() != 0;
        let mbaff_frame_flag = sps.flags.mb_adaptive_frame_field_flag() != 0;
        let mbaff_frame_flag = mbaff_frame_flag && !is_field;
        nvh264.set_MbaffFrameFlag(mbaff_frame_flag.into());

        nvh264.set_direct_8x8_inference_flag(
            sps.flags.direct_8x8_inference_flag(),
        );
        nvh264.set_weighted_pred_flag(pps.flags.weighted_pred_flag());
        nvh264.set_constrained_intra_pred_flag(
            pps.flags.constrained_intra_pred_flag(),
        );
        nvh264.set_ref_pic_flag(std_pic_info.flags.is_reference());
        nvh264.set_field_pic_flag(std_pic_info.flags.field_pic_flag());
        nvh264.set_bottom_field_flag(std_pic_info.flags.bottom_field_flag());
        nvh264.set_second_field(std_pic_info.flags.complementary_field_pair());
        nvh264.set_log2_max_frame_num_minus4(
            sps.log2_max_frame_num_minus4.into(),
        );
        nvh264.set_chroma_format_idc(sps.chroma_format_idc);
        nvh264.set_pic_order_cnt_type(sps.pic_order_cnt_type);
        nvh264.set_pic_init_qp_minus26(pps.pic_init_qp_minus26.into());
        nvh264.set_chroma_qp_index_offset(pps.chroma_qp_index_offset.into());
        nvh264.set_second_chroma_qp_index_offset(
            pps.second_chroma_qp_index_offset.into(),
        );

        nvh264.set_weighted_bipred_idc(pps.weighted_bipred_idc);
        nvh264.set_frame_num(std_pic_info.frame_num.into());

        nvh264.CurrFieldOrderCnt[0] = if std_pic_info.PicOrderCnt[0] != i32::MAX
        {
            std_pic_info.PicOrderCnt[0]
        } else {
            std_pic_info.PicOrderCnt[1]
        };

        nvh264.CurrFieldOrderCnt[1] = if std_pic_info.PicOrderCnt[1] != i32::MAX
        {
            std_pic_info.PicOrderCnt[1]
        } else {
            std_pic_info.PicOrderCnt[0]
        };

        nvh264.WeightScale = [[[0x10; 4]; 4]; 6];
        nvh264.WeightScale8x8 = [[[0x10; 8]; 8]; 2];

        // NVDEC wants sliceCount+1 entries: the byte offset of each slice plus a
        // final entry marking the end of the last slice. Vulkan's pSliceOffsets
        // only has sliceCount entries (the slice starts), so reading index
        // [sliceCount] is out of bounds.
        let src_offsets = h264_pic_info.slice_offsets();
        let mut slice_offsets = [0; 256];
        slice_offsets[..src_offsets.len()].copy_from_slice(src_offsets);
        slice_offsets[src_offsets.len()] =
            u32::try_from(frame_info.srcBufferRange).unwrap();

        let mut luma_base = [0; 17];
        let mut chroma_base = [0; 17];

        self.set_reference_frames(
            &mut nvh264,
            &frame_info,
            (&mut luma_base, &mut chroma_base),
        );

        let dst_key = dst_pic.key();
        let setup_slot_index = frame_info
            .setup_reference_slot()
            .map_or(-1, |slot| slot.slotIndex);
        let cur_pic_idx = self.set_current_picture_slot(
            dst_key,
            setup_slot_index,
            std_pic_info,
            nvh264.frame_mbs_only_flag == 0,
        );
        nvh264.set_CurrPicIdx(cur_pic_idx);
        nvh264.set_CurrColIdx(cur_pic_idx);

        nvh264.set_lossless_ipred8x8_filter_enable(0);
        nvh264.set_qpprime_y_zero_transform_bypass_flag(
            sps.flags.qpprime_y_zero_transform_bypass_flag(),
        );

        let cur = usize::try_from(cur_pic_idx).unwrap();
        luma_base[cur] = dst_pic.plane_base::<0>().hi8();
        chroma_base[cur] = dst_pic.plane_base::<1>().hi8();

        let mems = session_mems(cmd);
        let src_address =
            buffer_address(frame_info.srcBuffer, frame_info.srcBufferOffset);

        let pic_gpu_address = cmd.upload_val(&nvh264)?;
        let slice_offsets_address = cmd.upload_val(&slice_offsets)?;
        // Just upload this to the GPU for now, we will hook it up later.
        let mbstatus_address = cmd.upload_uninit(4096)?;

        let mut push = Push::new();

        push.push_mthd(clc5b0::SetApplicationId {
            id: clc5b0::SetApplicationIdId::H264,
        });

        push.push_mthd(clc5b0::SetControlParams {
            codec_type: clc5b0::SetControlParamsCodecType::H264,
            gptimer_on: 1,
            err_conceal_on: 1,
            mbtimer_on: 1,
            error_frm_idx: self.frame_num % u32::from(sps.max_num_ref_frames),
            ret_error: 0,
            ec_intra_frame_using_pslc: 0,
            all_intra_frame: 0,
            reserved: Default::default(),
        });

        push.push_mthd(clc5b0::SetDrvPicSetupOffset {
            offset: pic_gpu_address.hi8(),
        });

        push.push_mthd(clc5b0::SetInBufBaseOffset {
            offset: src_address.hi8(),
        });

        push.push_mthd(clc5b0::SetPictureIndex {
            index: self.frame_num,
        });

        push.push_mthd(clc5b0::SetSliceOffsetsBufOffset {
            offset: slice_offsets_address.hi8(),
        });

        push.push_mthd(clc5b0::SetColocDataOffset {
            offset: mems[0].hi8(),
        });

        push.push_mthd(clc5b0::SetHistoryOffset {
            offset: mems[2].hi8(),
        });

        push.push_mthd(clc5b0::SetNvdecStatusOffset {
            offset: mbstatus_address.hi8(),
        });

        for (i, &offset) in luma_base.iter().enumerate() {
            push.push_array_mthd(i, clc5b0::SetPictureLumaOffset { offset });
        }

        for (i, &offset) in chroma_base.iter().enumerate() {
            push.push_array_mthd(i, clc5b0::SetPictureChromaOffset { offset });
        }

        push.push_mthd(clc5b0::H264SetMbhistBufOffset {
            offset: mems[1].hi8(),
        });

        push.push_mthd(clc5b0::Execute {
            notify: clc5b0::ExecuteNotify::Disable,
            notify_on: clc5b0::ExecuteNotifyOn::End,
            awaken: clc5b0::ExecuteAwaken::Disable,
        });

        cmd.push(push);
        self.frame_num = self.frame_num.wrapping_add(1);

        Ok(())
    }
}
