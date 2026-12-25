/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Utf16String;
use core::cell::RefCell;
use core::ptr::NonNull;
use libgc_api::WeakImpl;
use libjs_rust::api::{Gc, Realm, Trace, Vm};
use std::rc::Rc;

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

    pub(crate) fn create_session(
        &self,
        cx: &BrandedCallContext<'_>,
        session_type: MediaKeySessionType,
    ) -> WebIdlResult<Ref<MediaKeySession>> {
        if !self.allows_temporary_sessions || !matches!(session_type, MediaKeySessionType::Temporary) {
            return Err(Exception::Dom(
                "NotSupportedError",
                Utf16String::from_ascii(b"The selected key system configuration does not support this session type"),
            ));
        }
        Ok(MediaKeySession::create(
            cx.vm(),
            self.realm,
            self.key_system.create_temporary_session(),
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
