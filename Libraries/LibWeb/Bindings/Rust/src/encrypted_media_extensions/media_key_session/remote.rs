/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Span;
use libipc_rust::TransportHandle;
use libipc_rust::transport_handle_ffi::{FfiTransportHandle, transport_handle_from_ffi};
use libjs_rust::api::{CellRoot, EmbedderCell, GcRefCell, GcWeak};

use super::super::media_key_message_event::MediaKeyMessageType;
use super::super::media_key_status_map::MediaKeyStatus;
use super::*;
use crate::bindings::cpp_cell::vm_of_cell;
use crate::bindings::interface::Wrapped;
use crate::bindings::promise::deferred_invoke;

type SessionCell = EmbedderCell<Wrapped<MediaKeySession>>;

#[repr(C)]
struct CdmKeyStatus<'a> {
    id: Span<'a, u8>,
    status: u8,
}

unsafe extern "C" {
    fn web_cdm_test_key_system_available() -> bool;
    fn web_cdm_session_connect(
        context: *mut c_void,
        event: unsafe extern "C" fn(*mut c_void, u8, u32, u8, f64, Span<'_, u8>),
        keys: unsafe extern "C" fn(*mut c_void, Span<'_, CdmKeyStatus<'_>>),
    ) -> *mut c_void;
    fn web_cdm_session_submit(handle: NonNull<c_void>, op: u8, request: u32, input: Span<'_, u8>) -> bool;
    fn web_cdm_session_disconnect(handle: NonNull<c_void>);
    fn web_cdm_session_attach_media(
        handle: NonNull<c_void>,
        element: *mut c_void,
        context: *mut c_void,
        receive: unsafe extern "C" fn(*mut c_void, FfiTransportHandle),
    );
}

pub(crate) fn test_key_system_available() -> bool {
    // SAFETY: Called on the WebContent main thread that owns the test transport factory.
    unsafe { web_cdm_test_key_system_available() }
}

#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
enum Operation {
    GenerateRequest = 0,
    Update = 1,
    Close = 2,
}

struct Channel {
    handle: NonNull<c_void>,
    // The C++ client only borrows this context. It detaches its callbacks before the context is dropped.
    _context: Box<GcWeak<SessionCell>>,
}

impl Channel {
    fn connect(vm: &Vm, session: Ref<MediaKeySession>) -> Option<Self> {
        let mut context = Box::new(GcWeak::new(vm.heap(), session));
        // SAFETY: The context has a stable address until disconnect and callbacks run on this thread.
        let handle = unsafe {
            web_cdm_session_connect(
                core::ptr::from_mut(&mut *context).cast(),
                Self::receive,
                Self::receive_keys,
            )
        };
        Some(Self {
            handle: NonNull::new(handle)?,
            _context: context,
        })
    }

    fn media_transport(&self, element: *mut c_void) -> Option<TransportHandle> {
        unsafe extern "C" fn receive(context: *mut c_void, handle: FfiTransportHandle) {
            // SAFETY: The caller lends the slot and transfers ownership of the transport.
            unsafe { *context.cast::<Option<TransportHandle>>() = Some(transport_handle_from_ffi(handle)) };
        }

        let mut handle: Option<TransportHandle> = None;
        // SAFETY: The client is live. C++ borrows the slot only until this call returns.
        unsafe { web_cdm_session_attach_media(self.handle, element, core::ptr::from_mut(&mut handle).cast(), receive) };
        handle
    }

    fn submit(&self, operation: Operation, request: u32, input: &[u8]) -> bool {
        // SAFETY: The handle is live, and the input is borrowed only for this call.
        unsafe { web_cdm_session_submit(self.handle, operation as u8, request, Span::new(input)) }
    }

    unsafe extern "C" fn receive(
        context: *mut c_void,
        event: u8,
        request: u32,
        code: u8,
        seconds: f64,
        bytes: Span<'_, u8>,
    ) {
        // SAFETY: This is the context owned by Channel. C++ stops using it before Channel drops it.
        let weak = unsafe { &*context.cast::<GcWeak<SessionCell>>() };
        if let Some(session) = weak.get() {
            // SAFETY: The cell and VM are live on the owning thread.
            let vm = unsafe { vm_of_cell(session.as_non_null().as_ptr().cast()) };
            let reply = Reply {
                event,
                request,
                code,
                seconds,
                bytes: bytes.as_slice().to_vec(),
            };
            // Transport completions must also release the helper when the document is inactive.
            deferred_invoke(vm, (session, reply), |vm, (session, reply)| {
                with_temporary_execution_context_and_callbacks(session.realm, || {
                    MediaKeySession::handle_cdm_reply(vm, session, reply);
                });
            });
        }
    }

    unsafe extern "C" fn receive_keys(context: *mut c_void, keys: Span<'_, CdmKeyStatus<'_>>) {
        // SAFETY: This is the context owned by Channel. C++ stops using it before Channel drops it.
        let weak = unsafe { &*context.cast::<GcWeak<SessionCell>>() };
        if let Some(session) = weak.get() {
            // SAFETY: The cell and VM are live on the owning thread.
            let vm = unsafe { vm_of_cell(session.as_non_null().as_ptr().cast()) };
            let mut snapshot = Vec::with_capacity(keys.as_slice().len());
            for key in keys.as_slice() {
                let status = match key.status {
                    0 => MediaKeyStatus::Usable,
                    1 => MediaKeyStatus::InternalError,
                    2 => MediaKeyStatus::Expired,
                    3 => MediaKeyStatus::OutputRestricted,
                    4 => MediaKeyStatus::OutputDownscaled,
                    5 => MediaKeyStatus::StatusPending,
                    6 => MediaKeyStatus::Released,
                    _ => MediaKeyStatus::InternalError,
                };
                let key_id = KeyId(key.id.as_slice().to_vec());
                if let Some((_, entry_status)) = snapshot.iter_mut().find(|(id, _)| *id == key_id) {
                    *entry_status = status;
                } else {
                    snapshot.push((key_id, status));
                }
            }
            deferred_invoke(vm, (session, KeySnapshot(snapshot)), |vm, (session, keys)| {
                if matches!(session.state.get(), State::Callable | State::Closing) {
                    session.media_keys.publish_keys();
                    if session.statuses.replace_entries(keys.0) {
                        MediaKeySession::queue_status_change(vm, session);
                    }
                }
            });
        }
    }
}

impl Drop for Channel {
    fn drop(&mut self) {
        // SAFETY: This is Channel's one owning handle. C++ detaches its callbacks before returning.
        unsafe { web_cdm_session_disconnect(self.handle) };
    }
}

#[derive(Clone, Trace)]
struct Reply {
    event: u8,
    request: u32,
    code: u8,
    seconds: f64,
    bytes: Vec<u8>,
}

#[derive(Clone, Trace)]
struct KeySnapshot(#[gc(untraced)] Vec<(KeyId, MediaKeyStatus)>);

#[derive(Clone, Trace)]
struct PendingOperation {
    request: u32,
    #[gc(untraced)]
    operation: Operation,
    promise: StoredPromise,
}

#[derive(Trace)]
pub(super) struct RemoteState {
    #[gc(untraced)]
    channel: RefCell<Option<Channel>>,
    #[gc(untraced)]
    request_id: Cell<u32>,
    #[gc(untraced)]
    root: RefCell<Option<CellRoot<SessionCell>>>,
    pending: GcRefCell<Vec<PendingOperation>>,
    close_promises: GcRefCell<Vec<StoredPromise>>,
    #[gc(untraced)]
    close_acknowledged: Cell<bool>,
    #[gc(untraced)]
    close_notified: Cell<bool>,
    #[gc(untraced)]
    expiration: Cell<f64>,
}

impl Default for RemoteState {
    fn default() -> Self {
        Self {
            channel: RefCell::new(None),
            request_id: Cell::new(0),
            root: RefCell::new(None),
            pending: GcRefCell::new(Vec::new()),
            close_promises: GcRefCell::new(Vec::new()),
            close_acknowledged: Cell::new(false),
            close_notified: Cell::new(false),
            expiration: Cell::new(f64::NAN),
        }
    }
}

impl RemoteState {
    pub(super) fn media_channel_identity(&self) -> Option<usize> {
        self.channel
            .borrow()
            .as_ref()
            .map(|channel| channel.handle.as_ptr() as usize)
    }

    pub(super) fn media_transport(&self, element: *mut c_void) -> Option<TransportHandle> {
        self.channel.borrow().as_ref()?.media_transport(element)
    }

    pub(super) fn expiration(&self) -> f64 {
        self.expiration.get()
    }

    fn submit(
        &self,
        vm: &Vm,
        session: Ref<MediaKeySession>,
        operation: Operation,
        promise: StoredPromise,
        input: &[u8],
    ) -> Result<(), ()> {
        // The transport allows 16 operations. Reserve a slot for close.
        let limit = if operation == Operation::Close { 16 } else { 15 };
        if self.pending.borrow().len() >= limit {
            reject_operation(vm, session, promise, 4);
            return Ok(());
        }
        let request = self.request_id.get().checked_add(1).ok_or(())?;
        self.request_id.set(request);
        if !self
            .channel
            .borrow()
            .as_ref()
            .is_some_and(|channel| channel.submit(operation, request, input))
        {
            return Err(());
        }
        if self.root.borrow().is_none() {
            self.root.replace(Some(CellRoot::new(session)));
        }
        self.pending.borrow_mut(vm).push(PendingOperation {
            request,
            operation,
            promise,
        });
        Ok(())
    }

    fn settle_close_promises(&self, vm: &Vm, session: Ref<MediaKeySession>, error: Option<u8>) {
        loop {
            let promise = self.close_promises.borrow_mut(vm).pop();
            let Some(promise) = promise else { break };
            if let Some(error) = error {
                reject_operation(vm, session, promise, error);
            } else {
                promise.resolve(vm, ());
            }
        }
    }

    fn release_root_if_idle(&self) {
        if self.pending.borrow().is_empty() && self.close_promises.borrow().is_empty() {
            self.root.borrow_mut().take();
        }
    }
}

fn reject_operation(vm: &Vm, session: Ref<MediaKeySession>, promise: StoredPromise, error: u8) {
    let message = Utf16String::from_ascii(b"The content decryption module could not complete the session operation");
    let exception = match error {
        1 => Exception::TypeError(message),
        2 => Exception::Dom("NotSupportedError", message),
        3 => Exception::Dom("InvalidStateError", message),
        4 => {
            let error = quota_exceeded_error::create(session.realm, message);
            promise.reject(vm, Value::from_object(error));
            return;
        }
        _ => Exception::Dom("OperationError", message),
    };
    promise.reject_with_exception(vm, exception);
}

impl MediaKeySession {
    pub(super) fn generate_remote_request(vm: &Vm, session: Ref<Self>, promise: StoredPromise, input: &[u8]) {
        let remote = session.remote.as_ref().unwrap();
        if !session.media_keys.keep_open_session(vm, session) {
            reject_operation(vm, session, promise, 4);
            return;
        }
        remote.channel.replace(Channel::connect(vm, session));
        if remote
            .submit(vm, session, Operation::GenerateRequest, promise, input)
            .is_err()
        {
            reject_operation(vm, session, promise, 0);
            Self::finish_remote_session(vm, session, false);
        }
    }

    pub(super) fn update_remote_license(vm: &Vm, session: Ref<Self>, promise: StoredPromise, input: &[u8]) {
        if !matches!(session.state.get(), State::Callable | State::Closing) {
            promise.reject_with_exception(vm, state_error());
            return;
        }
        let remote = session.remote.as_ref().unwrap();
        if remote.submit(vm, session, Operation::Update, promise, input).is_err() {
            reject_operation(vm, session, promise, 0);
            Self::finish_remote_session(vm, session, false);
        }
    }

    pub(super) fn close_remote_session(vm: &Vm, session: Ref<Self>, promise: StoredPromise) {
        let remote = session.remote.as_ref().unwrap();
        match session.state.get() {
            State::Closed => promise.resolve(vm, ()),
            State::Closing => {
                if remote.close_promises.borrow().len() >= 16 {
                    reject_operation(vm, session, promise, 4);
                } else {
                    remote.close_promises.borrow_mut(vm).push(promise);
                }
            }
            State::Callable => {
                session.state.set(State::Closing);
                queue_session_task(vm, session, promise, |vm, session, promise| {
                    let remote = session.remote.as_ref().unwrap();
                    if session.state.get() != State::Closing {
                        reject_operation(vm, session, promise, 0);
                    } else if remote.submit(vm, session, Operation::Close, promise, &[]).is_err() {
                        reject_operation(vm, session, promise, 0);
                        Self::finish_remote_session(vm, session, false);
                    }
                });
            }
            _ => promise.reject_with_exception(vm, state_error()),
        }
    }

    fn handle_cdm_reply(vm: &Vm, session: Ref<Self>, reply: Reply) {
        if session.state.get() == State::Closed {
            return;
        }
        let remote = session.remote.as_ref().unwrap();
        match reply.event {
            0 => Self::complete_cdm_operation(vm, session, reply),
            1 if matches!(session.state.get(), State::Callable | State::Closing) => {
                queue_session_task(vm, session, reply, |vm, session, reply| {
                    if session.state.get() != State::Callable {
                        return;
                    }
                    let message_type = match reply.code {
                        0 => MediaKeyMessageType::LicenseRequest,
                        1 => MediaKeyMessageType::LicenseRenewal,
                        2 => MediaKeyMessageType::LicenseRelease,
                        3 => MediaKeyMessageType::IndividualizationRequest,
                        _ => return,
                    };
                    let message =
                        ArrayBuffer::create_from_bytes(vm, session.realm, &reply.bytes, ArrayBufferShared::No);
                    session.target.dispatch_event(MediaKeyMessageEvent::trusted_message(
                        vm,
                        session.realm,
                        message_type,
                        message,
                    ));
                });
            }
            2 => {
                let milliseconds = reply.seconds * 1000.0;
                remote
                    .expiration
                    .set(if milliseconds.is_finite() && milliseconds > 0.0 {
                        milliseconds
                    } else {
                        f64::NAN
                    });
            }
            3 => {
                if session.state.get() == State::Closing {
                    remote.close_notified.set(true);
                    if remote.close_acknowledged.get() {
                        Self::finish_remote_session(vm, session, true);
                    }
                } else {
                    Self::finish_remote_session(vm, session, false);
                }
            }
            4 => Self::finish_remote_session(vm, session, false),
            _ => {}
        }
    }

    fn complete_cdm_operation(vm: &Vm, session: Ref<Self>, reply: Reply) {
        let remote = session.remote.as_ref().unwrap();
        let pending = {
            let mut pending = remote.pending.borrow_mut(vm);
            let Some(index) = pending.iter().position(|operation| operation.request == reply.request) else {
                return;
            };
            pending.remove(index)
        };
        if reply.code != 0 {
            reject_operation(vm, session, pending.promise, reply.code);
            match pending.operation {
                Operation::GenerateRequest => Self::finish_remote_session(vm, session, false),
                Operation::Close => {
                    if remote.close_notified.get() {
                        Self::finish_remote_session(vm, session, false);
                    } else {
                        session.state.set(State::Callable);
                        remote.settle_close_promises(vm, session, Some(reply.code));
                    }
                }
                Operation::Update => {}
            }
        } else {
            match pending.operation {
                Operation::GenerateRequest => {
                    let Ok(id) = core::str::from_utf8(&reply.bytes) else {
                        reject_operation(vm, session, pending.promise, 0);
                        Self::finish_remote_session(vm, session, false);
                        return;
                    };
                    session
                        .id
                        .replace(Utf16String::from_utf16(&id.encode_utf16().collect::<Vec<_>>()));
                    session.state.set(State::Callable);
                    session.media_keys.publish_keys();
                    pending.promise.resolve(vm, ());
                }
                Operation::Update => pending.promise.resolve(vm, ()),
                Operation::Close => {
                    remote.close_acknowledged.set(true);
                    remote.close_promises.borrow_mut(vm).push(pending.promise);
                    if remote.close_notified.get() {
                        Self::finish_remote_session(vm, session, true);
                    }
                }
            }
        }
        remote.release_root_if_idle();
    }

    fn finish_remote_session(vm: &Vm, session: Ref<Self>, closed_by_application: bool) {
        let remote = session.remote.as_ref().unwrap();
        session.state.set(State::Closed);
        remote.channel.borrow_mut().take();
        remote.expiration.set(f64::NAN);
        session.media_keys.remove_closed_session(vm, session);
        if session.statuses.replace_entries(Vec::new()) {
            Self::queue_status_change(vm, session);
        }
        let reason: &[u8] = if closed_by_application {
            b"closed-by-application"
        } else {
            b"internal-error"
        };
        session
            .closed
            .resolve(vm, Value::from_string(PrimitiveString::create_from_ascii(vm, reason)));

        loop {
            let operation = remote.pending.borrow_mut(vm).pop();
            let Some(operation) = operation else { break };
            reject_operation(vm, session, operation.promise, 0);
        }
        remote.settle_close_promises(vm, session, (!closed_by_application).then_some(0));
        remote.release_root_if_idle();
    }
}
