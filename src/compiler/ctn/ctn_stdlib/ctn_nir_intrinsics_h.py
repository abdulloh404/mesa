
template = """\
/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _CTN_INTRIN_HELPERS_
#define _CTN_INTRIN_HELPERS_

<%
intr_opcode_names = sorted(INTR_OPCODES)
alu_opcode_names = sorted(OPCODES.keys())

def intr_return(opcode):
    if opcode.has_dest:
        return "__any"
    else:
        return "void"

def alu_param_list(opcode):
    list = ""
    for i in range(opcode.num_inputs):
        if i > 0:
            list += ", "
        list += "__any src" + str(i)
    return list

def intr_param_list(opcode):
    list = ""
    for i in range(opcode.num_srcs):
        if i > 0:
            list += ", "
        list += "__any src" + str(i)
    for i in range(len(opcode.indices)):
        if i > 0 or opcode.num_srcs > 0:
            list += ", "
        list += "unsigned " + opcode.indices[i].name
    return list
%>

#include "nir_defines.h"
#include "nir_intrinsics.h"
#include "nir_opcodes.h"
#include "shader_enums.h"

% for name, opcode in sorted(INTR_OPCODES.items()):
<%
# don't generate printf intrinsics, ctn has a keyword for them
%>
% if 'printf' not in name:
__attribute__((__nir_intrinsic(nir_intrinsic_${name}))) ${intr_return(opcode)} ${name}(${intr_param_list(opcode)});
% endif
% endfor

% for name, opcode in sorted(OPCODES.items()):
<%
# don't generate printf intrinsics, ctn has a keyword for them
%>
% if 'printf' not in name:
__attribute__((__nir_alu(nir_op_${name}))) __any op_${name}(${alu_param_list(opcode)});
% endif
% endfor

#endif /* _NIR_INTRINSICS_ */
"""

from nir_intrinsics import INTR_OPCODES, INTR_INDICES
from nir_opcodes import opcodes
from mako.template import Template
import argparse
import os

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out', required=True,
                        help='Output H file')

    args = parser.parse_args()

    with open(args.out, 'w', encoding='utf-8') as f:
        f.write(Template(template).render(INTR_OPCODES=INTR_OPCODES, INTR_INDICES=INTR_INDICES,
                                          OPCODES=opcodes))

if __name__ == '__main__':
    main()
