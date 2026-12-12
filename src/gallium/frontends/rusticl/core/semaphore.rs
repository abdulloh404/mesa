// Copyright 2025 Red Hat.
// SPDX-License-Identifier: MIT

use {
    crate::{
        api::icd::{CLObjectBase, CLResult, RusticlTypes},
        core::{
            context::Context,
            device::{Device, HelperContextWrapper},
            event::EventSig,
            queue::Queue,
        },
        impl_cl_type_trait,
    },
    mesa_rust::pipe::{
        context::PipeContext,
        fence::{FenceFd, PipeFence},
    },
    mesa_rust_gen::pipe_fd_type,
    mesa_rust_util::properties::MultiValProperties,
    rusticl_opencl_gen::*,
    std::{
        ffi::c_int,
        sync::{Arc, Condvar, Mutex, MutexGuard, Weak},
    },
};

pub enum SemaphoreHandle {
    SyncFD(c_int),
}

struct RealFence {
    fence: PipeFence,
    is_signalled: bool,
}

enum Fence {
    AlwaysSignalled,
    Fence(RealFence),
}

impl Fence {
    fn from_fence(fence: PipeFence) -> Self {
        Self::Fence(RealFence {
            fence: fence,
            is_signalled: false,
        })
    }
}

struct SemaphoreState {
    fence: Fence,
    last_queue: Option<Weak<Queue>>,
    // The expected signal will never arrive; fail subsequent users instead of blocking.
    signal_error: Option<cl_int>,
}

enum SemaphoreWaitAction {
    Signal,
    Wait,
    WaitImported,
}

impl SemaphoreState {
    fn gpu_signal(&mut self, ctx: &PipeContext) -> CLResult<()> {
        match &mut self.fence {
            Fence::AlwaysSignalled => {}
            Fence::Fence(fence) => {
                fence.fence.gpu_signal(ctx)?;
                fence.is_signalled = true;
            }
        }
        Ok(())
    }

    fn record_signal_error(mut this: MutexGuard<Self>, cv: &Condvar, error: cl_int) {
        this.signal_error.get_or_insert(error);
        drop(this);
        cv.notify_all();
    }

    fn gpu_wait(&mut self, ctx: &PipeContext) {
        match &mut self.fence {
            Fence::AlwaysSignalled => {}
            Fence::Fence(fence) => {
                fence.fence.gpu_wait(ctx);
                fence.is_signalled = false
            }
        }
    }

    fn is_signalled(&self) -> bool {
        match &self.fence {
            Fence::AlwaysSignalled => true,
            Fence::Fence(fence) => fence.is_signalled,
        }
    }

    fn wait_for_state<'a>(
        this: MutexGuard<'a, Self>,
        cv: &Condvar,
        expected: bool,
    ) -> CLResult<MutexGuard<'a, Self>> {
        let this = cv
            .wait_while(this, |state| {
                state.signal_error.is_none() && state.is_signalled() != expected
            })
            .map_err(|_| CL_OUT_OF_HOST_MEMORY)?;
        this.check_signal_error()?;
        Ok(this)
    }

    fn check_signal_error(&self) -> CLResult<()> {
        self.signal_error.map_or(Ok(()), Err)
    }

    fn do_action(
        mut this: MutexGuard<Self>,
        cv: &Condvar,
        action: SemaphoreWaitAction,
        ctx: &PipeContext,
    ) -> CLResult<()> {
        // Imported waits don't depend on the local fence state: the fence might
        // have been waited on elsewhere.
        if !matches!(this.fence, Fence::AlwaysSignalled)
            && !matches!(action, SemaphoreWaitAction::WaitImported)
        {
            this = Self::wait_for_state(this, cv, !matches!(action, SemaphoreWaitAction::Signal))?;
        } else {
            this.check_signal_error()?;
        }

        if matches!(this.fence, Fence::AlwaysSignalled) {
            return Ok(());
        }

        match action {
            // If this semaphore was already signalled, we need to wait until something
            // successfully waited on it before we can re-signal.
            SemaphoreWaitAction::Signal => {
                if let Err(error) = this.gpu_signal(ctx) {
                    Self::record_signal_error(this, cv, error);
                    return Err(error);
                }
            }

            // We need to wait until something signals this semaphore before we can wait on it.
            SemaphoreWaitAction::Wait | SemaphoreWaitAction::WaitImported => this.gpu_wait(ctx),
        }

        drop(this);
        cv.notify_all();
        Ok(())
    }
}

