# Copyright 2026 NXP
# SPDX-License-Identifier: MIT

"""
Batch compiler of TFLite models for NXP's Neutron NPU

Usage modes (mutually exclusive):
neutron_compiler.py --in <input.tflite> --out <output.tflite>
neutron_compiler.py --in-dir <input_dir> --out-dir <output_dir>
neutron_compiler.py --teflon-test-models
"""

import sys
import os
import argparse
import subprocess

def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)

    mode_group = parser.add_mutually_exclusive_group(required=True)
    mode_group.add_argument('--in',
                            dest='input_file',
                            action='store',
                            help='Input TFLite model file')
    mode_group.add_argument('--in-dir',
                            dest='input_dir',
                            action='store',
                            help='Input directory containing TFLite models to be compiled')
    mode_group.add_argument('--teflon-test-models',
                            dest='teflon_test_models',
                            action='store_true',
                            help='Use ${TEFLON_TEST_DATA}/models as input directory and ${TEFLON_TEST_DATA}/compiled_models as output')

    parser.add_argument('--out',
                        dest='output_file',
                        action='store',
                        help='Output TFLite model file (required with --in)')
    parser.add_argument('--out-dir',
                        dest='output_dir',
                        action='store',
                        help='Output directory for compiled models (required with --in-dir). Output files will have the same name as input files')

    parser.add_argument('--force',
                        action='store_true',
                        required=False,
                        help='Overwrite output files if they exist. Ignored for single file mode')
    parser.add_argument('--show-details',
                        action='store_true',
                        required=False,
                        help='Print compilation result for each model. Ignored for single file mode')
    parser.add_argument('--log-to-file',
                        action='store_true',
                        required=False,
                        help='Generate log file for each compile attempt. Log is located next to output file')

    args = parser.parse_args()

    if args.input_file:
        if not args.output_file:
            parser.error("--out is required when using --in")
        if not os.path.isfile(args.input_file):
            parser.error("--in must be an existing file")

    if args.input_dir:
        if not args.output_dir:
            parser.error("--out-dir is required when using --in-dir")
        if not os.path.isdir(args.input_dir):
            parser.error("--in-dir must be an existing directory")

    if args.teflon_test_models and not os.environ.get('TEFLON_TEST_DATA'):
        parser.error("--teflon-test-models requires TEFLON_TEST_DATA to be set")

    return args

def compile(input_file, output_file):
    script_dir = os.path.dirname(os.path.abspath(__file__))
    worker_script = os.path.join(script_dir, "compile_model.py")

    try:
        result = subprocess.run(
            [sys.executable, worker_script, input_file, output_file],
            capture_output=True,
            text=True,
            timeout=60,
        )
    except Exception as e:
        print(f"Error compiling {input_file}: {e}", file=sys.stderr)
        return None

    return result

def write_log(output_file, result):
    model_name_we = os.path.splitext(os.path.basename(output_file))[0]
    output_dir = os.path.dirname(output_file)
    log_file = os.path.join(output_dir, f"{model_name_we}_compiler_output.log")

    with open(log_file, 'w') as f:
        if result.stdout:
            f.write(result.stdout.strip())
        if result.stderr:
            f.write('\n')
            f.write(result.stderr.strip())

def print_result(input_file, result):
    if result.returncode == 0:
        status = "SUCCESS"
    elif result.returncode == 1:
        status = "COMPILER ERROR"
    elif result.returncode == 2:
        status = "ZERO CONVERSION RATE"
    elif result.returncode == 3:
        status = "SCRIPT ERROR"
    else:
        status = f"UNKNOWN({returncode})"

    print(f"  {input_file}: {status}")
    if result.returncode != 0 and result.stderr:
        print(result.stderr.strip())

def print_stats(total, ok, error, zero, skip):
    print("\n" + "=" * 50)
    print(f"Total models processed: {total}")
    print(f"  Successful:           {ok}")
    print(f"  Errors:               {error}")
    print(f"  Zero conversion rate: {zero}")
    print(f"  Skipped:              {skip}")
    print("=" * 50)

def find_tflite_files(directory):
    tflite_files = []
    for root, _, files in os.walk(directory):
        for file in files:
            if file.endswith('.tflite'):
                tflite_files.append(os.path.join(root, file))
    return sorted(tflite_files)

def process_model(input_file, output_file, log_to_file, show_details):
    output_dir = os.path.dirname(os.path.abspath(output_file))
    os.makedirs(output_dir, exist_ok=True)

    result = compile(input_file, output_file)
    if not result:
        return 3

    if log_to_file:
        write_log(output_file, result)

    if show_details:
        print_result(input_file, result)

    return result.returncode

def process_directory(input_dir, output_dir, force, log_to_file, show_details):
    total = 0
    ok = 0
    errors = 0
    zero = 0
    skip = 0

    tflite_files = find_tflite_files(input_dir)
    for input_file in tflite_files:
        total += 1

        rel_path = os.path.relpath(input_file, input_dir)
        output_file = os.path.join(output_dir, rel_path)
        if os.path.exists(output_file) and not force:
            if show_details:
                print(f"  {input_file}: SKIPPED")
            skip += 1
            continue

        ret_code = process_model(input_file, output_file, log_to_file, show_details)
        if ret_code == 0:
            ok += 1
        elif ret_code == 2:
            zero += 1
        else:
            errors += 1

    print_stats(total, ok, errors, zero, skip)

def main(argv):
    args = parse_args(argv)

    if args.input_file:
        process_model(
            args.input_file,
            args.output_file,
            args.log_to_file,
            True)
    elif args.input_dir:
        process_directory(
            args.input_dir,
            args.output_dir,
            args.force,
            args.log_to_file,
            args.show_details
        )
    elif args.teflon_test_models:
        teflon_test_data = os.environ.get('TEFLON_TEST_DATA')
        input_dir = os.path.join(teflon_test_data, 'models')
        output_dir = os.path.join(teflon_test_data, 'compiled_models')

        print(f"Compiling Teflon test models:")
        print(f"  Input directory:  {input_dir}")
        print(f"  Output directory: {output_dir}")

        process_directory(
            input_dir,
            output_dir,
            args.force,
            args.log_to_file,
            args.show_details
        )


if __name__ == "__main__":
    main(sys.argv[1:])
