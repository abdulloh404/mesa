use std::ffi::{c_int, c_void};

// it's never called anyway, but the linker _might_ think that. If this interface ever changes it
// might cause random issues, but... I also don't really care all that much until it happens.
#[unsafe(no_mangle)]
extern "C" fn pipe_loader_release(_: *mut *mut c_void, _: c_int) {}

// lld resolves symbols before section GC, so these need stubs on Windows too.
#[unsafe(no_mangle)]
extern "C" fn pipe_loader_probe(_: *mut *mut c_void, _: c_int, _: bool) -> c_int {
    0
}

#[unsafe(no_mangle)]
extern "C" fn pipe_loader_create_screen(_: *mut c_void, _: bool) -> *mut c_void {
    std::ptr::null_mut()
}
