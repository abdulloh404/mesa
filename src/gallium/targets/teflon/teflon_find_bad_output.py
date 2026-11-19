#!/usr/bin/env python3
#
# Copyright (c) 2026 Arm, Ltd.
# SPDX-License-Identifier: MIT

import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys
import re
import time


FAILURE_PATTERNS = (
    "doesn't match",
    "Assertion",
    "assertion",
    "FAILED",
    "Failure",
)


def log(message):
    print(message, flush=True)


def parse_builtin_operator_names(schema):
    text = Path(schema).read_text(encoding="utf-8")
    match = re.search(r"enum\s+BuiltinOperator\s*:[^{]+{([^}]+)}", text,
                      re.S)
    if not match:
        return {}

    names = {}
    next_value = 0
    for line in match.group(1).splitlines():
        line = line.split("//", 1)[0].strip().rstrip(",")
        if not line:
            continue

        if "=" in line:
            name, value = line.split("=", 1)
            next_value = int(value.strip())
        else:
            name = line

        names[next_value] = name.strip()
        next_value += 1

    return names


def opcode_name(graph, op):
    opcode = graph["operator_codes"][op["opcode_index"]]
    if opcode["custom_code"]:
        return opcode["custom_code"]

    code = opcode["deprecated_builtin_code"]
    if code in graph["builtin_operator_names"]:
        return graph["builtin_operator_names"][code]

    return str(opcode["builtin_code"])


def op_outputs(op):
    return [tensor for tensor in op.get("outputs", []) if tensor >= 0]


def read_u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def read_u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def read_i32(data, offset):
    return struct.unpack_from("<i", data, offset)[0]


def read_i8(data, offset):
    return struct.unpack_from("<b", data, offset)[0]


def write_u32(data, offset, value):
    struct.pack_into("<I", data, offset, value)


def table_field(data, table, vtable_offset):
    vtable = table - read_i32(data, table)
    field_offset = read_u16(data, vtable + vtable_offset)
    if field_offset == 0:
        raise ValueError(f"missing FlatBuffer field {vtable_offset}")

    return table + field_offset


def field_vector(data, table, vtable_offset):
    field = table_field(data, table, vtable_offset)
    return field + read_u32(data, field)


def optional_table_field(data, table, vtable_offset):
    vtable = table - read_i32(data, table)
    if vtable_offset >= read_u16(data, vtable):
        return None

    field_offset = read_u16(data, vtable + vtable_offset)
    return table + field_offset if field_offset else None


def optional_field_vector(data, table, vtable_offset):
    field = optional_table_field(data, table, vtable_offset)
    return field + read_u32(data, field) if field else None


def vector_table(data, vector, index):
    element = vector + 4 + index * 4
    return element + read_u32(data, element)


def vector_i32(data, vector):
    count = read_u32(data, vector)
    return [read_i32(data, vector + 4 + index * 4)
            for index in range(count)]


def table_string(data, table, vtable_offset):
    field = optional_table_field(data, table, vtable_offset)
    if field is None:
        return ""

    string = field + read_u32(data, field)
    length = read_u32(data, string)
    return bytes(data[string + 4:string + 4 + length]).decode("utf-8")


def read_model_graph(model_path):
    # Avoid converting large constant buffers to JSON just to enumerate ops.
    data = model_path.read_bytes()
    model = read_u32(data, 0)
    operator_codes = field_vector(data, model, 6)
    subgraphs = field_vector(data, model, 8)
    subgraph = vector_table(data, subgraphs, 0)
    operators = field_vector(data, subgraph, 10)
    opcodes = []
    ops = []

    for index in range(read_u32(data, operator_codes)):
        opcode = vector_table(data, operator_codes, index)
        deprecated = optional_table_field(data, opcode, 4)
        builtin = optional_table_field(data, opcode, 10)
        opcodes.append({
            "deprecated_builtin_code": read_i8(data, deprecated)
            if deprecated else 0,
            "custom_code": table_string(data, opcode, 6),
            "builtin_code": read_i32(data, builtin) if builtin else 0,
        })

    for index in range(read_u32(data, operators)):
        operator = vector_table(data, operators, index)
        opcode_index = optional_table_field(data, operator, 4)
        outputs = optional_field_vector(data, operator, 8)
        ops.append({
            "opcode_index": read_u32(data, opcode_index) if opcode_index else 0,
            "outputs": vector_i32(data, outputs) if outputs else [],
        })

    return {"operator_codes": opcodes, "operators": ops}


