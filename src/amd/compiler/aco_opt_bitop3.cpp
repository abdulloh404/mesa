/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "aco_ir.h"

#include <optional>
#include <vector>

/*
 * Fuses single-use trees of bitwise VALU instructions (v_and/v_or/v_xor/v_not/
 * v_xnor and the three-source v_and_or/v_or3/v_xor3/v_bfi) that depend on at
 * most three distinct leaves into a single v_bitop3_b32 (gfx13+).
 *
 * v_bitop3_b32 evaluates an arbitrary boolean function of three inputs via an
 * 8-bit truth table, applied per bit. The table index is i = (s0<<2)|(s1<<1)|s2
 * (src0 is the MSB), so the base "select sN" tables are:
 *   src0 -> 0xF0, src1 -> 0xCC, src2 -> 0xAA
 * and combining them with the matching boolean operator yields the table for the
 * whole sub-DAG (e.g. AND=0x88, OR=0xEE, XOR=0x66).
 *
 * Algorithm (per block, roots walked bottom-up so the largest tree at each
 * instruction is tried first):
 *   1. Take each unfused bitwise instruction as a root and recursively walk its
 *      operands, accumulating distinct leaves and an 8-bit truth table.
 *   2. An operand defined by a single-use bitwise instruction is absorbed into
 *      the tree (its op combines the children's tables); anything else (vgpr,
 *      sgpr, const, multi-use) becomes a leaf taking one of src0/src1/src2.
 *   3. If a sub-tree would overflow the leaf or const-bus budget, roll it back
 *      and demote it to a single leaf. If an operand doesn't fit even as a
 *      leaf, retry its parent with earlier expanded operands kept as leaves.
 *   4. On success (table fits, >=1 child absorbed) rewrite the root in place as
 *      v_bitop3_b32 over the leaves, drop the absorbed children's uses, and
 *      compact the block, removing the now-dead children.
 *
 * Known missed opportunities (deliberate, for simplicity):
 *  - Single-use only: a child is absorbed only when uses==1, so a bitwise
 *    sub-expression that is CSE'd and read more than once is never folded, even
 *    when every reader sits inside one cone (e.g. t=a&b feeding both sides of
 *    t^(t|c) stays a separate v_and). Absorbing it would duplicate the
 *    computation into each parent; we leave that trade-off to the scheduler/RA
 *    and keep the shared temp.
 *  - Block-local only: defs is rebuilt per block, so a node defined in another
 *    block (e.g. across an if) is treated as an opaque leaf and never absorbed,
 *    even if it is single-use. A cross-block walk would catch these.
 *  - No >3-leaf partitioning: a tree over more than three distinct leaves is not
 *    split into several cooperating v_bitop3_b32; the overflowing sub-tree is
 *    just demoted back to a kept instruction.
 */

namespace aco {
namespace {

constexpr uint8_t base_mask[3] = {0xf0, 0xcc, 0xaa};

bool
is_node(const Instruction* instr)
{
   switch (instr->opcode) {
   case aco_opcode::v_not_b32:
   case aco_opcode::v_and_b32:
   case aco_opcode::v_or_b32:
   case aco_opcode::v_xor_b32:
   case aco_opcode::v_xnor_b32:
   case aco_opcode::v_and_or_b32:
   case aco_opcode::v_or3_b32:
   case aco_opcode::v_xor3_b32:
   case aco_opcode::v_bfi_b32: return !instr->usesModifiers();
   default: return false;
   }
}

uint8_t
combine(aco_opcode opcode, const uint8_t* src)
{
   uint8_t a = src[0], b = src[1], c = src[2];
   switch (opcode) {
   case aco_opcode::v_not_b32: return (uint8_t)~a;
   case aco_opcode::v_and_b32: return (uint8_t)(a & b);
   case aco_opcode::v_or_b32: return (uint8_t)(a | b);
   case aco_opcode::v_xor_b32: return (uint8_t)(a ^ b);
   case aco_opcode::v_xnor_b32: return (uint8_t)(~(a ^ b));
   case aco_opcode::v_and_or_b32: return (uint8_t)((a & b) | c);
   case aco_opcode::v_or3_b32: return (uint8_t)(a | b | c);
   case aco_opcode::v_xor3_b32: return (uint8_t)(a ^ b ^ c);
   case aco_opcode::v_bfi_b32: return (uint8_t)((a & b) | (~a & c));
   default: UNREACHABLE("not a bitwise node");
   }
}

bool
leaf_matches(const Operand& a, const Operand& b)
{
   if (a.isConstant() && b.isConstant())
      return a.constantValue() == b.constantValue();
   if (a.isTemp() && b.isTemp())
      return a.tempId() == b.tempId();
   return false;
}

struct tree_builder {
   const std::vector<uint16_t>& uses;
   const std::vector<Instruction*>& defs; /* tempId -> defining instr in this block (or null) */
   uint32_t all_ones; /* bit mask of the root's result width; constants are folded modulo it */
   std::vector<Operand> leaves;
   std::vector<Instruction*> absorbed;
   unsigned retries = 64; /* bounds the backtracking in eval_node() */

