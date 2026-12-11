AMD IB Comparison Tool
======================

Overview
--------

The AMD IB Comparison tool (``amd-ib-comp.py``) is a graphical tool for
comparing instruction buffer (IB) files from two GPU runs side-by-side.

Its main purpose is to identify differences in register settings for
draw/dispatch commands between two GPU execution traces.

Quick Start
-----------

Save GPU IB dump to *.ib file by the following methods:

- Use AMD_DEBUG=ib when running OpenGL applications
- Use RADV_DEBUG=dumpibs when running Vulkan applications
- Use ac_ib_parser to dump saved binary IB files to text format

Run the tool::

    python3 src/tool/amd_ib_comp.py

Compare two IB files:

- Click **File → Open IB1** and select first file
- Click **File → Open IB2** and select second file
- Select one Draw command from each IB
- Click **Compare Draws** to see differences

Important Notes on Display Order
---------------------------------

The tool reorganizes commands for better readability.
Please note the following behaviors:

**Register Setup Commands Are Reorganized**

Register setup commands (e.g., SET_CONTEXT_REG, SET_SH_REG)
are not displayed in their original order.
Instead, they are:

- Sorted by register name alphabetically
- Grouped with the nearest following draw or dispatch command
- Collapsed into tree nodes for cleaner display

**Register Assignment Rules**

Registers are assigned to draw/dispatch commands based on type:

- **Graphics registers** (CONTEXT_REG, etc.)
  → Grouped with the nearest **DRAW** command
  
- **Compute registers** (COMPUTE_*, etc.)
  → Grouped with the nearest **DISPATCH** command

This means register setup commands may appear in a different order
than they actually appear in the IB file.

**Other Commands Preserve Order**

Non-register commands (EVENT_WRITE, DMA_DATA, etc.)
maintain their original relative order in the display.

**Orphaned Register Commands Are Discarded**

Register setup commands that appear at the end of an IB
without a following draw or dispatch command will be discarded
and not displayed in the tree view.

This is by design - since register state only matters when
it affects a subsequent draw or dispatch, trailing registers
with no corresponding command have no impact on execution.

**Cross-Draw Register State Tracking**

When comparing two draws/dispatches, the tool correctly
considers register state from previous commands.
Register settings from earlier draws/dispatches
may affect subsequent command behavior,
and this is taken into account during analysis.

TODO
----

- Currently only support GFX and Compute IBs, support other IB types like SDMA and Video.
- Support nested IBs.
