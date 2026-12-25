/*
 * Copyright © 2026 Igalia S.L.
 * SPDX-License-Identifier: MIT
 */

#include <gtest/gtest.h>

#include <vector>

#include "hw/state_3d.xml.h"
#include "hw/state_blt.xml.h"

#include "etna_blt.h"
#include "etna_rs.h"

class BlitTest : public ::testing::Test {
protected:
   BlitTest()
   {
      cs.buffer = words;
      cs.offset = 0;
      cs.size = ARRAY_SIZE(words);

      emitter.cs = &cs;
      emitter.emit_addr = emit_addr;
      emitter.data = this;
   }

   static void emit_addr(void *data, const struct etna_blit_addr *addr)
   {
      BlitTest *test = static_cast<BlitTest *>(data);

      test->addrs.push_back(*addr);
      etna_cs_emit(&test->cs, addr->offset);
   }

   /* The value of the last write to a state, the state must be written */
   uint32_t state(uint32_t address) const
   {
      bool found = false;
      uint32_t value = 0;

      for (uint32_t i = 0; i < cs.offset;) {
         const uint32_t header = words[i++];
         const uint32_t count = (header & VIV_FE_LOAD_STATE_HEADER_COUNT__MASK) >>
                                VIV_FE_LOAD_STATE_HEADER_COUNT__SHIFT;
         const uint32_t base = (header & VIV_FE_LOAD_STATE_HEADER_OFFSET__MASK) >>
                               VIV_FE_LOAD_STATE_HEADER_OFFSET__SHIFT;

         EXPECT_EQ(header & VIV_FE_LOAD_STATE_HEADER_OP__MASK,
                   VIV_FE_LOAD_STATE_HEADER_OP_LOAD_STATE);

         for (uint32_t n = 0; n < count; n++) {
            if ((base + n) << 2 == address) {
               found = true;
               value = words[i + n];
            }
         }

         i += count | 1;
      }

      EXPECT_TRUE(found) << "state 0x" << std::hex << address;
      return value;
   }

   void emit_rs(unsigned pixel_pipes, const struct etna_rs_op *op)
   {
      struct etna_rs_state rs;

      info.gpu.pixel_pipes = pixel_pipes;
      etna_rs_compile(&info, &rs, op);
      etna_rs_emit(&info, &emitter, &rs);
   }

   struct etna_core_info info = {};
   uint32_t words[256];
   struct etna_cs cs;
   struct etna_blit_emitter emitter;
   std::vector<struct etna_blit_addr> addrs;
   int bo[4];
};

static struct etna_blit_addr
blit_addr(void *bo, uint32_t offset, uint32_t access)
{
   struct etna_blit_addr addr = {};

   addr.bo = bo;
   addr.offset = offset;
   addr.access = access;

   return addr;
}

static struct etna_blt_surf
blt_surf(void *bo, uint32_t offset, uint32_t access)
{
   struct etna_blt_surf surf = {};

   surf.addr = blit_addr(bo, offset, access);
   surf.format = BLT_FORMAT_A8R8G8B8;
   surf.stride = 256;
   surf.tiling = EIL_TILING_SUPER_TILED;
   surf.bpp = 4;
   surf.ts_compress_fmt = -1;

   return surf;
}

static void
blt_surf_add_ts(struct etna_blt_surf *surf, void *bo, uint32_t offset)
{
   surf->use_ts = 1;
   surf->ts_addr = blit_addr(bo, offset, surf->addr.access);
}

