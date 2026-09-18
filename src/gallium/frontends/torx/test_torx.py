# Copyright 2024-2025 NXP
# Copyright 2025 Tomeu Vizoso <tomeu@tomeuvizoso.net>
#
# This source code is licensed under the BSD-style license found in the
# LICENSE file in the root directory of this source tree.

# Example script to compile the model with the Torx backend in Mesa3D.


import argparse
import logging
import os
import sys
import warnings
from collections.abc import Iterator
from pathlib import Path

warnings.filterwarnings("ignore")
logging.basicConfig(level=logging.WARNING)

# Load the ExecuTorch runtime with RTLD_GLOBAL so that when libtorx.so is
# loaded later (via the torx/gallium.py ctypesgen bindings), its TorxBackend
# global constructor resolves register_backend() to the same symbol in
# _portable_lib, sharing a single backend registry.
_old_dlflags = sys.getdlopenflags()
sys.setdlopenflags(os.RTLD_GLOBAL | os.RTLD_NOW)
from executorch.runtime import Verification, Runtime, Program, Method  # noqa: E402
sys.setdlopenflags(_old_dlflags)

import torch
from executorch.exir import (
    EdgeCompileConfig,
    ExecutorchBackendConfig,
    to_edge_transform_and_lower,
)
from executorch.exir.passes.quantize_io_pass import QuantizeInputs, QuantizeOutputs
from torch.export import export
from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

from torx import TorxPartitioner, TorxQuantizer


class Conv2dModule(torch.nn.Module):
    def __init__(self):
        super().__init__()
        self.conv2d = torch.nn.Conv2d(16, 33, 3)

    def forward(self, arg):
        return self.conv2d(arg)

    @staticmethod
    def get_example_inputs():
        return (torch.randn(1, 16, 50, 100),)

    @staticmethod
    def get_calibration_inputs(batch_size: int):
        return None


def get_model_and_inputs_from_name(model_name: str):
    """Given the name of an example pytorch model, return it, example inputs and calibration inputs (can be None)

    Raises RuntimeError if there is no example model corresponding to the given name.
    """

    calibration_inputs = None
    # Case 1: Model is defined in this file
    if model_name in models.keys():
        m = models[model_name]()
        example_inputs = m.get_example_inputs()
        calibration_inputs = m.get_calibration_inputs(64)
    else:
        raise RuntimeError(
            f"Model '{model_name}' is not a valid name. Use --help for a list of available models."
        )

    return m, example_inputs, calibration_inputs


models = {
    "conv2d": Conv2dModule,
}