def patch_cut_model(source, destination, op_index, outputs):
    data = bytearray(source.read_bytes())
    model = read_u32(data, 0)
    subgraphs = field_vector(data, model, 8)
    subgraph = subgraphs + 4 + read_u32(data, subgraphs + 4)
    operators = field_vector(data, subgraph, 10)
    operator_count = read_u32(data, operators)

    if op_index >= operator_count:
        raise ValueError(f"operator {op_index} is outside the model")

    # Truncating this vector leaves all tensor metadata and constants intact.
    write_u32(data, operators, op_index + 1)

    # Point the output field at a new vector after the original FlatBuffer.
    # This avoids re-encoding the model and losing quantization float bits.
    outputs_field = table_field(data, subgraph, 8)
    data.extend(b"\0" * (-len(data) % 4))
    outputs_vector = len(data)
    data.extend(struct.pack("<I", len(outputs)))
    data.extend(struct.pack(f"<{len(outputs)}i", *outputs))
    write_u32(data, outputs_field, outputs_vector - outputs_field)

    destination.write_bytes(data)


def cut_outputs(op, include_outputs):
    outputs = list(include_outputs)
    outputs.extend(op_outputs(op))
    return list(dict.fromkeys(outputs))


def write_cut_model(model_path, graph, op_index, output_dir,
                    include_outputs):
    op = graph["operators"][op_index]
    outputs = cut_outputs(op, include_outputs)

    if not outputs:
        return None

    log(f"Generating cut model for op {op_index}: outputs {outputs}")

    cut_model = (Path(output_dir) /
                 f"{Path(model_path).stem}_cut_op{op_index:03d}.tflite")
    patch_cut_model(Path(model_path), cut_model, op_index, outputs)
    log(f"Generated cut model: {cut_model}")
    return cut_model


def result_failed(result):
    if result.returncode != 0:
        return True

    output = result.stdout + result.stderr
    return any(pattern in output for pattern in FAILURE_PATTERNS)


def summarize_failure(output):
    for line in output.splitlines():
        if any(pattern in line for pattern in FAILURE_PATTERNS):
            return line.strip()
    return ""


def run_cut(args, model_path, op_index, op):
    env = os.environ.copy()

    for item in args.env:
        if "=" not in item:
            print(f"error: invalid --env value '{item}'", file=sys.stderr)
            sys.exit(2)
        key, value = item.split("=", 1)
        env[key] = value

    if args.tolerance is not None:
        env["TEFLON_TOLERANCE"] = str(args.tolerance)

    cmd = [args.test_teflon, "run_model", str(model_path)]
    name = opcode_name(args.graph, op)
    outputs = cut_outputs(op, args.include_output)
    log_path = Path(args.output_dir) / f"cut_op{op_index:03d}.log"
    log(f"Testing op {op_index} {name} outputs {outputs}")
    log(f"Command: {' '.join(map(str, cmd))}")
    start = time.monotonic()
    result = subprocess.run(cmd, env=env, capture_output=True, text=True,
                            timeout=args.timeout)
    elapsed = time.monotonic() - start

    output = result.stdout + result.stderr
    with open(log_path, "w", encoding="utf-8") as f:
        f.write(output)

    failed = result_failed(result)
    status = "FAIL" if failed else "PASS"
    summary = summarize_failure(output) if failed else ""
    print(f"{status} op {op_index:3d} {name:14s} outputs {outputs} "
          f"exit {result.returncode} time {elapsed:.1f}s log {log_path}",
          flush=True)
    if summary:
        print(f"     {summary}", flush=True)

    return failed


