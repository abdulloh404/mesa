// Copyright © 2026 Collabora, Ltd.
// SPDX-License-Identifier: MIT

extern crate kraid_proc;

use std::env;

fn main() {
    let args: Vec<_> = env::args().skip(1).collect();

    let ts = kraid_proc::isa::encoder::gen_encoder(&args, 9..16).unwrap();
    println!("{ts}");

    let ts = kraid_proc::isa::decoder::gen_decoder(&args, 9..16).unwrap();
    println!("{ts}");
}
