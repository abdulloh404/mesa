NoCL
====

Overview
--------

The NoCL driver is a Gallium driver that targets the CUDA driver API and
therefore can be used to layer OpenCL on top of the NVIDIA proprietary driver.

The minimum supported CUDA API version is 6.5.

It translates NIR to PTX and makes use of the CUDA internal JIT compiler to
generate device code.
