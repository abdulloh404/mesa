# Copyright © 2026 Tomeu Vizoso <tomeu@tomeuvizoso.net>
# SPDX-License-Identifier: MIT

import os
import sys

import torch

from executorch.exir.backend.backend_details import CompileSpec, ExportedProgram
from executorch.exir.backend.canonical_partitioners.pattern_op_partitioner import generate_pattern_op_partitions
from executorch.exir.backend.partitioner import (
   DelegationSpec,
   Partitioner,
   PartitionResult,
)
from executorch.exir.dialects._ops import ops as exir_ops
from torch.fx.passes.operator_support import OperatorSupportBase

from .backend import TorxBackend
from .exir_to_gallium import exir_to_operation, get_ml_device


def _torx_debug_enabled():
    """Check if verbose debug output is enabled via TORX_DEBUG=verbose."""
    return "verbose" in os.environ.get("TORX_DEBUG", "")


def _dtype_short_name(dtype):
    """Return a short name for a torch dtype, e.g. 'i8', 'i32', 'f32'."""
    names = {
        torch.int8: "i8",
        torch.qint8: "i8",
        torch.uint8: "u8",
        torch.quint8: "u8",
        torch.int32: "i32",
        torch.qint32: "i32",
        torch.float32: "f32",
        torch.float16: "f16",
        torch.float64: "f64",
        torch.int64: "i64",
        torch.bool: "bool",
    }
    return names.get(dtype, str(dtype).replace("torch.", ""))


def _op_short_name(node):
    """Return a short human-readable name for an FX node's operation."""
    if node.op in ["placeholder", "output", "get_attr"]:
        return node.op

    target = node.target
    # Get the full qualified name for matching
    if hasattr(target, "_schema"):
        full_name = str(target)
    elif hasattr(target, "__name__"):
        full_name = target.__name__
    else:
        full_name = str(target)

    # Normalize to just the final op name for matching
    # e.g. "aten.convolution.default" -> "convolution"
    # e.g. "quantized_decomposed.quantize_per_tensor.default" -> "quantize_per_tensor"
    parts = full_name.split(".")
    if len(parts) >= 2:
        name = parts[-2]  # second-to-last part (before .default)
    else:
        name = parts[-1]

    # Map common ExIR op names to short Teflon-style labels
    op_names = {
        "convolution": "CONV",
        "conv2d": "CONV",
        "add": "ADD",
        "mul": "MUL",
        "relu": "RELU",
        "max_pool2d": "MAXPOOL",
        "avg_pool2d": "AVGPOOL",
        "pad": "PAD",
        "cat": "CAT",
        "linear": "FCON",
        "mean": "MEAN",
        "hardtanh": "RELU6",
        "clamp": "CLAMP",
        "reshape": "RESHAPE",
        "permute": "PERMUTE",
        "slice_copy": "SLICE",
        "quantize_per_tensor": "Q",
        "dequantize_per_tensor": "DQ",
        "quantize_per_channel": "Q_ch",
        "dequantize_per_channel": "DQ_ch",
    }
    return op_names.get(name, name.upper())


def _node_tensor_dtype(node):
    """Get the dtype of a node's output tensor from its FakeTensor metadata."""
    val = node.meta.get("val")
    if val is None:
        return None
    if isinstance(val, torch.Tensor):
        return val.dtype
    if isinstance(val, (tuple, list)) and len(val) > 0:
        if isinstance(val[0], torch.Tensor):
            return val[0].dtype
    return None


def _get_conv_extra_info(node):
    """Return extra info string for convolution nodes (depthwise, pointwise, stride, dilation)."""
    if node.op != "call_function":
        return ""
    name = getattr(node.target, "__name__", "")
    if name not in ("convolution", "conv2d"):
        return ""

    parts = []

    # args: 0=input, 1=weight, 2=bias, 3=stride, 4=padding, 5=dilation, 6=transposed, 7=output_padding, 8=groups
    if len(node.args) > 8:
        groups = node.args[8]
        input_channels = node.args[0].meta["val"].shape[1]
        if groups == input_channels and input_channels > 1:
            parts.append("depthwise")
        elif len(node.args) > 1:
            weight_shape = node.args[1].meta["val"].shape
            if weight_shape[2] == 1 and weight_shape[3] == 1:
                parts.append("pointwise")

    if len(node.args) > 3:
        stride = node.args[3]
        if any(s > 1 for s in stride):
            parts.append(f"stride={stride[0]}x{stride[1]}")

    if len(node.args) > 5:
        dilation = node.args[5]
        if any(d > 1 for d in dilation):
            parts.append(f"dil={dilation[0]}x{dilation[1]}")

    if len(node.args) > 4:
        padding = node.args[4]
        if any(p > 0 for p in padding):
            parts.append(f"pad={padding[0]},{padding[1]}")

    return " ".join(parts)


