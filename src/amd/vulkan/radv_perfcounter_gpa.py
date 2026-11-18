#!/usr/bin/env python3
# SPDX-License-Identifier: MIT

"""Import the Vulkan derived counters of AMD's GPU Performance API.

GPA (https://github.com/GPUOpen-Tools/gpu_performance_api) defines its public
counters as reverse Polish equations over hardware counters, in
source/codegen/public_counter_definitions_gfx*.txt. This translates the
equations into RADV's perf counter programs and writes
radv_perfcounter_gpa.h, which is checked in:

  radv_perfcounter_gpa.py <path to GPA checkout> radv_perfcounter_gpa.h

The output is formatted with clang-format, so write it in the source tree
for clang-format to find Mesa's .clang-format.

GPA's equations list each instance of a hardware counter on one particular
chip, e.g. the 40 TAs of Strix Halo. Equations that use all instances of a
counter together are translated into operations on the vector of its
instances, so they work on every chip of a generation. Counters that cannot
be translated are skipped, and listed with the reason on stderr.
"""

import argparse
import glob
import os
import re
import subprocess
import sys

# RADV only supports performance queries from GFX10.3.
GENERATIONS = {
    'gfx103': 'GFX10_3',
    'gfx11': 'GFX11',
    'gfx115': 'GFX11_5',
    'gfx12': 'GFX12',
}

# GPA block names and the ac_pc_gpu_block they correspond to. GPA's SQ blocks
# with a shader stage suffix (SQ_CS, SQWGP_PS, ...) count the events of one
# stage, which RADV doesn't support, so they are absent.
BLOCKS = {
    'CB': 'CB',
    'CPF': 'CPF',
    'DB': 'DB',
    'GCEA': 'GCEA',
    'GC_EA_CPWD': 'GCEA_CPWD',
    'GC_EA_SE': 'GCEA_SE',
    'GE': 'GE',
    'GE2_DIST': 'GEDIST',
    'GE2_SE': 'GESE',
    'GE_SE': 'GESE',
    'GL1C': 'GL1C',
    'GL2C': 'GL2C',
    'GRBM': 'GRBM',
    'PA_SC': 'PA_SC',
    'PA_SU': 'PA_SU',
    'SPI': 'SPI',
    'SQ': 'SQ',
    'SQG': 'SQ',
    'SQWGP': 'SQ_WGP',
    'SX': 'SX',
    'TA': 'TA',
    'TCP': 'TCP',
    'TD': 'TD',
}

UNITS = {
    'bytes': 'BYTES',
    'cycles': 'CYCLES',
    'items': 'GENERIC',
    'nanoseconds': 'NANOSECONDS',
    'percentage': 'PERCENTAGE',
}

# Device properties that equations use, and the C expressions for them.
PARAMS = {
    'NUM_CUS': 'NUM_CUS',
    'NUM_SIMDS': 'NUM_SIMDS',
    # The number of clocks the primitive setup unit takes per primitive, which
    # is 1 on every chip from GFX10.3 to GFX12 in AMD's device_info
    # (https://github.com/GPUOpen-Tools/device_info, clocks_per_primitive).
    'SU_CLOCKS_PRIM': '1',
    'TS_FREQ': 'TS_FREQ',
}


def timestamp(name):
    return Node('TIMESTAMP', arg=name)


# GPA's timing pseudo counters, in timestamp ticks. GPA takes the "bottom"
# timestamps once the earlier commands are done, and the "top" start
# timestamp when the CP reaches the sample.
TIMESTAMPS = {
    'GPUTime_Bottom_To_Bottom_Duration': lambda: scalar('SUB', timestamp('END'), timestamp('BOTTOM_START')),
    'GPUTime_Bottom_To_Bottom_Start': lambda: timestamp('BOTTOM_START'),
    'GPUTime_Bottom_To_Bottom_End': lambda: timestamp('END'),
    'GPUTime_Top_To_Bottom_Duration': lambda: scalar('SUB', timestamp('END'), timestamp('TOP_START')),
    'GPUTime_Top_To_Bottom_Start': lambda: timestamp('TOP_START'),
    'GPUTime_Top_To_Bottom_End': lambda: timestamp('END'),
}

MAX_STACK = 8


class Unsupported(Exception):
    pass


