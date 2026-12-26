/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Utf16String;
use core::cell::{Cell, RefCell};
use core::ffi::c_void;
use core::ptr::NonNull;
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, Gc, PrimitiveString, Realm, Trace, Value, Vm};
use libmedia_rust::containers::isobmff::pssh::MAXIMUM_INIT_DATA_BYTES;
use libweb_rust::crypto::crypto::generate_random_uuid;
use std::rc::Rc;
use zeroize::Zeroizing;

mod remote;
pub(crate) use remote::test_key_system_available;

use super::media_key_message_event::MediaKeyMessageEvent;
use super::media_key_status_map::{KeyId, MediaKeyStatusMap};
use super::media_keys::MediaKeys;
use crate::bindings::conversions::BufferSource;
use crate::bindings::event_target::{CppEventTarget, GetTheParent};
use crate::bindings::interface::{Ref, Wrappable, allocate, with_temporary_execution_context_and_callbacks};
use crate::bindings::promise::{TaskSource, queue_a_global_task};
use crate::bindings::world::{self, BrandedCallContext, StoredPromise};
use crate::bindings::{Exception, WebIdlResult};
use crate::dom::event::Event;
use crate::webidl::quota_exceeded_error;

/// The in-process Clear Key backend consumes only page-supplied keys.
/// A licensed CDM must instead run in an isolated helper with its own asynchronous session state.
pub(crate) trait TemporaryLicenseSession {
    fn license_request(&mut self, kind: InitDataType, data: &[u8]) -> Result<Vec<u8>, LicenseRequestError>;
    fn update_license(&mut self, response: &[u8]) -> Result<Vec<KeyId>, ()>;
    fn clear_license(&mut self);
    fn for_each_cenc_key(&self, visit: &mut dyn FnMut([u8; 16], &[u8]));
}

#[derive(Clone, Copy, Trace)]
pub(crate) enum InitDataType {
    KeyIds,
    Cenc,
}

pub(crate) enum LicenseRequestError {
    Invalid,
    Unsupported,
}

#[allow(
    dead_code,
    reason = "the generated EME conversion covers CDM close reasons not produced by Clear Key"
)]
pub(crate) enum MediaKeySessionClosedReason {
    InternalError,
    ClosedByApplication,
    ReleaseAcknowledged,
    HardwareContextReset,
    ResourceEvicted,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Uninitialized,
    Initializing,
    Callable,
    Closing,
    Closed,
}

#[derive(Clone, Trace)]
struct LicenseInput {
    #[gc(untraced)]
    bytes: Rc<Zeroizing<Vec<u8>>>,
}

#[derive(Clone, Trace)]
struct SessionTask<C: Trace + Clone + 'static> {
    session: Ref<MediaKeySession>,
    captures: C,
    #[gc(untraced)]
    steps: fn(&Vm, Ref<MediaKeySession>, C),
}

fn queue_session_task<C: Trace + Clone + 'static>(
    vm: &Vm,
    session: Ref<MediaKeySession>,
    captures: C,
    steps: fn(&Vm, Ref<MediaKeySession>, C),
) {
    queue_a_global_task(
        vm,
        session.realm.global_object(),
        TaskSource::DOMManipulation,
        SessionTask {
            session,
            captures,
            steps,
        },
        |vm, task| {
            with_temporary_execution_context_and_callbacks(task.session.realm, || {
                (task.steps)(vm, task.session, task.captures);
            });
        },
    );
}

impl LicenseInput {
    fn copy_from(source: BufferSource) -> Result<Self, Exception> {
        // SAFETY: Copying the bounded span does not run JS or allocate GC cells.
        unsafe {
            source.with_bytes(|bytes| {
                if bytes.is_empty() {
                    return Err(Exception::type_error("Encrypted media input must not be empty"));
                }
                if bytes.len() > MAXIMUM_INIT_DATA_BYTES {
                    return Err(Exception::type_error("Encrypted media input is too large"));
                }
                Ok(Self {
                    bytes: Rc::new(Zeroizing::new(bytes.to_vec())),
                })
            })
        }
    }
}

#[derive(Trace)]
pub(crate) struct MediaKeySession {
    target: CppEventTarget,
    realm: Gc<Realm>,
    closed: StoredPromise,
    statuses: Ref<MediaKeyStatusMap>,
    media_keys: Ref<MediaKeys>,
    #[gc(untraced)]
    id: RefCell<Utf16String>,
    #[gc(untraced)]
    state: Cell<State>,
    #[gc(untraced)]
    backend: RefCell<Option<Box<dyn TemporaryLicenseSession>>>,
    remote: Option<remote::RemoteState>,
}

impl Wrappable for MediaKeySession {
    const TRACED_ON_OWNER_THREAD_ONLY: bool = true;

    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.realm)
    }

    fn cpp_parent(&self) -> Option<NonNull<c_void>> {
        self.target.as_cpp_parent()
    }
}