/// Object representing a GPU semaphore that can be signalled and waited on. A semaphore is either
/// in a signalled or reset state and can only be waited on by a single consumer after which it
/// needs to be reset by a new call to gpu_signal.
pub struct Semaphore {
    pub base: CLObjectBase<CL_INVALID_SEMAPHORE_KHR>,
    pub ctx: Arc<Context>,
    pub props: MultiValProperties<cl_semaphore_properties_khr>,
    pub dev: &'static Device,
    pub handle_type: Option<cl_external_semaphore_handle_type_khr>,
    pub imported: bool,
    state: Mutex<SemaphoreState>,
    /// Condition Variable used for waiting on a gpu_signal or gpu_wait operation to executed on the
    /// queue thread.
    signal_cv: Condvar,
}

impl_cl_type_trait!(cl_semaphore_khr, Semaphore, CL_INVALID_SEMAPHORE_KHR);

impl Semaphore {
    fn create_semaphore(dev: &Device, handle: Option<SemaphoreHandle>) -> CLResult<Fence> {
        Ok(match handle {
            None => Fence::from_fence(
                dev.screen()
                    .create_semaphore()
                    .ok_or(CL_OUT_OF_HOST_MEMORY)?,
            ),
            Some(SemaphoreHandle::SyncFD(fd)) => {
                // The special value -1 for fd is treated like a valid sync file descriptor
                // referring to an object that has already signaled. The import operation will
                // succeed and the semaphore will have a temporarily imported payload as if a valid
                // file descriptor had been provided.
                if fd == -1 {
                    Fence::AlwaysSignalled
                } else {
                    // Importing a semaphore payload from a file descriptor transfers ownership of
                    // the file descriptor from the application to the OpenCL implementation. The
                    // application must not perform any operations on the file descriptor after a
                    // successful import.
                    let fence_fd = FenceFd { fd: fd };
                    let fence = dev
                        .helper_ctx()
                        .import_fence(&fence_fd, pipe_fd_type::PIPE_FD_TYPE_NATIVE_SYNC)?;
                    Fence::from_fence(fence)
                }
            }
        })
    }

    pub fn new(
        ctx: Arc<Context>,
        props: MultiValProperties<cl_semaphore_properties_khr>,
        dev: &'static Device,
        export_handle_type: Option<cl_external_semaphore_handle_type_khr>,
        handle: Option<SemaphoreHandle>,
    ) -> CLResult<Arc<Self>> {
        Ok(Arc::new(Self {
            base: CLObjectBase::new(RusticlTypes::Semaphore),
            ctx: ctx,
            props: props,
            dev: dev,
            handle_type: export_handle_type,
            imported: handle.is_some(),
            state: Mutex::new(SemaphoreState {
                fence: Self::create_semaphore(dev, handle)?,
                last_queue: None,
                signal_error: None,
            }),
            signal_cv: Condvar::new(),
        }))
    }