def parse_definitions(path, tag):
    """Returns the counters with a section for the API tag."""
    counters = []
    counter = None
    section = None
    for line in open(path):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        # GPA spells this "Name=" in a few places.
        if line.lower().startswith('name='):
            counter = {'name': line[5:], 'sections': []}
            counters.append(counter)
            section = None
        elif line.startswith('['):
            if section is None or section['hw'] or 'eqn' in section:
                section = {'tags': [], 'hw': []}
                counter['sections'].append(section)
            section['tags'].append(line.strip('[]'))
        elif re.match(r'^[a-z]+=', line):
            key, value = line.split('=', 1)
            if key == 'eqn':
                section['eqn'] = value
            else:
                counter[key] = value
        else:
            section['hw'].append(line)

    result = []
    for counter in counters:
        for section in counter['sections']:
            if tag in section['tags']:
                result.append(dict(counter, hw=section['hw'], eqn=section['eqn']))
    return result


def parse_hw_counters(gpa, gen):
    """Returns a dict from GPA hardware counter names to (block, selector)."""
    counters = {}
    pattern = os.path.join(gpa, 'source/auto_generated/gpu_perf_api_counter_generator',
                           f'gpa_hw_counter_{gen}_*.cc')
    for path in glob.glob(pattern):
        for sel, name, block in re.findall(r'GpaHardwareCounterDesc\{(\d+), "(\w+)", "(\w+)"',
                                           open(path).read()):
            counters[name] = (re.sub(r'\d+$', '', block), int(sel))
    return counters


def parse_uuids(gpa, gen):
    path = os.path.join(gpa, 'source/auto_generated/gpu_perf_api_counter_generator',
                        f'public_counter_definitions_vk_{gen}.cc')
    return dict(re.findall(r'DefineDerivedCounter\("(\w+)",.*?"([0-9a-f-]{36})"\);',
                           open(path).read(), re.S))


class Reg:
    """A hardware counter with all its instances."""

    def __init__(self, block, sel, num_instances):
        self.block = block
        self.sel = sel
        self.width = num_instances

    def ctr(self):
        return f'CTR({self.block}, 0x{self.sel:x})'


class Node:
    def __init__(self, op, operands=(), arg=None, width=1):
        self.op = op
        self.operands = list(operands)
        self.arg = arg
        self.width = width


def scalar(op, *operands):
    return Node(op, operands)


def elementwise(op, *operands):
    widths = {o.width for o in operands} - {1}
    if len(widths) > 1:
        raise Unsupported(f'{op} of vectors of different widths')
    return Node(op, operands, width=widths.pop() if widths else 1)


def reduce(op, node):
    if node.width == 1:
        return node
    if node.op == 'INST' and op == 'REDUCE_SUM':
        return Node('SUM', arg=node.arg)
    return Node(op, [node])


def reg_node(reg):
    if reg.width == 1:
        return Node('SUM', arg=reg)
    return Node('INST', arg=reg, width=reg.width)


def parse_hw_list(hw_lines, hw_counters):
    """Expands the hardware counter list of a counter.

    Returns a list with an entry per GPA counter index, (reg, instance), and a
    dict from the names in the equation to their indices. For the timing pseudo
    counters, reg is a function returning their node instead.
    """
    entries = []
    names = {}
    for line in hw_lines:
        if line in TIMESTAMPS:
            names[line] = [len(entries)]
            entries.append((TIMESTAMPS[line], 0))
            continue

        m = re.fullmatch(r'(\w*\*\w*)\[(\d+)\.\.(\d+)\]', line)
        if m:
            base, first, last = m.group(1), int(m.group(2)), int(m.group(3))
            instances = range(first, last + 1)
        elif '*' not in line:
            base, instances = line, [None]
        else:
            raise Unsupported(f'hardware counter {line}')

        regs = set()
        for i in instances:
            name = base if i is None else base.replace('*', str(i))
            if name not in hw_counters:
                raise Unsupported(f'unknown hardware counter {name}')
            gpa_block, sel = hw_counters[name]
            if gpa_block not in BLOCKS:
                raise Unsupported(f'block {gpa_block}')
            regs.add((BLOCKS[gpa_block], sel))
        if len(regs) != 1:
            raise Unsupported(f'{line} has different selectors')

        # A range lists every instance on the chip the definitions are for,
        # which can have fewer than the largest chip of the generation that
        # the hardware counter tables cover.
        if m and first != 0:
            raise Unsupported(f'{line} does not start at the first instance')
        num_instances = len(instances)

        reg = Reg(*regs.pop(), num_instances)
        names[base] = list(range(len(entries), len(entries) + len(instances)))
        for i, _ in enumerate(instances):
            entries.append((reg, i))
    return entries, names