def post_training_quantize(
    model, calibration_inputs: tuple[torch.Tensor] | Iterator[tuple[torch.Tensor]]
):
    """Quantize the provided model.

    :param model: Aten model to quantize.
    :param calibration_inputs: Either a tuple of calibration input tensors where each element corresponds to a model
                                input. Or an iterator over such tuples.
    """
    # Based on executorch.examples.arm.aot_arm_compiler.quantize
    quantizer = TorxQuantizer()

    m = prepare_pt2e(model, quantizer)

    def _get_batch_size(data):
        return data[0].shape[0]

    if not isinstance(
        calibration_inputs, tuple
    ):  # Assumption that calibration_inputs is finite.
        for i, data in enumerate(calibration_inputs):
            if i % (1000 // _get_batch_size(data)) == 0:
                logging.debug(f"{i * _get_batch_size(data)} calibration inputs done")
            m(*data)
    else:
        m(*calibration_inputs)

    m = convert_pt2e(m)
    return m


if __name__ == "__main__":  # noqa C901
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "-m",
        "--model_name",
        required=True,
        help=f"Provide model name. Valid ones: {set(models.keys())}",
    )
    parser.add_argument(
        "-d",
        "--delegate",
        action="store_true",
        required=False,
        default=False,
        help="Flag for producing Torx (Mesa3D) delegated model",
    )
    parser.add_argument(
        "--debug", action="store_true", help="Set the logging level to debug."
    )

    args = parser.parse_args()

    if args.debug:
        logging.basicConfig(level=logging.DEBUG, force=True)
        warnings.filterwarnings("default")

    # 1. pick model from one of the supported lists
    model, example_inputs, calibration_inputs = get_model_and_inputs_from_name(
        args.model_name
    )
    model = model.eval()

    # 1b. Run the float model on CPU as a reference for later comparison
    with torch.no_grad():
        reference_output = model(*example_inputs)
    print(f"CPU reference output shape: {reference_output.shape}, dtype: {reference_output.dtype}")

    # 2. Export the model to ATEN
    exported_program = torch.export.export(model, example_inputs, strict=True)

    module = exported_program.module()

    # 4. Quantize if required
    if calibration_inputs is None:
        calibration_inputs = example_inputs
    print(f"Quantizing {args.model_name}...")
    module = post_training_quantize(module, calibration_inputs)

    input_scale = None
    input_zp = None
    conv2d_node = None
    for node in module.graph.nodes:
        if node.op != "call_function":
            continue
        if node.target != torch.ops.aten.conv2d.default:
            continue

        input_scale = node.args[0].args[1]
        input_zp = node.args[0].args[2]
        conv2d_node = node

    output_scale = None
    output_zp = None
    for node in module.graph.nodes:
        if node.op == "call_function":
            if node.args[0] == conv2d_node:
                output_scale = node.args[1]
                output_zp = node.args[2]

    # 5. Export to edge program
    print(f"Exporting to edge program with Torx delegation...")
    edge_program = to_edge_transform_and_lower(
        export(module, example_inputs, strict=True),
        partitioner=[TorxPartitioner()],
        compile_config=EdgeCompileConfig(
            _check_ir_validity=False,
        ),
    )
    # 5b. Quantize graph I/O so inputs and outputs are int8 instead of float32
    edge_program = edge_program.transform(
        [QuantizeInputs(edge_program, [0]), QuantizeOutputs(edge_program, [0])]
    )

    from executorch.extension.export_util import save_pte_program

    # 6. Export to ExecuTorch program
    exec_prog = edge_program.to_executorch(
        config=ExecutorchBackendConfig(extract_delegate_segments=False, external_constants=False)
    )

    # 7. Serialize to *.pte
    model_name = f"{args.model_name}_torx"
    save_pte_program(exec_prog, model_name)
    print(f"Saved {model_name}.pte")

    # 8. Load the program and run it
    print(f"Loading and executing {model_name}.pte...")

    et_runtime: Runtime = Runtime.get()
    program: Program = et_runtime.load_program(
        Path(f"{model_name}.pte"),
        verification=Verification.Minimal,
    )
    forward: Method = program.load_method("forward")

    # QuantizeInputs moved the quantize op inside the graph, so the external
    # input must be plain int8 (Char), NOT a PyTorch quantized tensor.
    float_input = example_inputs[0]
    int8_input = torch.clamp(
        torch.round(float_input / input_scale) + input_zp, -128, 127
    ).to(torch.int8)

    outputs = forward.execute(int8_input)

    # QuantizeOutputs moved the dequantize op inside the graph, so the output
    # is plain int8.  Dequantize manually for comparison.
    int8_output = outputs[0].to(torch.float32)
    outputs = (int8_output - output_zp) * output_scale

    print(f"Done. Output shape: {outputs.shape}, dtype: {outputs.dtype}")

    # 9. Compare Torx output against CPU reference
    import numpy as np
    torx_np = outputs.numpy().flatten()
    ref_np = reference_output.numpy().flatten()
    abs_diff = np.abs(torx_np - ref_np)
    print(f"\n=== Verification ===")
    print(f"Output elements: {len(torx_np)}")
    print(f"Max absolute error:  {abs_diff.max():.6f}")
    print(f"Mean absolute error: {abs_diff.mean():.6f}")
    print(f"Reference range:     [{ref_np.min():.4f}, {ref_np.max():.4f}]")
    print(f"Torx range:          [{torx_np.min():.4f}, {torx_np.max():.4f}]")
    # For int8 quantization the step size is `output_scale`, so errors up to
    # ~1 scale unit are expected.  Use a generous tolerance (2x scale).
    atol = 2.0 * output_scale
    if np.allclose(torx_np, ref_np, atol=atol, rtol=0):
        print(f"PASS — all outputs match within atol={atol:.6f} (2 * output_scale)")
    else:
        n_bad = int(np.sum(abs_diff > atol))
        print(f"FAIL — {n_bad}/{len(torx_np)} elements differ by more than atol={atol:.6f}")
        # Print first few mismatches
        bad_idx = np.where(abs_diff > atol)[0][:10]
        for idx in bad_idx:
            print(f"  [{idx}] ref={ref_np[idx]:.6f}  torx={torx_np[idx]:.6f}  diff={abs_diff[idx]:.6f}")