TEST_F(BlitTest, blt_clear)
{
   struct etna_blt_clear_op op = {};

   op.dest = blt_surf(&bo[0], 0x100, ETNA_BLIT_ACCESS_WRITE);
   blt_surf_add_ts(&op.dest, &bo[1], 0x200);
   op.clear_value[0] = 0x11223344;
   op.clear_bits[0] = 0xffffffff;
   op.rect_x = 4;
   op.rect_y = 8;
   op.rect_w = 16;
   op.rect_h = 32;

   etna_blt_emit_clear(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_BLT_CLEAR_WORDS);
   EXPECT_EQ(state(VIVS_BLT_COMMAND), (uint32_t)VIVS_BLT_COMMAND_COMMAND_CLEAR_IMAGE);
   EXPECT_EQ(state(VIVS_BLT_ENABLE), 0u);
   EXPECT_EQ(state(VIVS_BLT_DEST_ADDR), 0x100u);
   EXPECT_EQ(state(VIVS_BLT_SRC_ADDR), 0x100u);
   EXPECT_EQ(state(VIVS_BLT_DEST_TS), 0x200u);
   EXPECT_EQ(state(VIVS_BLT_CLEAR_COLOR0), 0x11223344u);
   EXPECT_EQ(state(VIVS_BLT_DEST_POS),
             VIVS_BLT_DEST_POS_X(4) | VIVS_BLT_DEST_POS_Y(8));
   EXPECT_EQ(state(VIVS_BLT_IMAGE_SIZE),
             VIVS_BLT_IMAGE_SIZE_WIDTH(16) | VIVS_BLT_IMAGE_SIZE_HEIGHT(32));

   ASSERT_EQ(addrs.size(), 4u);
   for (const struct etna_blit_addr &addr : addrs)
      EXPECT_EQ(addr.access, (uint32_t)ETNA_BLIT_ACCESS_WRITE);
}

TEST_F(BlitTest, blt_copy)
{
   struct etna_blt_copy_op op = {};

   op.src = blt_surf(&bo[0], 0x100, ETNA_BLIT_ACCESS_READ);
   blt_surf_add_ts(&op.src, &bo[1], 0x200);
   op.dest = blt_surf(&bo[2], 0x300, ETNA_BLIT_ACCESS_WRITE);
   op.dest.tiling = EIL_TILING_LINEAR;
   op.rect_w = 16;
   op.rect_h = 32;

   etna_blt_emit_copy(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_BLT_COPY_WORDS);
   EXPECT_EQ(state(VIVS_BLT_COMMAND), (uint32_t)VIVS_BLT_COMMAND_COMMAND_COPY_IMAGE);
   EXPECT_EQ(state(VIVS_BLT_SRC_ADDR), 0x100u);
   EXPECT_EQ(state(VIVS_BLT_SRC_TS), 0x200u);
   EXPECT_EQ(state(VIVS_BLT_DEST_ADDR), 0x300u);
   EXPECT_TRUE(state(VIVS_BLT_SRC_CONFIG) & BLT_SRC_IMAGE_CONFIG_FROM_SUPER_TILED);
   EXPECT_FALSE(state(VIVS_BLT_DEST_CONFIG) & BLT_DEST_IMAGE_CONFIG_TO_SUPER_TILED);

   ASSERT_EQ(addrs.size(), 3u);
   EXPECT_EQ(addrs[0].bo, &bo[1]);
   EXPECT_EQ(addrs[0].access, (uint32_t)ETNA_BLIT_ACCESS_READ);
   EXPECT_EQ(addrs[1].bo, &bo[0]);
   EXPECT_EQ(addrs[1].access, (uint32_t)ETNA_BLIT_ACCESS_READ);
   EXPECT_EQ(addrs[2].bo, &bo[2]);
   EXPECT_EQ(addrs[2].access, (uint32_t)ETNA_BLIT_ACCESS_WRITE);
}

TEST_F(BlitTest, blt_copy_position_range)
{
   struct etna_blt_copy_op op = {};

   op.src = blt_surf(&bo[0], 0x100, ETNA_BLIT_ACCESS_READ);
   op.dest = blt_surf(&bo[2], 0x300, ETNA_BLIT_ACCESS_WRITE);
   op.dest_y = ETNA_BLIT_MAX_COORD + 1;
   op.rect_w = 16;
   op.rect_h = 32;

   EXPECT_DEBUG_DEATH(etna_blt_emit_copy(&emitter, &op), "dest_y");

   op.dest_y = 0;
   op.rect_h = ETNA_BLIT_MAX_COORD + 1;
   EXPECT_DEBUG_DEATH(etna_blt_emit_copy(&emitter, &op), "rect_h");

   op.dest_x = ETNA_BLIT_MAX_COORD - 8;
   op.rect_h = 32;
   EXPECT_DEBUG_DEATH(etna_blt_emit_copy(&emitter, &op), "dest_x");
}

