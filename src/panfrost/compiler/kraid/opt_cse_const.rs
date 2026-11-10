// Copyright © 2026 Amazon.com, Inc. or its affiliates.
// SPDX-License-Identifier: MIT

use std::collections::hash_map;

use rustc_hash::FxHashMap;

use crate::ir::*;
use crate::ops::OpCopy;
use crate::spill::RematValue;

/// Performs CSE for constant values (aka constant gathering) using a single
/// value -> SSA scoped hashmap.  To keep the entries up to date with the scope,
/// we keep a stack of (block_idx, remat entry).  When we exit the dominator
/// subtree we can clean-up every rematerialization introduced by that block.
///
/// Complexity: O(B log B) (dominance block sorting) +
///             O(~I) (we perform 1 hash lookup + 1 stack pop for each remat
///                    instruction we visit)
///
/// RA cannot rematerialize yet, so mixing 64-bit and 32-bit SSAs would result
/// in a lot of copies, let's keep them separate
/// TODO: clean this up once RA learns const remat (issue 17090)
#[derive(Default)]
struct CseAnalysis {
    entries: FxHashMap<RematValue, SSAValue>,
    stack: Vec<(usize, RematValue)>,

    entries64: FxHashMap<[RematValue; 2], SSARef>,
    stack64: Vec<(usize, [RematValue; 2])>,

    translation: FxHashMap<u32, SSAValue>,
}

impl CseAnalysis {
    fn visit_instr(&mut self, block_idx: usize, op: &OpCopy) {
        let mut it = RematValue::from_copy(op);
        match (it.next(), it.next()) {
            (Some((_, lo)), Some((_, hi))) => {
                let remat = [lo, hi];
                debug_assert_eq!(op.dst.dst_ref.bytes_written(), 8);
                let dst = op.dst.dst_ref.as_ssa().unwrap();
                match self.entries64.entry(remat) {
                    hash_map::Entry::Occupied(entry) => {
                        let rep = entry.get();
                        for (u, r) in dst.iter().zip(rep.iter()) {
                            self.translation.insert(u.idx(), *r);
                        }
                    }
                    hash_map::Entry::Vacant(entry) => {
                        entry.insert(dst.clone());
                        self.stack64.push((block_idx, remat));
                    }
                }
            }
            (Some((ssa, remat)), None) => {
                debug_assert!(op.dst.dst_ref.bytes_written() <= 4);

                match self.entries.entry(remat) {
                    hash_map::Entry::Occupied(entry) => {
                        let rep = *entry.get();
                        debug_assert_eq!(rep.bits(), ssa.bits());
                        self.translation.insert(ssa.idx(), rep);
                    }
                    hash_map::Entry::Vacant(entry) => {
                        entry.insert(ssa);
                        self.stack.push((block_idx, remat));
                    }
                }
            }
            _ => (),
        }
    }

    fn cleanup_out_of_scope_entries(&mut self, fun: &Function, b_idx: usize) {
        while self
            .stack
            .last()
            .is_some_and(|(idx, _)| !fun.blocks.dominates(*idx, b_idx))
        {
            let (_, entry) = self.stack.pop().unwrap();
            self.entries.remove(&entry);
        }

        while self
            .stack64
            .last()
            .is_some_and(|(idx, _)| !fun.blocks.dominates(*idx, b_idx))
        {
            let (_, entry) = self.stack64.pop().unwrap();
            self.entries64.remove(&entry);
        }
    }

    fn analyze(fun: &Function) -> FxHashMap<u32, SSAValue> {
        let mut ctx = CseAnalysis::default();

        // Kraid keeps the CFG in NIR order, but we need to walk the dominance
        // tree, so sort it on the side.  Use unstable sort since idx are unique
        let mut visit_order: Vec<usize> = (0..fun.blocks.len()).collect();
        visit_order
            .sort_unstable_by_key(|idx| fun.blocks.dom_dfs_pre_index(*idx));

        for block_idx in visit_order {
            ctx.cleanup_out_of_scope_entries(fun, block_idx);

            for instr in &fun.blocks[block_idx].instrs {
                if let Op::Copy(op) = &instr.op {
                    ctx.visit_instr(block_idx, op);
                }
            }
        }

        ctx.translation
    }
}

impl Function {
    pub fn opt_cse_const(&mut self) {
        let translation = CseAnalysis::analyze(self);

        if translation.is_empty() {
            return;
        }

        for block in self.blocks.iter_mut() {
            for instr in block.instrs.iter_mut() {
                for ssa in instr.iter_ssa_uses_mut() {
                    if let Some(repl) = translation.get(&ssa.idx()) {
                        *ssa = *repl;
                    }
                }
            }
        }
    }
}

impl Shader<'_> {
    /// Common Subexpression Elimination (CSE) for Rematerializable values
    ///
    /// Replace SSA with another SSA that dominates it, let the spiller and RA
    /// clean them up when they are not needed.  This does not deal with
    /// arbitrary expressions as those should be lowered in NIR.
    pub fn opt_cse_const(&mut self) {
        for f in self.functions.iter_mut() {
            f.opt_cse_const();
        }
    }
}