   tree_builder(const std::vector<uint16_t>& uses_, const std::vector<Instruction*>& defs_,
                uint32_t all_ones_)
       : uses(uses_), defs(defs_), all_ones(all_ones_)
   {}

   /* The fused VOP3 reads at most two values off the constant bus: each distinct
    * SGPR and a literal occupy a slot, while inline constants and VGPRs are
    * free. The hardware also encodes only one literal, and identical literals
    * dedupe to a single leaf, so more than one literal leaf cannot be expressed.
    */
   bool would_overflow_budget(const Operand& add) const
   {
      unsigned num_const_bus = 0;
      unsigned num_literal = 0;
      auto count = [&](const Operand& l) {
         if (l.isLiteral())
            num_literal++;
         else if (l.isOfType(RegType::sgpr))
            num_const_bus++;
      };
      for (const Operand& l : leaves)
         count(l);
      count(add);
      return num_literal > 1 || num_const_bus + num_literal > 2;
   }

   /* Truth table for using op directly as a source leaf, or nullopt if there is
    * no free slot or the const-bus budget would be exceeded.
    */
   std::optional<uint8_t> leaf_bits(const Operand& op)
   {
      for (unsigned i = 0; i < leaves.size(); i++) {
         if (leaf_matches(leaves[i], op))
            return base_mask[i];
      }
      if (leaves.size() == 3 || would_overflow_budget(op))
         return std::nullopt;
      leaves.push_back(op);
      return base_mask[leaves.size() - 1];
   }

   Instruction* absorbable_def(const Operand& op)
   {
      if (!op.isTemp())
         return NULL;
      Instruction* def = defs[op.tempId()];
      if (!def || uses[op.tempId()] != 1 || !is_node(def))
         return NULL;
      return def;
   }

   std::optional<uint8_t> eval(const Operand& op, bool expand)
   {
      if (op.isConstant()) {
         /* Bits above the result width are don't-care, so fold modulo all_ones:
          * a constant that is uniform within the width (all-zero or all-one)
          * collapses into the truth table for any of the 8/16/32-bit roots.
          */
         uint32_t v = op.constantValue() & all_ones;
         if (v == 0)
            return (uint8_t)0x00;
         if (v == all_ones)
            return (uint8_t)0xff;
         /* Any other constant varies bit-to-bit, so it cannot fold into the
          * truth table and instead occupies a source slot like a temp.
          */
         return leaf_bits(op);
      }

      /* Try to expand a single-use bitwise child into the tree. If the expansion
       * overflows the leaf or const-bus budget, treat the whole sub-expression
       * as one (free VGPR) leaf -- demote-on-overflow.
       */
      if (Instruction* def = expand ? absorbable_def(op) : NULL) {
         if (std::optional<uint8_t> t = eval_node(def)) {
            absorbed.push_back(def);
            return t;
         }
      }
      return leaf_bits(op);
   }

