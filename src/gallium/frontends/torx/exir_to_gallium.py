# Copyright © 2026 Tomeu Vizoso <tomeu@tomeuvizoso.net>
# SPDX-License-Identifier: MIT

import ctypes
import logging

import torch
from executorch.exir.backend.utils import exir_ops

from . import gallium
from .fold_qdq_with_annotated_qparams_pass import QuantArgs

supported_ops = {}
supported_ops[exir_ops.edge.aten.convolution.default] = gallium.PIPE_ML_OPERATION_TYPE_CONVOLUTION

# Identity quantization parameters — a mathematical no-op (scale=1.0, zp=0).
# Used as placeholder when FoldAndAnnotateQParamsPass hasn't run yet
# (e.g. during partitioning), so operation structs carry valid scale/zp
# fields for ml_operation_supported().
IDENTITY_QPARAMS = QuantArgs(
    scale=1.0, zp=0, qmin=-128, qmax=127, dtype=torch.int8
)

_qparam_buffers: list[tuple[ctypes.Array, ctypes.Array]] = []

# Keep references to transposed weight tensors so the data pointer stays valid.
_transposed_weights: list[torch.Tensor] = []

def _require_quant_args_dtype_in(
    qparams: QuantArgs, role: str, allowed_dtypes: tuple[torch.dtype, ...]
) -> None:
    if qparams.dtype not in allowed_dtypes:
        allowed = ", ".join([str(dtype) for dtype in allowed_dtypes])
        raise ValueError(
            f"Torx currently supports quantized int8 models only. "
            f"Expected {role} quantization dtype(s) {allowed}, got {qparams.dtype}"
        )

def _derive_bias_qparams(input_qparams: QuantArgs, weight_qparams: QuantArgs) -> QuantArgs:
    if input_qparams.per_channel:
        raise ValueError("Per-channel activation quantization is not supported for bias derivation")

    qmin = torch.iinfo(torch.int32).min
    qmax = torch.iinfo(torch.int32).max

    if weight_qparams.per_channel:
        input_scale = input_qparams.get_scale_per_tensor()
        weight_scales = weight_qparams.get_scale_per_channel()
        scales = [input_scale * weight_scale for weight_scale in weight_scales]
        return QuantArgs(
            scale=scales,
            zp=[0 for _ in scales],
            qmin=qmin,
            qmax=qmax,
            dtype=torch.int32,
            axis=weight_qparams.axis,
            per_channel=True,
        )

    scale = input_qparams.get_scale_per_tensor() * weight_qparams.get_scale_per_tensor()
    return QuantArgs(
        scale=scale,
        zp=0,
        qmin=qmin,
        qmax=qmax,
        dtype=torch.int32,
        axis=0,
        per_channel=False,
    )

class TensorIndex:
    def __init__(self):
        self.current = -1

    def next(self):
        self.current += 1
        return self.current

def fill_tensor(tensor: torch._subclasses.fake_tensor.FakeTensor, ptensor: gallium.pipe_tensor, tensor_index: TensorIndex, qparams: QuantArgs | None = None):
    translation = [0, 2, 3, 1]  # NCHW to NHWC

    ptensor.index = tensor_index.next()

    if qparams is not None and qparams.per_channel:
        scales = (ctypes.c_float * len(qparams.scale))(*qparams.scale)
        zero_points = (ctypes.c_int * len(qparams.zp))(*qparams.zp)
        ptensor.scales = ctypes.cast(scales, ctypes.POINTER(ctypes.c_float))
        ptensor.zero_points = ctypes.cast(zero_points, ctypes.POINTER(ctypes.c_int))
        ptensor.scale = 0.0
        ptensor.zero_point = 0
        _qparam_buffers.append((scales, zero_points))
    elif qparams is not None:
        ptensor.scale = qparams.scale
        ptensor.zero_point = qparams.zp

    if qparams is not None and qparams.dtype in (torch.qint8, torch.qint32, torch.int8, torch.int32):
        ptensor.is_signed = True
    elif qparams is not None and qparams.dtype == torch.quint8:
        ptensor.is_signed = False
    else:
        ptensor.is_signed = tensor.dtype == torch.qint8

    _dtype_to_size = {
        torch.int8: 1, torch.qint8: 1, torch.quint8: 1,
        torch.int32: 4, torch.qint32: 4,
        torch.float32: 4,
    }
    if qparams is not None and qparams.dtype in _dtype_to_size:
        ptensor.type_size = _dtype_to_size[qparams.dtype]
    elif tensor.dtype in _dtype_to_size:
        ptensor.type_size = _dtype_to_size[tensor.dtype]
    else:
        ptensor.type_size = tensor.element_size()

    for i in range(4):
        if tensor.ndim == 4:
            ptensor.dims[i] = tensor.shape[translation[i]]
        elif i < tensor.ndim:
            ptensor.dims[i] = tensor.shape[i]
        else:
            ptensor.dims[i] = 1