class Translator:
    """Runs a GPA equation on a stack of symbolic values.

    GPA's stack holds one number per element. Each element here is a pair of a
    node and the index of the element in the node, so that the operations of
    GPA, which take a number of elements, can be matched with operations on
    whole vectors.
    """

    def __init__(self, entries, names):
        self.entries = entries
        self.names = names
        self.stack = []

    def push(self, node):
        for i in range(node.width):
            self.stack.append((node, i))

    def pop_elements(self, count):
        if len(self.stack) < count:
            raise Unsupported('stack underflow')
        elements = self.stack[len(self.stack) - count:]
        del self.stack[len(self.stack) - count:]
        return elements

    def pop_values(self, count):
        """Pops count elements and returns them as a list of whole values."""
        elements = self.pop_elements(count)
        values = []
        i = 0
        while i < len(elements):
            node, index = elements[i]
            if index != 0 or elements[i:i + node.width] != [(node, j) for j in range(node.width)]:
                raise Unsupported('operation on part of a vector')
            values.append(node)
            i += node.width
        return values

    def pop_vector(self, count):
        values = self.pop_values(count)
        if len(values) != 1:
            raise Unsupported(f'vector operation on {len(values)} values')
        return values[0]

    def pop_scalar(self):
        return self.pop_vector(1)

    def push_index(self, index):
        # The elements of all the instances of a counter are one vector.
        reg, instance = self.entries[index]
        first_index = index - instance
        if first_index not in self.vectors:
            self.vectors[first_index] = reg_node(reg) if isinstance(reg, Reg) else reg()
        self.stack.append((self.vectors[first_index], instance))

    def run(self, eqn):
        self.vectors = {}
        for token in eqn.split(','):
            m = re.fullmatch(r'(\d+)\.\.(\d+)', token)
            if m:
                for i in range(int(m.group(1)), int(m.group(2)) + 1):
                    self.push_index(i)
                continue
            if re.fullmatch(r'\d+', token):
                self.push_index(int(token))
                continue
            if token in self.names:
                for i in self.names[token]:
                    self.push_index(i)
                continue
            m = re.fullmatch(r'\((\d+)\)', token)
            if m:
                self.push(Node('CONST', arg=int(m.group(1))))
                continue
            if token in PARAMS:
                self.push(Node('CONST', arg=PARAMS[token]))
                continue
            self.op(token)

        if len(self.stack) != 1:
            raise Unsupported('the result is not a scalar')
        return self.stack[0][0]

    def op(self, token):
        m = re.fullmatch(r'([a-z]+?)(\d*)', token)
        if token in ('+', '-', '*', '/'):
            b = self.pop_scalar()
            a = self.pop_scalar()
            self.push(scalar({'+': 'ADD', '-': 'SUB', '*': 'MUL', '/': 'DIV'}[token], a, b))
        elif m and m.group(1) in ('sum', 'max', 'min'):
            count = int(m.group(2) or 2)
            values = self.pop_values(count)
            if m.group(1) == 'sum':
                reduced = [reduce('REDUCE_SUM', v) for v in values]
                binary = 'ADD'
            elif m.group(1) == 'max':
                reduced = [reduce('REDUCE_MAX', v) for v in values]
                binary = 'MAX'
            else:
                if any(v.width > 1 for v in values):
                    raise Unsupported('min of a vector')
                reduced = values
                binary = 'MIN'
            result = reduced[0]
            for v in reduced[1:]:
                result = scalar(binary, result, v)
            self.push(result)
        elif token == 'ifnotzero':
            cond = self.pop_scalar()
            true = self.pop_scalar()
            false = self.pop_scalar()
            self.push(scalar('IFNZ', false, true, cond))
        elif m and m.group(1) in ('vecsum', 'vecsub', 'vecdiv'):
            count = int(m.group(2))
            b = self.pop_vector(count)
            a = self.pop_vector(count)
            self.push(elementwise({'vecsum': 'ADD', 'vecsub': 'SUB', 'vecdiv': 'DIV'}[m.group(1)], a, b))
        elif m and m.group(1) == 'scalarmul':
            v = self.pop_vector(int(m.group(2)))
            s = self.pop_scalar()
            self.push(elementwise('MUL', s, v))
        elif m and m.group(1) == 'scalardiv':
            s = self.pop_scalar()
            v = self.pop_vector(int(m.group(2)))
            self.push(elementwise('DIV', v, s))
        elif m and m.group(1) == 'comparemax':
            # The maximum of the values whose condition is not zero. The
            # values are counter changes, so never negative, and selecting zero
            # for the others gives the same result.
            count = int(m.group(2))
            cond = self.pop_vector(count)
            values = self.pop_vector(count)
            selected = elementwise('IFNZ', Node('CONST', arg=0), values, cond)
            self.push(reduce('REDUCE_MAX', selected))
        else:
            raise Unsupported(f'operation {token}')