def _dump_graph_support(graph_module, op_support):
    """Print a Teflon-style debug table of all graph nodes with support status.

    Controlled by TORX_DEBUG=verbose (analogous to TEFLON_DEBUG=verbose).
    Output format matches Teflon's operation table:

        idx     type  support     inputs
        ====================================...
          0     CONV  supported   in: 0(i8) 1(i8) 2(i32) out: 3(i8) stride=2x2
          1        Q  delegated   in: 3(i8) out: 4(i8)
          ...
    """
    if not _torx_debug_enabled():
        return

    # Assign integer indices to all nodes (like TFLite tensor indices)
    node_index = {}
    idx = 0
    for node in graph_module.graph.nodes:
        node_index[node] = idx
        idx += 1

    print(f"{'idx':>3s} {'type':>8s}  {'support':<11s} {'inputs'}", file=sys.stderr)
    print("=" * 100, file=sys.stderr)

    op_idx = 0
    for node in graph_module.graph.nodes:
        if node.op in ("placeholder", "output"):
            continue

        op_name = _op_short_name(node)
        supported = op_support.is_node_supported({}, node)
        support_str = "supported" if supported else "unsupported"

        # Collect input references as "index(dtype)"
        input_refs = []
        for arg in node.args:
            if isinstance(arg, torch.fx.Node):
                dtype = _node_tensor_dtype(arg)
                dtype_str = _dtype_short_name(dtype) if dtype else "?"
                input_refs.append(f"{node_index[arg]}({dtype_str})")
            elif isinstance(arg, (list, tuple)):
                for a in arg:
                    if isinstance(a, torch.fx.Node):
                        dtype = _node_tensor_dtype(a)
                        dtype_str = _dtype_short_name(dtype) if dtype else "?"
                        input_refs.append(f"{node_index[a]}({dtype_str})")

        # Output reference
        dtype = _node_tensor_dtype(node)
        dtype_str = _dtype_short_name(dtype) if dtype else "?"
        output_ref = f"{node_index[node]}({dtype_str})"

        # Extra info for convolutions
        extra = _get_conv_extra_info(node)

        line = f"{op_idx:3d} {op_name:>8s}  {support_str:<11s} in: {' '.join(input_refs)} out: {output_ref}"
        if extra:
            line += f" {extra}"
        print(line, file=sys.stderr)

        op_idx += 1

QUANTIZE_OPS = (
    exir_ops.edge.quantized_decomposed.quantize_per_tensor.default,
    torch.ops.quantized_decomposed.quantize_per_tensor.default,
)

DEQUANTIZE_OPS = (
    exir_ops.edge.quantized_decomposed.dequantize_per_tensor.default,
    torch.ops.quantized_decomposed.dequantize_per_tensor.default,
)

class TorxSupportedOperators(OperatorSupportBase):

    @staticmethod
    def _is_graph_input(node: torch.fx.Node) -> bool:
        return node.op == "placeholder" and "from_node" not in node.meta

    @staticmethod
    def _is_input_quantization(node: torch.fx.Node) -> bool:
        """A quantize_per_tensor that converts a graph input from float32 to int8."""
        if node.target not in QUANTIZE_OPS:
            return False
        return (
            len(node.args) > 0
            and isinstance(node.args[0], torch.fx.Node)
            and TorxSupportedOperators._is_graph_input(node.args[0])
        )

    @staticmethod
    def _is_output_dequantization(node: torch.fx.Node) -> bool:
        """A dequantize_per_tensor that converts int8 back to float32 for the graph output."""
        if node.target not in DEQUANTIZE_OPS:
            return False
        users = list(node.users.keys())
        return len(users) == 1 and users[0].op == "output"

    @staticmethod
    def _is_frozen_param(node: torch.fx.Node) -> bool:
        """A placeholder carrying constant weights or biases (not a user input)."""
        return node.op == "placeholder" and "from_node" in node.meta

    def is_node_supported(self, submodules, node: torch.fx.Node) -> bool:

        if self._is_graph_input(node):
            return False

        if node.op == "output":
            return False

        if self._is_input_quantization(node):
            return False

        if self._is_output_dequantization(node):
            return False

        # Frozen parameter placeholders (weights, biases) belong in the delegate.
        if self._is_frozen_param(node):
            return True

        # Internal Q/DQ nodes (for weights, biases, inter-op) belong in the
        # delegate so FoldAndAnnotateQParamsPass can fold them in preprocess().
        if node.target in QUANTIZE_OPS or node.target in DEQUANTIZE_OPS:
            return True

        ml_device = get_ml_device()

        operation = exir_to_operation(node, None)
        if operation is None:
            return False

        return ml_device.contents.ml_operation_supported(ml_device, operation)

class TorxPartitioner(Partitioner):
    def __init__(self) -> None:
        spec = {}
        super().__init__(spec)
        self.op_support = TorxSupportedOperators()
        self.delegation_spec = DelegationSpec(
            TorxBackend.__name__,
            [CompileSpec(key, value) for key, value in self.spec.items()],
        )

    def partition(self, edge_exported_program: ExportedProgram) -> PartitionResult:
        _dump_graph_support(edge_exported_program.graph_module, self.op_support)

        partition_tags = {}
        partition_list = generate_pattern_op_partitions(
            edge_exported_program.graph_module, op_support=self.op_support
        )
        for partition in partition_list:
            for node in partition.nodes:
                delegation_tag = f"tag{partition.id}"
                node.meta["delegation_tag"] = delegation_tag
                partition_tags[delegation_tag] = self.delegation_spec

        return PartitionResult(
            tagged_exported_program=edge_exported_program,
            partition_tags=partition_tags,
        )