def fill_conv(node: torch.fx.Node, poperation: gallium.pipe_ml_operation, tensor_index: TensorIndex, input_qparams: QuantArgs, weight_qparams: QuantArgs, bias_qparams: QuantArgs):
    weights = node.args[1]

    # Detect depthwise early — needed for weight layout decisions below.
    groups = node.args[8]
    input_channels = node.args[0].meta['val'].shape[1]  # NCHW in ExIR
    is_depthwise = (groups == input_channels and input_channels > 1)

    poperation.conv.weight_tensor = ctypes.pointer(gallium.pipe_tensor())
    fill_tensor(weights.meta['val'], poperation.conv.weight_tensor.contents, tensor_index, weight_qparams)

    if is_depthwise:
        # The Ethos-U NPU (and Teflon/TFLite) expects depthwise weights in
        # [1, kH, kW, C_out] layout.  PyTorch shape is [C_out, 1, kH, kW];
        # fill_tensor's NCHW→NHWC translation produces dims [C_out, kH, kW, 1],
        # which is wrong.  Override dims to match the expected layout.
        weight_shape = weights.meta['val'].shape  # [C_out, 1, kH, kW]
        wt = poperation.conv.weight_tensor.contents
        wt.dims[0] = 1
        wt.dims[1] = weight_shape[2]  # kH
        wt.dims[2] = weight_shape[3]  # kW
        wt.dims[3] = weight_shape[0]  # C_out

    if 'torx_data' in weights.meta:
        if is_depthwise:
            # PyTorch [C_out, 1, kH, kW] → [1, kH, kW, C_out] to match TFLite/Ethos-U
            contents = weights.meta['torx_data'].permute(1, 2, 3, 0).contiguous()
        else:
            # PyTorch stores Conv2d weights in OIHW format; the Gallium driver
            # expects OHWI.  Transpose and keep a reference so the data stays alive.
            contents = weights.meta['torx_data'].permute(0, 2, 3, 1).contiguous()
        # Copy into a ctypes buffer (like teflon's malloc+memcpy) so the
        # pointer stays valid across the Python→C boundary.
        nbytes = contents.nelement() * contents.element_size()
        buf = ctypes.create_string_buffer(nbytes)
        ctypes.memmove(buf, contents.data_ptr(), nbytes)
        _transposed_weights.append(buf)  # prevent GC
        poperation.conv.weight_tensor.contents.data = ctypes.cast(
            buf, ctypes.POINTER(ctypes.c_uint8)
        )

    biases = node.args[2] if len(node.args) > 2 else None
    if biases is not None:
        poperation.conv.bias_tensor = ctypes.pointer(gallium.pipe_tensor())
        # The Ethos-U NPU expects biases quantized with scale = input_scale * weight_scale.
        # Use derived qparams (not the independently observed ones from PyTorch).
        driver_bias_qp = _derive_bias_qparams(input_qparams, weight_qparams)
        fill_tensor(biases.meta['val'], poperation.conv.bias_tensor.contents, tensor_index, driver_bias_qp)
        if 'torx_data' in biases.meta:
            # Re-quantize bias from PyTorch's observed scale to the scale the NPU
            # expects (input_scale * weight_scale).
            bias_data = biases.meta['torx_data']
            bias_float = (bias_data.to(torch.float64) - bias_qparams.zp) * bias_qparams.scale
            if driver_bias_qp.per_channel:
                scales = torch.tensor(driver_bias_qp.scale, dtype=torch.float64)
                bias_requantized = torch.round(bias_float / scales).clamp(
                    torch.iinfo(torch.int32).min, torch.iinfo(torch.int32).max
                ).to(torch.int32).contiguous()
            else:
                bias_requantized = torch.round(bias_float / driver_bias_qp.scale).clamp(
                    torch.iinfo(torch.int32).min, torch.iinfo(torch.int32).max
                ).to(torch.int32).contiguous()
            # Copy into a ctypes buffer (like teflon's malloc+memcpy) so the
            # pointer stays valid across the Python→C boundary.
            nbytes = bias_requantized.nelement() * bias_requantized.element_size()
            buf = ctypes.create_string_buffer(nbytes)
            ctypes.memmove(buf, bias_requantized.data_ptr(), nbytes)
            _transposed_weights.append(buf)  # prevent GC
            poperation.conv.bias_tensor.contents.data = ctypes.cast(
                buf, ctypes.POINTER(ctypes.c_uint8)
            )
    else:
        poperation.conv.bias_tensor = None

    # aten.convolution.default args layout:
    #   0: input, 1: weight, 2: bias, 3: stride, 4: padding,
    #   5: dilation, 6: transposed, 7: output_padding, 8: groups

    # Stride — args[3] is [stride_h, stride_w]
    stride = node.args[3]
    poperation.conv.stride_y = stride[0]
    poperation.conv.stride_x = stride[1]

    # Dilation — args[5] is [dilation_h, dilation_w]
    dilation = node.args[5]
    poperation.conv.dilation_height_factor = dilation[0]
    poperation.conv.dilation_width_factor = dilation[1]

    # Padding — args[4] is [pad_h, pad_w] (symmetric in PyTorch).
    #
    # PyTorch specifies symmetric padding: pad_h is added on BOTH top and
    # bottom, pad_w on BOTH left and right.  However the Ethos-U NPU needs
    # the actual per-side padding that each output position will use.
    #
    # With stride > 1 the last kernel window may not reach the right/bottom
    # padding at all, so we derive pad_right/pad_bottom from the geometry
    # instead of blindly mirroring the PyTorch value.  pad_left/pad_top
    # are kept as-is because they determine the kernel alignment (the first
    # output position starts at -pad_left/-pad_top).
    padding = node.args[4]
    poperation.conv.padding_top = padding[0]
    poperation.conv.padding_left = padding[1]

    input_shape = node.args[0].meta['val'].shape   # NCHW
    output_shape = node.meta['val'].shape           # NCHW
    weight_shape = weights.meta['val'].shape        # [O, I/g, kH, kW]

    eff_kernel_h = (weight_shape[2] - 1) * dilation[0] + 1
    eff_kernel_w = (weight_shape[3] - 1) * dilation[1] + 1

    poperation.conv.padding_bottom = max(
        0, (output_shape[2] - 1) * stride[0] - padding[0] + eff_kernel_h - input_shape[2]
    )
    poperation.conv.padding_right = max(
        0, (output_shape[3] - 1) * stride[1] - padding[1] + eff_kernel_w - input_shape[3]
    )

    poperation.conv.depthwise = is_depthwise

    # Pointwise — 1×1 kernel (weight shape is [out_ch, in_ch/groups, kH, kW] in ExIR)
    weight_shape = weights.meta['val'].shape
    poperation.conv.pointwise = (weight_shape[2] == 1 and weight_shape[3] == 1)

    # ReLU — not fused in ExIR convolution, will be a separate node
    poperation.conv.relu = False

