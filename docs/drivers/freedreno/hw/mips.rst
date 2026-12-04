3D Mip Layout
=============

For ease of understanding, the document is written such that the VkImageView
covers the whole chain. In actuality the view can be created starting from any
baseMipLevel, so what this document refers to as level 0 is actually level
baseMipLevel of the image.

This document only covers 3D mipmapped images. Other images such as cube and 2D
arrayed images might use some of the same registers, but work differently.

UBWC is not covered here, as it's not currently enabled for 3D mips.

Structure
---------

The 3D image is structured mip level first, where level 0 has all depth slices.
As the level increases, each dimension (width, height, depth) is halved. At each
level we have half the slices, width and height. The depth stops halving once
only one slice remains. The width and height stop halving once they reach one
texel.

.. code-block:: text

   view ─┬─ mip level 0 ─┬─ slice 0
         │               ├─ slice 1
         │               ┊
         │               └─ slice D
         │
         ├─ mip level 1 ─┬─ slice 0
         │               ├─ slice 1
         │               ┊
         │               └─ slice D/2
         ┊
         └─ mip level L ─┬─ slice 0
                         ┊
                         └─ slice D/L

The dimensions halve, but the memory might not necessarily halve per level.

Hardware Interface
------------------

- ``WIDTH``, ``HEIGHT``, ``DEPTH``, and ``MIPLVLS`` (4 bits, so max 16 levels)
  specify the geometry.
- ``PITCH``: row stride of slice 0 at mip level 0.
- ``PITCHALIGN``: specifies a lower bound on the row stride for the derived
  levels (i.e. it's unused for level 0), so
  ``pitch[l] = align(PITCH >> l, 64 << PITCHALIGN)``. For tiled levels, this
  will be overridden if it's lower than the tiling granularity [1]_.
- ``ARRAY_PITCH``: size of a slice at mip level 0.
- ``MIN_LAYERSZ``: lower bound for the slice size (in 4 KiB units).
- ``TILE_MODE``: indicates that view starts off as linear or tiled.
- ``TILE_ALL``: forces all levels to be tiled.

Some of these are named differently on A8XX+.

.. [1] Tiling granularity is generally 256 bytes, except for cpp 1 and R8G8
   formats which are 128 bytes granular.

Tile Mode
---------

For a linear ``TILE_MODE`` all levels are linear. For a tiled ``TILE_MODE`` the
hardware starts off with tiled levels and switches to linear when the width
falls below 16 texels (with supports_linear_mipmap_threshold_in_blocks the
limit is 16 blocks instead). If the view starts below the threshold, the
hardware will use linear regardless of what ``TILE_MODE`` indicates.

The automatic switch to linear is useful as with smaller sizes, tiling wastes
more memory and it might not provide any performance improvement over linear.

=======================  ================================  ============================
Requirement              Tiled                             Linear
=======================  ================================  ============================
Min row pitch floor      256 B, 128 B for cpp 1/r8g8       64 B
Row alignment            16, 32 for cpp 1 and r8g8         rows as-is
Last-level padding       ``align(rows, 4)`` no-op, rows     ``align(rows, 4)`` -- real
                         are already 16-aligned
Image base alignment     4 KiB                             64 B
=======================  ================================  ============================

See how the tile addressing works for where some of these requirements come
from.

In some cases we must disable the automatic switch by setting ``TILE_ALL``.
We have to do this for: D/S as the hardware doesn't support sampling it as
linear, devices using UBWC but not having ``has_ubwc_linear_mipmap_fallback`` so
they cannot mix the two, or ``VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT``
in some cases. ``TILE_ALL`` is best avoided where possible as it tiles levels
that would have been linear, increasing memory requirement for levels holding
just a few texels.

How it works
------------

Instead of the driver programming offsets for each level, the hardware derives
the size of each slice, at each level, by quartering the ``ARRAY_PITCH`` until
``MIN_LAYERSZ`` is reached. The hardware always aligns the calculated slice
size to the next multiple of 4 KiB (the page size). Where ``ARRAY_PITCH >> 2l``
isn't a multiple of 4 KiB, the hardware will align it, thus growing the size
silently, so in the driver we must either account for this, or set things up
such that ``ARRAY_PITCH`` is divisible by ``4 KiB << (2 * l)`` for unclamped
levels, making it a no-op. The alignment requirement comes from needing to
create views starting from any mip level of an image, and ``ARRAY_PITCH`` having
4 KiB units.

.. code-block:: text

   slice_size[l] = align_up_4K(max(ARRAY_PITCH >> (2*l), MIN_LAYERSZ))

.. code-block:: text

   offset(l) = sum_{i=0}^{l-1} slice_size[i] * depth[i]

   depth[0] = DEPTH
   depth[n] = max(1, depth[n-1] >> 1)

The need for ``MIN_LAYERSZ`` arises from the alignment constraint of each level.
The requirement at each level is ``4 KiB << (2 * l)`` so at level 9 it's already
1 GiB. Clamping avoids this exponential increase and makes the mipchain feasible.

Overall, the slice size is based on ``ARRAY_PITCH`` and ``MIN_LAYERSZ``.
For the ``ARRAY_PITCH`` we always want to set it to the smallest required. Setting
it lower is obviously invalid, and setting it too high wastes memory for no real
gain. But ``MIN_LAYERSZ`` is something the driver needs to optimize. Clamping
too early wastes memory as the levels could have still come down in size.
However, clamping too late is also problematic due to the alignment constraint
inflating memory requirements.

Practically this isn't a big problem. ``MIN_LAYERSZ`` is 4 bits, and setting it
to 0 even though it doesn't clamp, with the alignment and calculations
requirements we still end up with 4 KiB alignment, so it's the same as setting
it to 1. We can easily do an exhaustive search through the 15 values, find
the optimal ``ARRAY_PITCH`` for that value, and figure out the most optimal
setting.
