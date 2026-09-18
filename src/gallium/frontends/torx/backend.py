# Copyright © 2026 Tomeu Vizoso <tomeu@tomeuvizoso.net>
# SPDX-License-Identifier: MIT

import ctypes
import os
import struct
import sys
from typing import final, List

import torch

from executorch.exir.backend.backend_api import BackendDetails
from executorch.exir.backend.backend_details import (
   CompileSpec,
   ExportedProgram,
   PreprocessResult,
)
from executorch.exir._serialize._named_data_store import NamedDataStore
from executorch.exir.pass_manager import PassManager

from . import gallium
from .exir_to_gallium import exir_to_gallium, get_ml_device
from .fold_qdq_with_annotated_qparams_pass import FoldAndAnnotateQParamsPass


_PIPE_ML_OP_NAMES = {
    gallium.PIPE_ML_OPERATION_TYPE_CONVOLUTION: "CONV",
}


def _torx_debug_enabled():
    return "verbose" in os.environ.get("TORX_DEBUG", "")


def _dump_compiled_graph(operations, count):
    """Print the compiled Gallium operation table (analogous to Teflon's dump_graph).

    Shows each pipe_ml_operation with its type, input/output tensor indices,
    scales, and zero points.  Controlled by TORX_DEBUG=verbose.
    """
    if not _torx_debug_enabled():
        return

    print(f"\n{'idx':>3s} {'type':<8s} {'inputs':<30s} {'outputs':<30s} {'details'}", file=sys.stderr)
    print("=" * 100, file=sys.stderr)

    for i in range(count):
        op = operations[i]
        op_name = _PIPE_ML_OP_NAMES.get(op.type, f"type_{op.type}")

        # Format input tensors
        inputs = []
        if op.input_tensors:
            for j in range(op.input_count):
                t = op.input_tensors[j].contents
                inputs.append(f"{t.index}[{'x'.join(str(t.dims[d]) for d in range(4) if t.dims[d] > 0)}]")
        in_str = " ".join(inputs) if inputs else "-"

        # Format output tensors
        outputs = []
        if op.output_tensors:
            for j in range(op.output_count):
                t = op.output_tensors[j].contents
                outputs.append(f"{t.index}[{'x'.join(str(t.dims[d]) for d in range(4) if t.dims[d] > 0)}]")
        out_str = " ".join(outputs) if outputs else "-"

        # Extra details for convolution
        details = ""
        if op.type == gallium.PIPE_ML_OPERATION_TYPE_CONVOLUTION:
            parts = []
            if op.conv.depthwise:
                parts.append("depthwise")
            if op.conv.pointwise:
                parts.append("pointwise")
            parts.append(f"stride={op.conv.stride_y}x{op.conv.stride_x}")
            parts.append(f"pad={op.conv.padding_top},{op.conv.padding_bottom},{op.conv.padding_left},{op.conv.padding_right}")
            if op.conv.dilation_height_factor > 1 or op.conv.dilation_width_factor > 1:
                parts.append(f"dil={op.conv.dilation_height_factor}x{op.conv.dilation_width_factor}")
            if op.conv.relu:
                parts.append("ReLU")
            if op.conv.weight_tensor:
                wt = op.conv.weight_tensor.contents
                parts.append(f"w:{wt.index}[{'x'.join(str(wt.dims[d]) for d in range(4) if wt.dims[d] > 0)}]")
            if op.conv.bias_tensor:
                bt = op.conv.bias_tensor.contents
                parts.append(f"b:{bt.index}")
            details = " ".join(parts)

        print(f"{i:3d} {op_name:<8s} {in_str:<30s} {out_str:<30s} {details}", file=sys.stderr)

    print(file=sys.stderr)


@final
class TorxBackend(BackendDetails):
    @staticmethod
    def preprocess(
        edge_program: ExportedProgram,
        compile_specs: List[CompileSpec],
    ) -> PreprocessResult:
        inputs_name_map = {}
        for spec in edge_program.graph_signature.input_specs:
            inputs_name_map[spec.arg.name] = spec.target

        for node in edge_program.graph_module.graph.nodes:
            op_name = node.target
            state_name = inputs_name_map.get(op_name, None)
            if state_name in edge_program.state_dict:
                node.meta['torx_data'] = edge_program.state_dict[state_name]

        result = PassManager(passes=[FoldAndAnnotateQParamsPass(edge_program)])(edge_program.graph_module)
        graph_module = result.graph_module

        # Re-attach torx_data to the new graph_module's placeholders, because
        # ExportPass creates a fresh graph module that only migrates meta["val"].
        for node in graph_module.graph.nodes:
            op_name = node.target
            state_name = inputs_name_map.get(op_name, None)
            if state_name in edge_program.state_dict:
                node.meta['torx_data'] = edge_program.state_dict[state_name]

        ml_device = get_ml_device()
        exir_operations = [node for node in graph_module.graph.nodes if node.op == "call_function" or node.op == "call_method"]
        operations = exir_to_gallium(exir_operations)

        # Determine graph input/output tensor indices: an input index
        # that no operation produces is a graph input, and vice versa.
        all_in_idxs = set()
        all_out_idxs = set()
        for op in operations:
            for j in range(op.input_count):
                all_in_idxs.add(op.input_tensors[j].contents.index)
            for j in range(op.output_count):
                all_out_idxs.add(op.output_tensors[j].contents.index)
        graph_input_idxs = sorted(all_in_idxs - all_out_idxs)
        graph_output_idxs = sorted(all_out_idxs - all_in_idxs)

        pipe_operations = (gallium.pipe_ml_operation * len(operations))()

        for i, op in enumerate(operations):
            pipe_operations[i] = op

        _dump_compiled_graph(pipe_operations, len(operations))

        subgraph = ml_device.contents.ml_subgraph_create(ml_device, pipe_operations, len(operations))
        if not subgraph:
            raise RuntimeError("Torx: ml_subgraph_create() failed — driver rejected the subgraph")
        subgraph = ctypes.cast(subgraph, ctypes.POINTER(gallium.pipe_ml_subgraph))

        buffer_length = ctypes.c_size_t()
        buffer_address = ml_device.contents.ml_subgraph_serialize(ml_device, subgraph, ctypes.byref(buffer_length))
        if not buffer_address or buffer_length.value == 0:
            raise RuntimeError("Torx: ml_subgraph_serialize() failed — compilation produced no output")
        buffer = ctypes.string_at(buffer_address, buffer_length.value)

        named_data_store = NamedDataStore()
        named_data_store.add_named_data("torx_device_id", ml_device.contents.id.data, None, None)

        io_map = struct.pack(
            f'<{len(graph_input_idxs) + len(graph_output_idxs) + 2}I',
            len(graph_input_idxs), len(graph_output_idxs),
            *graph_input_idxs, *graph_output_idxs,
        )
        named_data_store.add_named_data("torx_io_map", io_map, None, None)

        return PreprocessResult(
            processed_bytes=buffer,
            debug_handle_map={},
            data_store_output=named_data_store.get_named_data_store_output(),
        )