def exir_to_operation(node: torch.fx.Node, tensor_index: TensorIndex | None) -> gallium.pipe_ml_operation | None:
    if node.target not in supported_ops:
        return None

    # Qparams are populated by FoldAndAnnotateQParamsPass during preprocess().
    # During partitioning the pass hasn't run yet, so we fall back to identity
    # quantization (scale=1.0, zp=0) — enough for ml_operation_supported().
    input_qparams = node.meta.get("input_qparams", {})
    output_qparams = node.meta.get("output_qparams", {})

    if tensor_index is None:
        tensor_index = TensorIndex()

    operation = gallium.pipe_ml_operation()
    operation.type = supported_ops[node.target]

    operation.input_count = 1
    operation.input_tensors = (ctypes.POINTER(gallium.pipe_tensor) * operation.input_count)()

    input_tensor = node.args[0].meta['val']
    input_qp = input_qparams.get(0, IDENTITY_QPARAMS)
    _require_quant_args_dtype_in(input_qp, "input", (torch.qint8, torch.int8))
    operation.input_tensors[0] = ctypes.pointer(gallium.pipe_tensor())
    fill_tensor(input_tensor, operation.input_tensors[0].contents, tensor_index, input_qp)

    operation.output_count = 1
    operation.output_tensors = (ctypes.POINTER(gallium.pipe_tensor) * operation.output_count)()

    output_tensor = node.meta['val']
    output_qp = output_qparams.get(0, IDENTITY_QPARAMS)
    _require_quant_args_dtype_in(output_qp, "output", (torch.qint8, torch.int8))
    operation.output_tensors[0] = ctypes.pointer(gallium.pipe_tensor())
    fill_tensor(output_tensor, operation.output_tensors[0].contents, tensor_index, output_qp)

    if operation.type == gallium.PIPE_ML_OPERATION_TYPE_CONVOLUTION:
        weight_qp = input_qparams.get(1, IDENTITY_QPARAMS)
        _require_quant_args_dtype_in(weight_qp, "weights", (torch.qint8, torch.int8))

        # Bias is optional — node.args[2] can be None for Conv2d(bias=False)
        has_bias = len(node.args) > 2 and node.args[2] is not None
        if has_bias:
            bias_qp = input_qparams.get(2)
            if bias_qp is None:
                bias_qp = _derive_bias_qparams(input_qp, weight_qp)
            _require_quant_args_dtype_in(bias_qp, "bias", (torch.qint32, torch.int32))
        else:
            bias_qp = None

        fill_conv(node, operation, tensor_index, input_qp, weight_qp, bias_qp)

    return operation

def exir_to_gallium(nodes: list[torch.fx.Node]) -> list[gallium.pipe_ml_operation] | None:
    _qparam_buffers.clear()
    _transposed_weights.clear()
    operations = []
    tensor_index = TensorIndex()
    for n in nodes:
        operation = exir_to_operation(n, tensor_index)
        if operation is not None:
           operations.append(operation)
    return operations

ml_device = None

def get_ml_device() -> gallium.pipe_ml_device | None:
    global ml_device

    if ml_device:
        return ml_device

    ml_device = gallium.pipe_loader_ml_probe()

    if not ml_device:
        raise RuntimeError("ML device not found")

    logging.debug(f"ML device found: {ml_device.contents.id}")

    return ml_device