impl GetTheParent for MediaKeySession {
    fn get_the_parent(&self) -> Option<CppEventTarget> {
        None
    }
}

fn state_error() -> Exception {
    Exception::Dom(
        "InvalidStateError",
        Utf16String::from_ascii(b"The key session is not in the required state"),
    )
}

fn unsupported_init_data() -> Exception {
    Exception::Dom(
        "NotSupportedError",
        Utf16String::from_ascii(b"Unsupported initialization data"),
    )
}

impl MediaKeySession {
    pub(crate) fn create(
        vm: &Vm,
        realm: Gc<Realm>,
        media_keys: Ref<MediaKeys>,
        backend: Option<Box<dyn TemporaryLicenseSession>>,
    ) -> Ref<Self> {
        let statuses = MediaKeyStatusMap::create(vm);
        let closed = StoredPromise::create(vm, realm);
        let remote = backend.is_none().then(remote::RemoteState::default);
        let session = allocate(vm, |_| Self {
            target: CppEventTarget::new(),
            realm,
            id: RefCell::new(Utf16String::from_ascii(b"")),
            state: Cell::new(State::Uninitialized),
            closed,
            statuses,
            media_keys,
            backend: RefCell::new(backend),
            remote,
        });
        session.target.set_owner(session);
        session
    }

    pub(crate) fn session_id(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<Utf16String> {
        Ok(self.id.borrow().clone())
    }

    pub(crate) fn expiration(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<f64> {
        Ok(self.remote.as_ref().map_or(f64::NAN, remote::RemoteState::expiration))
    }

    pub(crate) fn closed<'w>(&self, cx: &mut BrandedCallContext<'w>) -> WebIdlResult<world::Promise<'w>> {
        Ok(self.closed.load(cx))
    }