TEST_F(BlitTest, blt_inplace)
{
   struct etna_blt_inplace_op op = {};

   op.addr = blit_addr(&bo[0], 0x100,
                       ETNA_BLIT_ACCESS_READ | ETNA_BLIT_ACCESS_WRITE);
   op.ts_addr = blit_addr(&bo[1], 0x200, ETNA_BLIT_ACCESS_READ);
   op.num_tiles = 77;
   op.bpp = 4;

   etna_blt_emit_inplace(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_BLT_INPLACE_WORDS);
   EXPECT_EQ(state(VIVS_BLT_DEST_ADDR), 0x100u);
   EXPECT_EQ(state(VIVS_BLT_DEST_TS), 0x200u);
   EXPECT_EQ(addrs.size(), 2u);
}

TEST_F(BlitTest, blt_genmipmap)
{
   struct etna_blt_genmipmap_op op = {};

   op.src = blt_surf(&bo[0], 0x100, ETNA_BLIT_ACCESS_READ);
   blt_surf_add_ts(&op.src, &bo[1], 0x200);
   op.width = 4096;
   op.height = 4096;
   op.num_levels = EIL_MAX_MIP_LEVELS - 1;
   for (unsigned i = 0; i < op.num_levels; i++) {
      op.level[i] = blit_addr(&bo[0], 0x1000 * (i + 1),
                              ETNA_BLIT_ACCESS_WRITE);
      op.stride[i] = 64;
   }

   etna_blt_emit_genmipmap(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_BLT_GENMIPMAP_WORDS);
   EXPECT_EQ(state(VIVS_BLT_COMMAND), (uint32_t)VIVS_BLT_COMMAND_COMMAND_GEN_MIPMAPS);
   EXPECT_EQ(state(VIVS_BLT_MIP_ADDR(0)), 0x1000u);
   EXPECT_EQ(state(VIVS_BLT_MIP_ADDR(op.num_levels - 1)), 0x1000u * op.num_levels);
   EXPECT_EQ(addrs.size(), 2u + op.num_levels);
}

static struct etna_rs_op
rs_copy_op(void *src, void *dst)
{
   struct etna_rs_op op = {};

   op.source_format = RS_FORMAT_A8R8G8B8;
   op.source_tiling = EIL_TILING_SUPER_TILED;
   op.source = src;
   op.source_offset = 0x100;
   op.source_stride = 256;
   op.source_padded_width = 64;
   op.source_padded_height = 64;
   op.dest_format = RS_FORMAT_A8R8G8B8;
   op.dest_tiling = EIL_TILING_LINEAR;
   op.dest = dst;
   op.dest_offset = 0x300;
   op.dest_stride = 256;
   op.dest_padded_height = 64;
   op.dither[0] = 0xffffffff;
   op.dither[1] = 0xffffffff;
   op.clear_mode = VIVS_RS_CLEAR_CONTROL_MODE_DISABLED;
   op.width = 64;
   op.height = 64;
   op.tile_count = 16;

   return op;
}

TEST_F(BlitTest, rs_copy_single_pipe)
{
   const struct etna_rs_op op = rs_copy_op(&bo[0], &bo[1]);

   emit_rs(1, &op);

   EXPECT_EQ(cs.offset, 22u);
   EXPECT_EQ(state(VIVS_RS_KICKER), 0xbeebbeebu);
   EXPECT_EQ(state(VIVS_RS_SOURCE_ADDR), 0x100u);
   EXPECT_EQ(state(VIVS_RS_DEST_ADDR), 0x300u);
   EXPECT_EQ(state(VIVS_RS_SOURCE_STRIDE),
             (256u << 2) | VIVS_RS_SOURCE_STRIDE_TILING);
   EXPECT_EQ(state(VIVS_RS_DEST_STRIDE), 256u);
   EXPECT_EQ(state(VIVS_RS_WINDOW_SIZE),
             VIVS_RS_WINDOW_SIZE_WIDTH(64) | VIVS_RS_WINDOW_SIZE_HEIGHT(64));

   ASSERT_EQ(addrs.size(), 2u);
   EXPECT_EQ(addrs[0].access, (uint32_t)ETNA_BLIT_ACCESS_READ);
   EXPECT_EQ(addrs[1].access, (uint32_t)ETNA_BLIT_ACCESS_WRITE);
}