    pub fn fd(&self) -> CLResult<c_int> {
        let mut state = self.state();
        state.check_signal_error()?;
        if !state.is_signalled() {
            // Some drivers might block until the semaphore was signalled, so we need to flush
            // the last queue the semaphore was used on.
            if let Some(queue) = state.last_queue.take().and_then(|queue| queue.upgrade()) {
                // Flushing can lock events whose workers need this semaphore to finish.
                drop(state);
                let flush_result = queue.flush(false);
                drop(queue);
                state = self.state();
                state.check_signal_error()?;
                flush_result.map_err(|_| CL_OUT_OF_RESOURCES)?;
            }

            state = SemaphoreState::wait_for_state(state, &self.signal_cv, true)?;
        }

        Ok(match &mut state.fence {
            Fence::Fence(fence) => {
                // Do the spinny
                loop {
                    let fd = fence.fence.export_fd();
                    if fd != -1 {
                        // After exporting a semaphore it's safe to re-signal it.
                        fence.is_signalled = false;
                        break fd;
                    }
                }
            }
            Fence::AlwaysSignalled => -1,
        })
    }

    /// Makes the GPU signal the semaphore.
    pub fn gpu_signal(semas: Vec<Arc<Self>>, q: &Arc<Queue>) -> EventSig {
        for sema in &semas {
            let mut state = sema.state();
            if !matches!(state.fence, Fence::AlwaysSignalled) {
                state.last_queue = Some(Arc::downgrade(q));
            }
        }

        Box::new(move |_, ctx| {
            let mut remaining = semas.into_iter();
            while let Some(sema) = remaining.next() {
                if let Err(error) = SemaphoreState::do_action(
                    sema.state(),
                    &sema.signal_cv,
                    SemaphoreWaitAction::Signal,
                    ctx,
                ) {
                    // Signals already scheduled cannot be undone. Publish the
                    // failure to the semaphores whose signals are being skipped.
                    for skipped in remaining {
                        SemaphoreState::record_signal_error(
                            skipped.state(),
                            &skipped.signal_cv,
                            error,
                        );
                    }
                    return Err(error);
                }
            }
            Ok(())
        })
    }

    /// Makes the GPU wait on the semaphore to be signalled.
    pub fn gpu_wait(&self, ctx: &PipeContext) -> CLResult<()> {
        SemaphoreState::do_action(
            self.state(),
            &self.signal_cv,
            if self.imported {
                SemaphoreWaitAction::WaitImported
            } else {
                SemaphoreWaitAction::Wait
            },
            ctx,
        )
    }

    pub fn is_signalled(&self) -> bool {
        self.state().is_signalled()
    }

    pub fn reimport(&self, fd: c_int) -> CLResult<()> {
        let new_fence = Self::create_semaphore(self.dev, Some(SemaphoreHandle::SyncFD(fd)))?;
        self.state().fence = new_fence;
        Ok(())
    }

    fn state(&self) -> MutexGuard<'_, SemaphoreState> {
        self.state.lock().unwrap()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{sync::mpsc, thread, time::Duration};

    #[test]
    fn signal_failure_wakes_waiter_and_takes_precedence_over_state() {
        let sema = Arc::new((
            Mutex::new(SemaphoreState {
                fence: Fence::AlwaysSignalled,
                last_queue: None,
                signal_error: None,
            }),
            Condvar::new(),
        ));
        let (ready_tx, ready_rx) = mpsc::channel();
        let (result_tx, result_rx) = mpsc::channel();
        let waiter = {
            let sema = sema.clone();
            thread::spawn(move || {
                let (state, cv) = &*sema;
                let state = state.lock().unwrap();
                ready_tx.send(()).unwrap();
                result_tx
                    .send(SemaphoreState::wait_for_state(state, cv, false).map(|_| ()))
                    .unwrap();
            })
        };

        let (state, cv) = &*sema;
        ready_rx.recv_timeout(Duration::from_secs(5)).unwrap();
        SemaphoreState::record_signal_error(state.lock().unwrap(), cv, CL_OUT_OF_RESOURCES);
        assert_eq!(
            result_rx.recv_timeout(Duration::from_secs(5)).unwrap(),
            Err(CL_OUT_OF_RESOURCES)
        );
        waiter.join().unwrap();
        assert!(matches!(
            SemaphoreState::wait_for_state(state.lock().unwrap(), cv, true),
            Err(CL_OUT_OF_RESOURCES)
        ));
    }
}
