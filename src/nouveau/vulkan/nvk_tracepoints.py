# Copyright 2026 Valve Corp.
# SPDX-License-Identifier: MIT

import argparse
import sys


def parse_args():
    parser = argparse.ArgumentParser()
    parser.add_argument('-p', '--import-path', required=True)
    parser.add_argument('--utrace-src', required=True)
    parser.add_argument('--utrace-hdr', required=True)
    parser.add_argument('--perfetto-hdr', required=True)
    return parser.parse_args()


args = parse_args()
sys.path.insert(0, args.import_path)

from u_trace import ForwardDecl, Header, HeaderScope
from u_trace import Tracepoint
from u_trace import TracepointArg as Arg
from u_trace import TracepointArgStruct as ArgStruct
from u_trace import utrace_generate, utrace_generate_perfetto_utils

Header('nvk_cmd_buffer.h', scope=HeaderScope.SOURCE)
Header('nvk_device.h', scope=HeaderScope.SOURCE)
Header('nvk_utrace.h', scope=HeaderScope.SOURCE)
Header('vk_format.h', scope=HeaderScope.HEADER | HeaderScope.PERFETTO)
Header('vulkan/vulkan_core.h', scope=HeaderScope.HEADER)

ForwardDecl('struct nvk_cmd_buffer')
ForwardDecl('struct nvk_device')

# Track which toggles are on by default.
nvk_default_tps = []

command_buffer_arg = ArgStruct(type='struct nvk_cmd_buffer *', var='cmd')
command_buffer_struct = Arg(type='VkCommandBuffer', name='command_buffer_handle', var='vk_command_buffer_to_handle(&cmd->vk)', c_format='%" PRIu64 "', to_prim_type='(uint64_t){}')

def begin_end_tp(name, args=[], tp_struct=None, end_args=[],
                 end_tp_struct=None, end_3d=False, end_compute=False,
                 end_copy=False, toggle_name=None, tp_default_enabled=True, tp_perfetto=True):
    global nvk_default_tps
    
    if toggle_name is None:
        toggle_name = name

    if tp_default_enabled and toggle_name not in nvk_default_tps:
        nvk_default_tps.append(toggle_name)
    
    # Make all the GPU render stage events take a cmdbuf, so that the
    # command_buffer field can be set appropriately in the UI.
    tp_struct = [command_buffer_struct] + (tp_struct if tp_struct else [])
    args = [command_buffer_arg] + (args if args else [])

    Tracepoint(
        f'begin_{name}',
        args=args,
        tp_struct=tp_struct,
        toggle_name=toggle_name,
        tp_perfetto=f'nvk_utrace_perfetto_begin_{name}' if tp_perfetto else None,
    )

    end_flags = []
    if end_3d:
        end_flags.append('NVK_UTRACE_TP_FLAG_3D_WFI')
    elif end_compute:
        end_flags.append('NVK_UTRACE_TP_FLAG_COMPUTE_WFI')
    elif end_copy:
        end_flags.append('NVK_UTRACE_TP_FLAG_COPY_WFI')

    Tracepoint(
        f'end_{name}',
        args=end_args,
        tp_struct=end_tp_struct,
        tp_flags=end_flags,
        toggle_name=toggle_name,
        tp_perfetto=f'nvk_utrace_perfetto_end_{name}' if tp_perfetto else None,
    )