TEST_F(BlitTest, rs_copy_multi_tiled)
{
   struct etna_rs_op op = rs_copy_op(&bo[0], &bo[1]);
   op.source_tiling = EIL_TILING_MULTI_SUPER_TILED;
   op.dest_tiling = EIL_TILING_MULTI_SUPER_TILED;
   op.downsample_one_sample = 1;

   emit_rs(2, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_RS_EMIT_WORDS);
   EXPECT_EQ(state(VIVS_RS_PIPE_SOURCE_ADDR(0)), 0x100u);
   EXPECT_EQ(state(VIVS_RS_PIPE_SOURCE_ADDR(1)), 0x100u + 256 * 64 / 2);
   EXPECT_EQ(state(VIVS_RS_PIPE_DEST_ADDR(1)), 0x300u + 256 * 64 / 2);
   EXPECT_EQ(state(VIVS_RS_WINDOW_SIZE),
             VIVS_RS_WINDOW_SIZE_WIDTH(64) | VIVS_RS_WINDOW_SIZE_HEIGHT(32));
   EXPECT_EQ(state(VIVS_RS_PIPE_OFFSET(1)),
             VIVS_RS_PIPE_OFFSET_X(0) | VIVS_RS_PIPE_OFFSET_Y(32));
   EXPECT_EQ(state(VIVS_RS_SINGLE_BUFFER), 0u);
   EXPECT_EQ(addrs.size(), 4u);
}

TEST_F(BlitTest, rs_inplace)
{
   etna_core_enable_feature(&info, ETNA_FEATURE_SINGLE_BUFFER);

   struct etna_rs_op op = rs_copy_op(&bo[0], &bo[0]);
   op.dest_tiling = op.source_tiling;
   op.dest_offset = op.source_offset;
   op.source_ts_valid = 1;

   emit_rs(2, &op);

   EXPECT_EQ(cs.offset, 6u);
   EXPECT_EQ(state(VIVS_RS_KICKER_INPLACE), 16u);
   EXPECT_EQ(addrs.size(), 0u);
}

static struct etna_yuv_tile_op
yuv_tile_op(int *bo)
{
   struct etna_yuv_tile_op op = {};

   for (unsigned i = 0; i < 3; i++) {
      op.planes[i].addr = blit_addr(&bo[i], 0x100 * (i + 1),
                                    ETNA_BLIT_ACCESS_READ);
      op.planes[i].stride = 64;
   }
   op.dst.addr = blit_addr(&bo[3], 0x400, ETNA_BLIT_ACCESS_WRITE);
   op.dst.stride = 128;
   op.width = 64;
   op.height = 32;
   op.format = 1;

   return op;
}

TEST_F(BlitTest, blt_yuv_tile)
{
   const struct etna_yuv_tile_op op = yuv_tile_op(bo);

   etna_blt_emit_yuv_tile(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_BLT_YUV_TILE_WORDS);
   EXPECT_EQ(state(VIVS_BLT_COMMAND), (uint32_t)VIVS_BLT_COMMAND_COMMAND_YUV_TILE);
   EXPECT_EQ(state(VIVS_BLT_YUV_SRC_VADDR), 0x300u);
   EXPECT_EQ(state(VIVS_BLT_YUV_DEST_ADDR), 0x400u);
   EXPECT_EQ(state(VIVS_BLT_YUV_DEST_STRIDE), 128u);
   EXPECT_EQ(addrs.size(), 4u);
}

TEST_F(BlitTest, rs_yuv_tile)
{
   const struct etna_yuv_tile_op op = yuv_tile_op(bo);

   etna_rs_emit_yuv_tile(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_RS_YUV_TILE_WORDS);
   EXPECT_EQ(state(VIVS_RS_KICKER), 0xbadabeebu);
   EXPECT_EQ(state(VIVS_YUV_CONFIG), 0u);
   EXPECT_EQ(state(VIVS_YUV_V_BASE), 0x300u);
   EXPECT_EQ(state(VIVS_YUV_DEST_BASE), 0x400u);
   EXPECT_EQ(state(VIVS_YUV_DEST_STRIDE), 128u);
   EXPECT_EQ(addrs.size(), 4u);
}

TEST_F(BlitTest, rs_yuv_tile_two_planes)
{
   struct etna_yuv_tile_op op = yuv_tile_op(bo);
   op.planes[2].addr.bo = NULL;

   etna_rs_emit_yuv_tile(&emitter, &op);

   EXPECT_EQ(cs.offset, (uint32_t)ETNA_RS_YUV_TILE_WORDS - 4);
   EXPECT_EQ(state(VIVS_YUV_U_BASE), 0x200u);
   EXPECT_EQ(state(VIVS_YUV_DEST_BASE), 0x400u);
   EXPECT_EQ(addrs.size(), 3u);
}
