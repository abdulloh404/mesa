#!/usr/bin/env bash

CI_COMMON_DIR=$(dirname -- "${BASH_SOURCE[0]}")

mkdir -p /tmp/.X11-unix
export DISPLAY=:0

WAYLAND_DISPLAY=wayland-0
weston_config="$CI_COMMON_DIR/weston.ini"
weston_ready_socket=/tmp/.X11-unix/X0
weston_env=()
if [ -n "${DEQP_FORCE_ASAN:-}" ]; then
    # Avoid pulling Xwayland into ASan jobs, its leaking.
    weston_config="$CI_COMMON_DIR/weston-no-xwayland.ini"
    weston_ready_socket="$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
    weston_env+=(
        "LD_PRELOAD=libasan.so.8:/install/lib/libdlclose-skip.so${LD_PRELOAD:+:$LD_PRELOAD}"
    )
fi

env "${weston_env[@]}" \
    weston --config="$weston_config" \
    --socket="$WAYLAND_DISPLAY" \
    --log "$RESULTS_DIR/weston.log" \
    --logger-scopes=log,xwm-wm-x11 \
    "$@" &
weston_pid=$!
export WAYLAND_DISPLAY

while [ ! -S "$weston_ready_socket" ]; do sleep 1; done
