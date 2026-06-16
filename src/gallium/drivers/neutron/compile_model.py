# Copyright 2026 NXP
# SPDX-License-Identifier: MIT

"""
Compile a TFLite model for the Neutron NPU.

Usage: python compile_model.py <input.tflite> <output.tflite>

Exit codes:
    0: Success
    1: Converter internal error
    2: Zero conversion rate (model unchanged)
    3: Invalid arguments or input file
"""

import sys
import os
from eiq_neutron_sdk import neutron_converter    # from https://eiq.nxp.com/repository

# Only one platform supported for now
TARGET = "imx95"


def main():
    if len(sys.argv) != 3:
        print("Usage: python compile_model.py <input.tflite> <output.tflite>")
        sys.exit(3)

    input_file = sys.argv[1]
    output_file = sys.argv[2]

    if not os.path.isfile(input_file):
        print(f"Error: Input file '{input_file}' does not exist")
        sys.exit(3)

    if not input_file.endswith('.tflite'):
        print("Error: Input file must be a .tflite model")
        sys.exit(3)

    with open(input_file, 'rb') as f:
        model_data = f.read()

    try:
        cmodel_data = neutron_converter.convertModel(list(model_data), TARGET)
    except Exception as e:
        print(f"Error during model conversion: {e}")
        sys.exit(1)

    if bytes(cmodel_data) == model_data:
        print(f"Warning: Conversion rate was zero for {input_file}, skipping output")
        sys.exit(2)

    with open(output_file, 'wb') as f:
        f.write(bytes(cmodel_data))


if __name__ == "__main__":
    main()