   std::optional<uint8_t> eval_node(Instruction* n)
   {
      /* Operands are evaluated in order, so an expanded operand may take the
       * source slots a later one needs. On failure, retry with some earlier
       * operands kept as leaves. Each mask lists the operands to keep, fewest
       * first and later operands first; the last operand never needs keeping
       * because eval() already falls back to a leaf for it.
       */
      static const uint8_t keep_masks[] = {0x0, 0x2, 0x1, 0x3};
      unsigned num_ops = n->operands.size();
      size_t leaf_mark = leaves.size();
      size_t absorbed_mark = absorbed.size();

      for (uint8_t keep : keep_masks) {
         if (keep >> (num_ops - 1))
            continue;

         /* Keeping an operand that can't be expanded would repeat an attempt. */
         bool redundant = false;
         u_foreach_bit (i, keep)
            redundant |= !absorbable_def(n->operands[i]);
         if (redundant)
            continue;

         if (keep) {
            if (!retries)
               break;
            retries--;
         }

         leaves.resize(leaf_mark);
         absorbed.resize(absorbed_mark);

         uint8_t src[3] = {0, 0, 0};
         unsigned i;
         for (i = 0; i < num_ops; i++) {
            std::optional<uint8_t> t = eval(n->operands[i], !(keep & BITFIELD_BIT(i)));
            if (!t)
               break;
            src[i] = *t;
         }
         if (i == num_ops)
            return combine(n->opcode, src);
      }

      leaves.resize(leaf_mark);
      absorbed.resize(absorbed_mark);
      return std::nullopt;
   }
};

void
optimize_block(Program* program, Block& block, std::vector<uint16_t>& uses)
{
   std::vector<Instruction*> defs(program->peekAllocationId(), NULL);
   for (aco_ptr<Instruction>& instr : block.instructions) {
      for (const Definition& def : instr->definitions) {
         if (def.isTemp())
            defs[def.tempId()] = instr.get();
      }
   }

   bool fused = false;
   for (auto it = block.instructions.rbegin(); it != block.instructions.rend(); ++it) {
      Instruction* root = it->get();

      /* Already absorbed by a lower root (its use fell to zero); skip so we
       * don't re-fuse a dead node and wrongly drop its grandchildren.
       */
      if (is_dead(uses, root))
         continue;

      if (is_node(root)) {
         uint32_t all_ones = BITFIELD_MASK(root->definitions[0].bytes() * 8);
         tree_builder tb(uses, defs, all_ones);
         std::optional<uint8_t> table = tb.eval_node(root);

         /* The leaf and const-bus budgets are enforced while building, so a
          * successful result already fits; require at least one absorbed child
          * so the rewrite actually removes an instruction.
          */
         if (table && !tb.absorbed.empty() && !tb.leaves.empty()) {
            aco_ptr<Instruction> bitop3{
               create_instruction(aco_opcode::v_bitop3_b32, Format::VOP3, 3, 1)};
            bitop3->definitions[0] = root->definitions[0];
            for (unsigned i = 0; i < 3; i++)
               bitop3->operands[i] = i < tb.leaves.size() ? tb.leaves[i] : tb.leaves[0];
            bitop3->valu().bitop3 = *table;

            for (Instruction* child : tb.absorbed)
               uses[child->definitions[0].tempId()]--;

            *it = std::move(bitop3);
            fused = true;
         }
      }
   }

   /* Nothing fused means nothing went dead, so the block is already final. */
   if (!fused)
      return;

   /* Drop the absorbed children, now that their uses have fallen to zero. */
   std::vector<aco_ptr<Instruction>> new_instructions;
   new_instructions.reserve(block.instructions.size());
   for (aco_ptr<Instruction>& instr : block.instructions) {
      if (!is_dead(uses, instr.get()))
         new_instructions.emplace_back(std::move(instr));
   }
   block.instructions = std::move(new_instructions);
}

} /* end namespace */

void
opt_bitop3(Program* program)
{
   std::vector<uint16_t> uses = dead_code_analysis(program);

   for (Block& block : program->blocks)
      optimize_block(program, block, uses);
}

} // namespace aco
