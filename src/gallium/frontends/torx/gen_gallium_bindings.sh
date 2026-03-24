SCRIPT_DIR=$(dirname "$0")

export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:/home/tomeu/src/mesa/install/lib64/

ctypesgen -Ibuild/src/                           \
          -Iinclude                              \
          -Isrc                                  \
          -Isrc/gallium/include/                 \
          -ltorx                                 \
          src/gallium/include/pipe/p_state.h     \
          src/gallium/include/pipe/p_context.h   \
          src/gallium/targets/torx/torx_device.h \
          -DUTIL_ARCH_LITTLE_ENDIAN=1            \
          -DUTIL_ARCH_BIG_ENDIAN=0               \
          --cpp="gcc -E -std=c11"               \
          --allow-gnu-c                          \
          -Dbool=uint8_t                         \
          -D__signed__=                          \
          -D"__uint128_t=unsigned long long"     \
          -o $SCRIPT_DIR/gallium.py