def emit(node, out):
    """Emits the program of node in post order, returning its stack depth."""
    depth = 0
    for i, operand in enumerate(node.operands):
        depth = max(depth, i + emit(operand, out))
    if node.op in ('SUM', 'INST'):
        out.append(f'PC_{node.op}({node.arg.ctr()})')
    elif node.op in ('CONST', 'TIMESTAMP'):
        out.append(f'PC_{node.op}({node.arg})')
    else:
        out.append(f'PC_{node.op}')
    return max(depth, 1)


def translate(counter, hw_counters):
    entries, names = parse_hw_list(counter['hw'], hw_counters)
    root = Translator(entries, names).run(counter['eqn'])
    insns = []
    if emit(root, insns) > MAX_STACK:
        raise Unsupported('too deep')
    return insns


def c_string(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('gpa', help='path to a checkout of the GPU Performance API')
    parser.add_argument('output', help='the header to write')
    args = parser.parse_args()

    commit = subprocess.run(['git', '-C', args.gpa, 'rev-parse', 'HEAD'], capture_output=True, text=True,
                            check=True).stdout.strip()

    out = []
    out.append(f'''/*
 * Copyright Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 *
 * Generated by radv_perfcounter_gpa.py from the counter definitions of the
 * GPU Performance API, commit {commit}. Do not edit.
 */
''')

    for gen, gfx_level in GENERATIONS.items():
        definitions = os.path.join(args.gpa, 'source/codegen', f'public_counter_definitions_{gen}.txt')
        hw_counters = parse_hw_counters(args.gpa, gen)
        uuids = parse_uuids(args.gpa, gen)

        out.append('static void')
        out.append(f'radv_query_gpa_perfcounter_descs_{gen}(const struct radv_physical_device *pdev, '
                   'struct radv_pc_desc_builder *b)')
        out.append('{')
        num_translated = 0
        counters = parse_definitions(definitions, 'VK' + gen[0].upper() + gen[1:])
        for counter in counters:
            try:
                if counter['usage'].lower() not in UNITS:
                    raise Unsupported(f'usage {counter["usage"]}')
                insns = translate(counter, hw_counters)
            except Unsupported as e:
                print(f'{gen}: skipping {counter["name"]}: {e}', file=sys.stderr)
                continue

            m = re.fullmatch(r'#(\w+)#(.*)', counter['desc'])
            category, description = m.group(1), m.group(2)
            uuid = ''.join(f'\\x{b}' for b in re.findall('..', uuids[counter['name']].replace('-', '')))
            out.append(f'   ADD_GPA_PC({UNITS[counter["usage"].lower()]}, {c_string(counter["name"])}, '
                       f'{c_string(category)},')
            out.append(f'              {c_string(description)},')
            out.append(f'              "{uuid}",')
            out.append(f'              {", ".join(insns)});')
            num_translated += 1
        out.append('}')
        out.append('')
        print(f'{gen}: translated {num_translated} of {len(counters)} counters', file=sys.stderr)

    out.append('static void')
    out.append('radv_query_gpa_perfcounter_descs(const struct radv_physical_device *pdev, '
               'struct radv_pc_desc_builder *b)')
    out.append('{')
    out.append('   switch (pdev->info.gfx_level) {')
    for gen, gfx_level in GENERATIONS.items():
        out.append(f'   case {gfx_level}:')
        out.append(f'      radv_query_gpa_perfcounter_descs_{gen}(pdev, b);')
        out.append('      break;')
    out.append('   default:')
    out.append('      break;')
    out.append('   }')
    out.append('}')

    text = '\n'.join(out) + '\n'
    try:
        text = subprocess.run(['clang-format', f'--assume-filename={args.output}'], input=text,
                              capture_output=True, text=True, check=True).stdout
    except FileNotFoundError:
        print('clang-format not found, the output is not formatted', file=sys.stderr)

    with open(args.output, 'w') as f:
        f.write(text)


if __name__ == '__main__':
    main()
