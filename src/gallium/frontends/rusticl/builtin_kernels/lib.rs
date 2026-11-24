pub const RUSTICL_BUILTIN_KERNELS_SPV64: &[u8] =
    include_bytes!("gen/rusticl_kernels.spv64").as_slice();
pub const RUSTICL_BUILTIN_KERNELS_SPV64_ULONG: &[u8] =
    include_bytes!("gen/rusticl_kernels_ulong.spv64").as_slice();
pub const RUSTICL_BUILTIN_KERNELS_SPV32: &[u8] =
    include_bytes!("gen/rusticl_kernels.spv32").as_slice();
pub const RUSTICL_BUILTIN_KERNELS_SPV32_ULONG: &[u8] =
    include_bytes!("gen/rusticl_kernels_ulong.spv32").as_slice();

pub const LIBRUSTICL_CL_SPRV64: &'static [u8] =
    include_bytes!("gen/librusticl-cl.spv64").as_slice();
pub const LIBRUSTICL_CL_SPRV32: &'static [u8] =
    include_bytes!("gen/librusticl-cl.spv32").as_slice();
pub const LIBRUSTICL_CL_H: &'static [u8] =
    include_bytes!("gen/librusticl-cl.h").as_slice();
