/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Utf16String;
use core::cell::RefCell;
use core::ptr::NonNull;
use libgc_api::WeakImpl;
use libjs_rust::api::{Gc, GcRefCell, Realm, Trace, Vm};
use libmedia_rust::sample_encryption::MAX_CLEAR_KEY_SESSIONS;
use libweb_rust::media_element_playback_manager;
use std::collections::HashSet;
use std::rc::Rc;
use zeroize::Zeroizing;

use super::key_system::KeySystem;
use super::media_key_session::MediaKeySession;
use super::media_key_system_access::MediaKeySessionType;
use crate::bindings::conversions::BufferSource;
use crate::bindings::dom_node::DomNode;
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::world::{BrandedCallContext, StoredPromise};
use crate::bindings::{Exception, WebIdlResult};

#[derive(Default)]
pub(crate) struct MediaKeysPolicy {
    pub(crate) min_hdcp_version: Option<Utf16String>,
}

#[derive(Trace)]
pub(crate) struct MediaKeys {
    realm: Gc<Realm>,
    #[gc(untraced)]
    key_system: Rc<dyn KeySystem>,
    #[gc(untraced)]
    allows_temporary_sessions: bool,
    #[gc(untraced)]
    attached_element: RefCell<Option<WeakImpl>>,
    sessions: GcRefCell<Vec<Ref<MediaKeySession>>>,
}

impl Wrappable for MediaKeys {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.realm)
    }
}

impl MediaKeys {
    pub(crate) fn create(
        vm: &Vm,
        realm: Gc<Realm>,
        key_system: Rc<dyn KeySystem>,
        allows_temporary_sessions: bool,
    ) -> Ref<Self> {
        allocate(vm, |_| Self {
            realm,
            key_system,
            allows_temporary_sessions,
            attached_element: RefCell::new(None),
            sessions: GcRefCell::new(Vec::new()),
        })
    }

    pub(crate) fn attach(&self, element: &DomNode) -> bool {
        let mut attached = self.attached_element.borrow_mut();
        if attached.as_ref().and_then(WeakImpl::cell).is_some() {
            return false;
        }
        // SAFETY: The element is a live GC cell on this thread. The weak reference does not keep it alive.
        *attached = Some(unsafe { WeakImpl::for_cell(NonNull::from(element.cell()).cast()) });
        true
    }

    pub(crate) fn detach(&self) {
        self.attached_element.borrow_mut().take();
    }

    pub(crate) fn keep_open_session(&self, vm: &Vm, session: Ref<MediaKeySession>) -> bool {
        let mut sessions = self.sessions.borrow_mut(vm);
        if sessions.len() >= MAX_CLEAR_KEY_SESSIONS {
            return false;
        }
        sessions.push(session);
        true
    }

    pub(crate) fn remove_closed_session(&self, vm: &Vm, closed: Ref<MediaKeySession>) {
        self.sessions.borrow_mut(vm).retain(|session| *session != closed);
        self.publish_keys();
    }

    pub(crate) fn publish_keys(&self) {
        let cell = self.attached_element.borrow().as_ref().and_then(WeakImpl::cell);
        if let Some(cell) = cell {
            // SAFETY: The weak cell is live on the main thread and was obtained from a media element.
            let element = unsafe { DomNode::from_cell(cell.cast().as_ref()) };
            Self::publish_for_element(&element, Some(self));
        }
    }

    pub(crate) fn publish_for_element(element: &DomNode, keys: Option<&Self>) {
        // SAFETY: The caller supplies a live media element on the main thread.
        let Some(manager) = (unsafe { media_element_playback_manager(element.cell()) }) else {
            return;
        };
        if let Some(keys) = keys.filter(|keys| keys.key_system.uses_protected_media_route()) {
            let session = keys
                .sessions
                .borrow()
                .iter()
                .find_map(|session| session.media_channel_identity().map(|id| (*session, id)));
            // Zero is a reserved identity for protected playback awaiting an open temporary session.
            let channel = Some(session.map_or(0, |(_, id)| id));
            if channel == manager.protected_cdm_channel() {
                manager.cdm_media_keys_changed();
            } else {
                let transport = session.and_then(|(session, _)| session.media_transport(element.as_ptr()));
                let connected_channel = if transport.is_some() { channel } else { Some(0) };
                manager.set_protected_cdm_channel(connected_channel, transport);
            }
            return;
        }
        if manager.protected_cdm_channel().is_some() {
            manager.set_protected_cdm_channel(None, None);
        }

        let mut entries = Zeroizing::new(Vec::new());
        if let Some(keys) = keys {
            let mut ids = HashSet::new();
            // If several sessions provide the same key ID, use the newest session that still holds it.
            for session in keys.sessions.borrow().iter().rev() {
                session.for_each_cenc_key(&mut |id, key| {
                    if ids.insert(id) {
                        entries.extend_from_slice(&id);
                        entries.extend_from_slice(key);
                    }
                });
            }
        }
        manager.set_clear_keys(entries.to_vec());
    }

    pub(crate) fn create_session(
        this: &Ref<Self>,
        cx: &BrandedCallContext<'_>,
        session_type: MediaKeySessionType,
    ) -> WebIdlResult<Ref<MediaKeySession>> {
        if !this.allows_temporary_sessions || !matches!(session_type, MediaKeySessionType::Temporary) {
            return Err(Exception::Dom(
                "NotSupportedError",
                Utf16String::from_ascii(b"The selected key system configuration does not support this session type"),
            ));
        }
        Ok(MediaKeySession::create(
            cx.vm(),
            this.realm,
            *this,
            this.key_system.create_temporary_session(),
        ))
    }

    pub(crate) fn set_server_certificate(
        &self,
        cx: &BrandedCallContext<'_>,
        promise: StoredPromise,
        _: BufferSource,
    ) -> WebIdlResult<()> {
        // Clear Key does not use server certificates.
        promise.resolve(cx.vm(), false);
        Ok(())
    }

    pub(crate) fn get_status_for_policy(
        &self,
        cx: &BrandedCallContext<'_>,
        promise: StoredPromise,
        policy: MediaKeysPolicy,
    ) -> WebIdlResult<()> {
        let _ = policy.min_hdcp_version;
        promise.reject_with_exception(
            cx.vm(),
            Exception::Dom(
                "NotSupportedError",
                Utf16String::from_ascii(b"Output protection queries are unavailable for this key system"),
            ),
        );
        Ok(())
    }
}
