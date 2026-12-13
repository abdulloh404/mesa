Mesa's C->NIR frontend
======================

`ctn` is the Mesa-internal compiler frontend for internal shaders written in a C-like language.
Currently, it's primarily used for BVH builders. This page serves to document how to write shaders
that `ctn` accepts and how to import the NIR generated `ctn` in a driver.

Driver-facing API
-----------------

Drivers can utilize `ctn` for their initial shaders by declaring a custom Meson target that invokes
`proc_ctn` on the source file. The source code must already be preprocessed, as `ctn` does not
implement a preprocessor of its own.

The output of `ctn` is a binary blob containing the serialized NIR in a custom format. To include the
blob in a driver at compile-time, pass `-h` to the compile invocation to enable hex-string output. Then,
the blob can be pulled in via #include:

```c
uint8_t my_ctn_blob[] = {
#include "my_ctn_blob.bin" // output file written by ctn
};
```

This blob can then be passed to `ctn_nir_from_binary()` to retrieve a NIR shader.

See `src/vulkan/runtime/bvh/meson.build` for an example of how to preprocess a shader and
pass it to `ctn`. Also refer to `src/vulkan/runtime/vk_acceleration_structure.c` for an example of
generating NIR shaders from included blobs.

Language
--------

`ctn`'s C dialect is designed to be very close to ISO C99, but some restrictions and changes have been
made to simplify translation to NIR. The most important changes are as follows:

- `ctn` is a bit stricter than ISO C for narrowing type conversions (e.g. `unsigned int` to `int`).
  In `ctn`, implicit narrowing conversions are disallowed and must be type-cast explicitly.
- Designated initializers are supported, but only when initializing or assigning to a variable (e.g. `return (struct something) { ... };` is forbidden).
- `switch`/`case` statements are restricted in a similar vein to GLSL. Fallthrough is not supported, and `break`/`return` must appear only at the
  end of each case statement.
- There are new keywords to declare NIR variable modes: `nir_shared`, `nir_global`, `nir_temp`, `nir_push_const`, and `nir_constant`.
  These can be used like other type qualifiers, for example `nir_shared unsigned int shared_uint;`.
- For pointers, there must always be a variable mode associated with the pointer (for example `nir_global int *ptr_to_global_int;`).
  For convenience, variable modes associated with a pointer are implicitly propagated to uses of that pointer, so the mode only needs
  to be declared once.
- Variable-length arrays are not supported. The only sort-of exception is that it is allowed to declare
  an array variable at global scope whose size depends on `nir_constant` variables, analogous to SPIR-V sizing arrays based on specialization constants.
- `ctn` supports native vectors types with the syntax `typeN` where N is the number of components (for example: `float3`, `unsigned int2`, `bool4`).
  Components of vector types can be read or written using array access syntax (e.g. `vec[0]` accesses the first component). GLSL-style swizzles
  (e.g. `vec.zyx`) are also supported for reading. Assigning to components via swizzle syntax is currently not supported.

Troubleshooting
---------------

Compiler errors unfortunately don't currently print the exact source file and line (instead, they print the line in the preprocessed source file).
This is because Meson's `preprocess_files` instructs the preprocessor to strip line information with the `-P` flag. `ctn` actually supports the
line commands emitted by gcc/clang, so when figuring out compiler errors it can be useful to run `ctn` on files that were preprocessed without this
flag. One simple (but very ugly hack) is to edit out the `-P` flag in your `build.ninja` temporarily. It will be re-added once Meson regenerates
build files, but for quick troubleshooting it's often good enough.

In the event that `ctn` crashes on some input, it's often useful to figure out which segment of the source caused the crash. `ctn` processes the
abstract syntax tree in a very simple top-down traversal, and every AST node carries source-line information in its `location` member (when available).
Currently, it is still required to enter a debugger and manually inspect the AST node that was being processed, but doing so often gives a good hint
as to what went wrong.