def linear_search(args, ops):
    failures = []
    total = args.end - args.start
    tested = 0

    log(f"Starting linear search over {total} operations "
        f"[{args.start}, {args.end})")

    for op_index in range(args.start, args.end):
        op = ops[op_index]
        tested += 1
        log(f"[{tested}/{total}] Preparing op {op_index} "
            f"{opcode_name(args.graph, op)}")
        model_path = write_cut_model(args.model, args.graph, op_index,
                                     args.output_dir, args.include_output)
        if model_path is None:
            print(f"SKIP op {op_index:3d} {opcode_name(args.graph, op):14s} "
                  "has no output tensors")
            continue

        failed = run_cut(args, model_path, op_index, op)
        if failed:
            failures.append(op_index)
            if args.stop_after_first:
                break

    return failures


def first_fail_bisect(args, ops):
    low = args.start
    high = args.end
    first = None

    log(f"Starting first-fail bisection over operations "
        f"[{args.start}, {args.end})")

    while low < high:
        mid = (low + high) // 2
        op = ops[mid]
        log(f"Bisect range [{low}, {high}), testing op {mid} "
            f"{opcode_name(args.graph, op)}")
        model_path = write_cut_model(args.model, args.graph, mid,
                                     args.output_dir, args.include_output)
        if model_path is None:
            low = mid + 1
            continue

        failed = run_cut(args, model_path, mid, op)
        if failed:
            first = mid
            high = mid
        else:
            low = mid + 1

    return [] if first is None else [first]


def parse_args():
    parser = argparse.ArgumentParser(
        description="Find failing Teflon intermediate outputs by cutting a "
                    "TFLite model at operation outputs.")
    parser.add_argument("model", help="input .tflite model")
    parser.add_argument("--test-teflon", default="build/src/gallium/targets/"
                        "teflon/test_teflon",
                        help="path to the test_teflon executable")
    parser.add_argument("--schema", help="path to TensorFlow Lite schema.fbs",
                        default="./schema.fbs")
    parser.add_argument("--output-dir", default="teflon-cut-output",
                        help="directory for generated cut models and logs")
    parser.add_argument("--mode", choices=["linear", "first-fail"],
                        default="linear",
                        help="search mode")
    parser.add_argument("--start", type=int, default=0,
                        help="first operation index to test")
    parser.add_argument("--end", type=int,
                        help="one past the last operation index to test")
    parser.add_argument("--stop-after-first", action="store_true",
                        help="stop linear mode after the first failure")
    parser.add_argument("--include-output", type=int, action="append",
                        default=[], help="expose a tensor before the target output")
    parser.add_argument("--tolerance", type=int,
                        help="set TEFLON_TOLERANCE for each run")
    parser.add_argument("--env", action="append", default=[],
                        help="extra environment variable, KEY=VALUE")
    parser.add_argument("--timeout", type=int,
                        help="per-cut timeout in seconds")
    return parser.parse_args()


def main():
    args = parse_args()

    schema = Path(args.schema)
    if not schema.exists():
        print(f"error: '{schema}' was not found", file=sys.stderr)
        return 2

    args.schema = str(schema)
    args.output_dir = str(Path(args.output_dir))
    Path(args.output_dir).mkdir(parents=True, exist_ok=True)

    log(f"Using schema: {schema}")
    log(f"Using test_teflon: {args.test_teflon}")
    log(f"Writing cut models and logs to: {args.output_dir}")
    if args.tolerance is not None:
        log(f"Setting TEFLON_TOLERANCE={args.tolerance}")
    for item in args.env:
        log(f"Setting {item}")
    if args.include_output:
        log("Including outputs: " +
            ", ".join(str(tensor) for tensor in args.include_output))

    log(f"Reading model metadata: {args.model}")
    args.graph = read_model_graph(Path(args.model))
    args.graph["builtin_operator_names"] = \
        parse_builtin_operator_names(args.schema)

    ops = args.graph["operators"]
    args.end = len(ops) if args.end is None else min(args.end, len(ops))
    if args.start < 0 or args.start > args.end:
        print("error: invalid operation range", file=sys.stderr)
        return 2

    log(f"Model has {len(ops)} operations")

    if args.mode == "first-fail":
        failures = first_fail_bisect(args, ops)
    else:
        failures = linear_search(args, ops)

    if failures:
        print("Failing operation indexes: " +
              ", ".join(str(index) for index in failures))
        return 1

    print("No failing operation outputs found.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