    pub(crate) fn key_statuses(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<Ref<MediaKeyStatusMap>> {
        Ok(self.statuses)
    }

    pub(crate) fn generate_request(
        this: &Ref<Self>,
        cx: &BrandedCallContext<'_>,
        promise: StoredPromise,
        data_type: Utf16String,
        data: BufferSource,
    ) -> WebIdlResult<()> {
        let vm = cx.vm();
        if this.state.get() != State::Uninitialized {
            promise.reject_with_exception(vm, state_error());
            return Ok(());
        }
        this.state.set(State::Initializing);
        if data_type.is_empty() {
            promise.reject_with_exception(vm, Exception::type_error("The initialization data type is empty"));
            return Ok(());
        }
        let input = match LicenseInput::copy_from(data) {
            Ok(input) => input,
            Err(error) => {
                promise.reject_with_exception(vm, error);
                return Ok(());
            }
        };
        if this.remote.is_some() {
            if data_type != "cenc" {
                promise.reject_with_exception(vm, unsupported_init_data());
            } else {
                queue_session_task(vm, *this, (promise, input), |vm, session, (promise, input)| {
                    Self::generate_remote_request(vm, session, promise, &input.bytes);
                });
            }
            return Ok(());
        }
        let kind = if data_type == "keyids" {
            InitDataType::KeyIds
        } else if data_type == "cenc" {
            InitDataType::Cenc
        } else {
            promise.reject_with_exception(vm, unsupported_init_data());
            return Ok(());
        };

        queue_session_task(
            vm,
            *this,
            (promise, input, kind),
            |vm, session, (promise, input, kind)| {
                let request = session
                    .backend
                    .borrow_mut()
                    .as_mut()
                    .expect("an initializing session has a backend")
                    .license_request(kind, &input.bytes);
                let request = match request {
                    Ok(request) => request,
                    Err(error) => {
                        let exception = match error {
                            LicenseRequestError::Invalid => {
                                Exception::type_error("Invalid Clear Key initialization data")
                            }
                            LicenseRequestError::Unsupported => unsupported_init_data(),
                        };
                        promise.reject_with_exception(vm, exception);
                        return;
                    }
                };
                if !session.media_keys.keep_open_session(vm, session) {
                    let error = quota_exceeded_error::create(
                        session.realm,
                        Utf16String::from_ascii(b"Too many open media key sessions"),
                    );
                    promise.reject(vm, Value::from_object(error));
                    return;
                }
                session.id.replace(generate_random_uuid());
                session.state.set(State::Callable);
                queue_session_task(vm, session, request, |vm, session, request| {
                    if session.state.get() != State::Callable {
                        return;
                    }
                    let message = ArrayBuffer::create_from_bytes(vm, session.realm, &request, ArrayBufferShared::No);
                    session.target.dispatch_event(MediaKeyMessageEvent::trusted_message(
                        vm,
                        session.realm,
                        super::media_key_message_event::MediaKeyMessageType::LicenseRequest,
                        message,
                    ));
                });
                promise.resolve(vm, ());
            },
        );
        Ok(())
    }

    pub(crate) fn load(&self, cx: &BrandedCallContext<'_>, promise: StoredPromise, _: Utf16String) -> WebIdlResult<()> {
        let error = if self.state.get() == State::Uninitialized {
            self.state.set(State::Initializing);
            Exception::type_error("Temporary key sessions cannot be loaded from storage")
        } else {
            state_error()
        };
        promise.reject_with_exception(cx.vm(), error);
        Ok(())
    }

    pub(crate) fn update(
        this: &Ref<Self>,
        cx: &BrandedCallContext<'_>,
        promise: StoredPromise,
        response: BufferSource,
    ) -> WebIdlResult<()> {
        let vm = cx.vm();
        if this.state.get() != State::Callable {
            promise.reject_with_exception(vm, state_error());
            return Ok(());
        }
        let input = match LicenseInput::copy_from(response) {
            Ok(input) => input,
            Err(error) => {
                promise.reject_with_exception(vm, error);
                return Ok(());
            }
        };
        if this.remote.is_some() {
            queue_session_task(vm, *this, (promise, input), |vm, session, (promise, input)| {
                Self::update_remote_license(vm, session, promise, &input.bytes);
            });
            return Ok(());
        }
        queue_session_task(vm, *this, (promise, input), |vm, session, (promise, input)| {
            let Some(result) = session
                .backend
                .borrow_mut()
                .as_mut()
                .map(|cdm| cdm.update_license(&input.bytes))
            else {
                promise.reject_with_exception(vm, state_error());
                return;
            };
            let Ok(ids) = result else {
                promise.reject_with_exception(vm, Exception::type_error("Invalid Clear Key license response"));
                return;
            };
            session.media_keys.publish_keys();
            if session.statuses.set_usable_keys(ids) {
                Self::queue_status_change(vm, session);
            }
            promise.resolve(vm, ());
        });
        Ok(())
    }

    pub(crate) fn remove(this: &Ref<Self>, cx: &BrandedCallContext<'_>, promise: StoredPromise) -> WebIdlResult<()> {
        let vm = cx.vm();
        if this.state.get() != State::Callable {
            promise.reject_with_exception(vm, state_error());
            return Ok(());
        }
        if this.remote.is_some() {
            promise.reject_with_exception(
                vm,
                Exception::Dom(
                    "NotSupportedError",
                    Utf16String::from_ascii(b"Removing a CDM license is unavailable"),
                ),
            );
            return Ok(());
        }
        queue_session_task(vm, *this, promise, |vm, session, promise| {
            let Some(()) = session
                .backend
                .borrow_mut()
                .as_mut()
                .map(|backend| backend.clear_license())
            else {
                promise.reject_with_exception(vm, state_error());
                return;
            };
            session.media_keys.publish_keys();
            if session.statuses.set_usable_keys(Vec::new()) {
                Self::queue_status_change(vm, session);
            }
            promise.resolve(vm, ());
        });
        Ok(())
    }

    pub(crate) fn close(this: &Ref<Self>, cx: &BrandedCallContext<'_>, promise: StoredPromise) -> WebIdlResult<()> {
        let vm = cx.vm();
        if this.remote.is_some() {
            Self::close_remote_session(vm, *this, promise);
            return Ok(());
        }
        match this.state.get() {
            State::Closing | State::Closed => promise.resolve(vm, ()),
            State::Callable => {
                this.state.set(State::Closing);
                queue_session_task(vm, *this, promise, |vm, session, promise| {
                    session.backend.borrow_mut().take();
                    session.media_keys.remove_closed_session(vm, session);
                    session.state.set(State::Closed);
                    if session.statuses.set_usable_keys(Vec::new()) {
                        Self::queue_status_change(vm, session);
                    }
                    session.closed.resolve(
                        vm,
                        Value::from_string(PrimitiveString::create_from_ascii(vm, b"closed-by-application")),
                    );
                    promise.resolve(vm, ());
                });
            }
            _ => promise.reject_with_exception(vm, state_error()),
        }
        Ok(())
    }

    pub(super) fn media_channel_identity(&self) -> Option<usize> {
        if self.state.get() != State::Callable {
            return None;
        }
        self.remote.as_ref()?.media_channel_identity()
    }

    pub(super) fn media_transport(&self, element: *mut c_void) -> Option<libipc_rust::TransportHandle> {
        self.remote.as_ref()?.media_transport(element)
    }

    pub(crate) fn for_each_cenc_key(&self, visit: &mut dyn FnMut([u8; 16], &[u8])) {
        if let Some(backend) = self.backend.borrow().as_ref() {
            backend.for_each_cenc_key(visit);
        }
    }

    fn queue_status_change(vm: &Vm, session: Ref<Self>) {
        queue_session_task(vm, session, (), |_, session, ()| {
            let event = Event::create(session.realm, "keystatuseschange", false, false, false);
            event.core().set_is_trusted(true);
            session.target.dispatch_event(event);
        });
    }
}