def define_tracepoints():
    begin_end_tp(
        'cmdbuf',
        tp_struct=[
            Arg(
                type='const char *',
                name='appName',
                var='nvk_device_physical(nvk_cmd_buffer_device(cmd))->vk.instance->app_info.app_name ? nvk_device_physical(nvk_cmd_buffer_device(cmd))->vk.instance->app_info.app_name : "Unknown"',
                c_format='%s',
            ),
            Arg(
                type='const char *',
                name='engineName',
                var='nvk_device_physical(nvk_cmd_buffer_device(cmd))->vk.instance->app_info.engine_name ? nvk_device_physical(nvk_cmd_buffer_device(cmd))->vk.instance->app_info.engine_name : "Unknown"',
                c_format='%s',
            ),
            Arg(
                type='uint8_t',
                name='oneTimeSubmit',
                var='(cmd->flags & VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)',
                c_format='%u',
            ),
            Arg(
                type='uint8_t',
                name='simultaneousUse',
                var='(cmd->flags & VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT)',
                c_format='%u',
            ),
        ],
    )

    begin_end_tp(
        'render',
        args=[
            ArgStruct(type='const VkRenderingInfo *', var='pRenderingInfo'),
        ],
        tp_struct=[
            Arg(
                type='VkRenderingFlags',
                name='flags',
                var='pRenderingInfo->flags',
                c_format='0x%x',
            ),
            Arg(
                type='uint32_t',
                name='width',
                var='pRenderingInfo->renderArea.extent.width',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                name='height',
                var='pRenderingInfo->renderArea.extent.height',
                c_format='%u',
            ),
            Arg(
                type='uint8_t',
                name='colorAttachmentCount',
                var='pRenderingInfo->colorAttachmentCount',
                c_format='%u',
            ),
        ],
        end_3d=True,
    )

    begin_end_tp(
        'draw',
        args=[
            Arg(
                type='uint32_t',
                name='count',
                var='vertexCount',
                c_format='%u',
            ),
            Arg(
                type='uint64_t',
                var='vs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tcs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tes_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='gs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='fs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_3d=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'draw_indexed',
        args=[
            Arg(
                type='uint32_t',
                name='count',
                var='indexCount',
                c_format='%u',
            ),
            Arg(
                type='uint64_t',
                var='vs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tcs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tes_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='gs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='fs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_3d=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'draw_indirect',
        args=[
            Arg(
                type='uint32_t',
                name='drawCount',
                var='drawCount',
                c_format='%u',
            ),
            Arg(
                type='uint64_t',
                var='vs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tcs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tes_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='gs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='fs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_3d=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'draw_indexed_indirect',
        args=[
            Arg(
                type='uint32_t',
                name='drawCount',
                var='drawCount',
                c_format='%u',
            ),
            Arg(
                type='uint64_t',
                var='vs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tcs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='tes_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='gs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
            Arg(
                type='uint64_t',
                var='fs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_3d=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'dispatch',
        args=[
            Arg(
                type='uint32_t',
                var='base_group_x',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                var='base_group_y',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                var='base_group_z',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                var='group_count_x',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                var='group_count_y',
                c_format='%u',
            ),
            Arg(
                type='uint32_t',
                var='group_count_z',
                c_format='%u',
            ),
            Arg(
                type='uint64_t',
                var='cs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_compute=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'dispatch_indirect',
        args=[
            ArgStruct(
                type='VkDispatchIndirectCommand',
                var='group_count',
                is_indirect=True,
                c_format='%ux%ux%u',
                fields=['x', 'y', 'z'],
            ),
            Arg(
                type='uint64_t',
                var='cs_blake3',
                c_format='0x%016" PRIx64 "',
            ),
        ],
        end_compute=True,
        toggle_name='shaders',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'clear_color_image',
        args=[
            Arg(
                type='enum VkFormat',
                var='format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
        ],
        end_3d=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'clear_depth_stencil_image',
        args=[
            Arg(
                type='enum VkFormat',
                var='format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
        ],
        end_3d=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'blit_image',
        end_3d=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'resolve_image',
        end_3d=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )
    
    begin_end_tp(
        'copy_buffer_to_image',
        args=[
            Arg(
                type='enum VkFormat',
                var='format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
        ],
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'copy_image_to_buffer',
        args=[
            Arg(
                type='enum VkFormat',
                var='format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
        ],
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'copy_image',
        args=[
            Arg(
                type='enum VkFormat',
                var='src_format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
            Arg(
                type='enum VkFormat',
                var='dst_format',
                c_format='%s',
                to_prim_type='vk_format_description({})->short_name',
            ),
        ],
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'fill_buffer',
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'copy_buffer',
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'update_buffer',
        end_copy=True,
        toggle_name='clear_copy_blit',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'flush_gfx_state',
        end_3d=True,
        toggle_name='state_flush',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'flush_descriptors',
        args=[
            Arg(
                type='uint32_t',
                name='push_dirty',
                var='push_dirty',
                c_format='0x%x',
            ),
        ],
        end_3d=True,
        toggle_name='state_flush',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'flush_dynamic_state',
        end_3d=True,
        toggle_name='state_flush',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'flush_gfx_shaders',
        args=[
            Arg(
                type='VkShaderStageFlags',
                name='shaders_dirty',
                var='shaders_dirty',
                c_format='0x%x',
            ),
        ],
        end_3d=True,
        toggle_name='state_flush',
        tp_default_enabled=False,
    )

    begin_end_tp(
        'flush_gfx_cbufs',
        end_3d=True,
        toggle_name='state_flush',
        tp_default_enabled=False,
    )

def generate_code():
    utrace_generate(cpath=args.utrace_src,
                    hpath=args.utrace_hdr,
                    ctx_param='struct nvk_device *dev',
                    trace_toggle_name='nvk_gpu_tracepoint',
                    trace_toggle_defaults=nvk_default_tps)
    utrace_generate_perfetto_utils(hpath=args.perfetto_hdr,
                                   basename='nvk_tracepoint')


def main():
    define_tracepoints()
    generate_code()


if __name__ == '__main__':
    main()
