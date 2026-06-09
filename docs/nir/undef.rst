NIR Undef Instructions and Undefined Values
===========================================

NIR has a concept of undefined values, created by undef instructions, which represents a
non-specific value. It's similar to `LLVM's undefined value`_ or `SPIR-V's undefined value`_.
NIR's undef is not LLVM's or SPIR-V's poison, a concept which NIR does not have the equivalent of.

.. _LLVM's undefined value: https://llvm.org/docs/LangRef.html#undefined-values
.. _SPIR-V's undefined value: https://registry.khronos.org/SPIR-V/specs/unified1/SPIRV.html#_validity_and_defined_behavior

An undefined value is a set of possible bit patterns. When an undefined value is used by an
operation, the result or side effects are also undefined, with a set of bit patterns which is a
subset of what the operation can produce given it's inputs. Side effects can include the contents of
a memory location when a store address or data are undefined, or whether an operation happens and
which phi source is selected when a branch condition is undefined.

Each use of an undefined value can be a different subset, so each use may be interpreted
differently. Stable values are non-undefined values (or undefined values with only one bit pattern),
and so have the same bit pattern at each use. There are no instructions to "freeze" an undefined
value to stop the propagation of undefined values and make them stable.

The undef instruction creates an undefined value with the largest possible set of bit patterns.

Rational for unfrozen and propagating undefined values
------------------------------------------------------

The unfrozen behaviour of undefined values is useful in optimization passes such as
``nir_opt_remove_phis``, which optimizes ``phi src, undef`` to ``src`` regardless of whether the
undef instruction is used elsewhere, or ``phi undef, undef`` to a new undef instruction.

Some optimizations where the propagation behaviour are useful are copy propagation (which would need
freeze instructions to be valid otherwise), branch flattening (which replicates the branch condition
use for each phi) and transforming array accesses into if-ladders.

Examples of undefined value behaviour
-------------------------------------

Some examples of how undefined values behave:

* ``alu(src=undef, ...)`` creates an undefined value where the set of possible bit patterns is a
  subset of ``{alu(x, ...) for x in src}``, and ``alu(src0=undef, src1=undef, ...)`` is an undefined
  value with a subset of ``{alu(x, y, ...) for x in src0 for y in src1}``.
* This applies to not just ALU, but any instruction type such intrinsics.
* If a store writes an undefined value, loads from the same memory location can return a undefined
  value with a subset of the store data.
* Undefined array indices cause each possible memory location to become undefined, so a load from
  any of those memory locations is a union of the original data and the write data.
* Branches are similar, where the side effects or which phi source is selected become undefined.

::

   mov(undef) /* result is undef:{0..max} */

   iand(undef, 3) /* result is undef:{0, 1, 2, 3} */

   ieq(undef, 0) /* result is undef:{false, true} */

   shuffle_up(undef) /* result is undef:{0..max} */

   shuffle(src0, iand(undef, 1)) /* result is undef:{shuffle(src0, 0), shuffle(src0, 1)} */

   store(var_a, undef)
   load(var_a) /* result is undef:{0..max} */

   var_b[4] = {0}
   store(var_b[iand(undef, 3)], 42)
   load(var_b[0]) /* result is undef:{0, 42} */
   load(var_b[1]) /* result is undef:{0, 42} */

   if undef {
      a = 128
      c = 16
   } else {
      b = 256
      d = 32
   }
   phi a, b /* result is undef:{a, b} */
   phi c, d /* result is undef:{c, d} */

   store(var_c, 128)
   if undef {
      store(var_c, 256)
   }
   load(var_c) /* result is undef:{128, 256} */

   if undef {
      store(var_c, 128)
   } else {
      store(var_c, 256)
   }
   load(var_c) /* result is undef:{128, 256} */

Risks of undefined values and other notes
-----------------------------------------

Because an undefined value can be interpreted differently at each use and how it propagates, this
may also create some surprising situations if ``a`` is undefined:

* ``ixor(a, a)`` may become non-zero or ``ine(a, a)`` may become true
* ``if (a) {...} else {...}`` cannot be safely transformed into ``if (a) {...} if (inot(a)) {...}``
  In the original code, one and only one side executes, but in the transformed version, anywhere
  from neither to both might. A simple case is if both sides perform a RMW operation on a variable.
* ``if (a < length(var)) {var[a] = ...;}`` is not actually protected against out-of-bounds access,
  because the first use of ``a`` can be less than the array size, but the second can be equal or
  larger.
* ``a < b ? a : b`` may not actually be less than or equal ``b``.
* The above example with two phis might simultaneously select 128 from ``a, b`` and 32 from ``c, d``,
  or 256 from ``a, b`` and 16 from ``c, d``.

Some additional notes:

* Some NIR passes may replace loads with an undefined index or address with undef. This can be done
  if out-of-bounds indices or invalid addresses are undefined behaviour, and that can happen with
  some of the possible bit patterns, and so the pass can assume that the load does not happen. Some
  applications do these loads anyway, so this optimization may be necessary and shouldn't remove
  surrounding code (see commit 57f796752d1).
* Stores with an undefined store data can be eliminated as long as the contents of the memory location
  before the store are within the possible bit patterns of the store data.
* Some ALU opcodes have a limited set of valid inputs. For example, divisions which can not take zero,
  the second input of extract/insert opcodes, and instructions with the ``no_unsigned_wrap``/
  ``no_signed_wrap`` flag set. These opcodes do not necessary produce undef if the inputs are
  outside the valid range. What they do in this situation is currently outside the scope of this
  document.

Future work
-----------

We also have a few current and future passes which are not sound with this definition of undefined
values (this list is not necessarily complete):

* `nir_opt_shared_vars_to_subgroup`_, which needs to split both sides of an if-else into separate
  if-else nodes, similar to the unsafe ``if (a) {...} if (inot(a)) {...}`` transformation mentioned
  above.
* A control flow depth lowering pass, which is needed for hardware with fixed size branch stacks.
  Such a pass would need split apart if-else and replicate uses of branch conditions, and so would
  have a similar issue to `nir_opt_shared_vars_to_subgroup`_.
* ``nir_lower_continue_constructs``, if the continue flag is an undefined value. If it's undefined,
  then we can only partially skip the code after a continue.
* ``nir_opt_algebraic`` transforms which increase the uses of a variable can be unsafe. For example,
  replacing ``ffract(a)`` with ``a - ffloor(a)`` may no longer be within ``[0,1)``
* Bounds checks in ``nir_lower_robust_access`` and ``nir_lower_explicit_io`` are not safe because
  the uses of the offset for the check and the access are different.

.. _nir_opt_shared_vars_to_subgroup: https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/41809

These issues can be fixed by using a freeze instruction (which we don't have), or updating the
definition of undef so that it's always frozen (which would break or regress other optimizations
like ``nir_opt_remove_phis``).
