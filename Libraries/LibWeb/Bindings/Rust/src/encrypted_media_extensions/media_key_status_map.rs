/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::cell::RefCell;
use libjs_rust::api::{Trace, Value, Vm};

#[cfg(web_idl_bindings)]
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, ThrowCompletionOr};

use crate::bindings::WebIdlResult;
use crate::bindings::conversions::BufferSource;
#[cfg(web_idl_bindings)]
use crate::bindings::conversions::ToJs;
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::world::BrandedCallContext;

#[derive(Clone, PartialEq, Eq)]
pub(crate) struct KeyId(pub(crate) Vec<u8>);

#[derive(Clone, Copy, PartialEq, Eq)]
#[allow(
    dead_code,
    reason = "the generated EME conversion covers statuses not produced by Clear Key"
)]
pub(crate) enum MediaKeyStatus {
    Usable,
    Expired,
    Released,
    OutputRestricted,
    OutputDownscaled,
    UsableInFuture,
    StatusPending,
    InternalError,
}

#[derive(Trace)]
pub(crate) struct MediaKeyStatusMap {
    #[gc(untraced)]
    entries: RefCell<Vec<(KeyId, MediaKeyStatus)>>,
}

impl Wrappable for MediaKeyStatusMap {}

impl MediaKeyStatusMap {
    pub(crate) fn create(vm: &Vm) -> Ref<Self> {
        allocate(vm, |_| Self {
            entries: RefCell::new(Vec::new()),
        })
    }

    pub(crate) fn set_usable_keys(&self, ids: Vec<KeyId>) -> bool {
        let new = ids
            .into_iter()
            .map(|id| (id, MediaKeyStatus::Usable))
            .collect::<Vec<_>>();
        self.replace_entries(new)
    }

    pub(super) fn replace_entries(&self, new: Vec<(KeyId, MediaKeyStatus)>) -> bool {
        if *self.entries.borrow() == new {
            return false;
        }
        self.entries.replace(new);
        true
    }

    pub(crate) fn size(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<u32> {
        Ok(self.entries.borrow().len() as u32)
    }

    fn status_of(&self, key_id: BufferSource) -> Option<MediaKeyStatus> {
        // SAFETY: The lookup only compares bytes and does not run JS or allocate GC cells.
        unsafe {
            key_id.with_bytes(|bytes| {
                self.entries
                    .borrow()
                    .iter()
                    .find(|(id, _)| id.0 == bytes)
                    .map(|(_, status)| *status)
            })
        }
    }

    pub(crate) fn has(&self, _: &BrandedCallContext<'_>, key_id: BufferSource) -> WebIdlResult<bool> {
        Ok(self.status_of(key_id).is_some())
    }

    pub(crate) fn get(&self, cx: &BrandedCallContext<'_>, key_id: BufferSource) -> WebIdlResult<Value> {
        let Some(status) = self.status_of(key_id) else {
            return Ok(Value::UNDEFINED);
        };
        #[cfg(web_idl_bindings)]
        return Ok(status.to_js(cx)?);
        #[cfg(not(web_idl_bindings))]
        {
            let _ = (cx, status);
            unreachable!("only the generated bindings call this method")
        }
    }
}

#[cfg(web_idl_bindings)]
impl ToJs for KeyId {
    fn to_js(self, cx: &BrandedCallContext<'_>) -> ThrowCompletionOr<Value> {
        ArrayBuffer::create_from_bytes(cx.vm(), cx.realm(), &self.0, ArrayBufferShared::No).to_js(cx)
    }
}

#[cfg(web_idl_bindings)]
impl crate::bindings::iterable::PairIterable for MediaKeyStatusMap {
    type Key = KeyId;
    type Value = MediaKeyStatus;
    type Target = Ref<Self>;

    fn iteration_target(
        _: &BrandedCallContext<'_>,
        wrapper: libjs_rust::api::Gc<libjs_rust::api::Object>,
        _: crate::bindings::iterable::IterationKind,
    ) -> Self::Target {
        crate::bindings::interface::implementation_of(wrapper)
    }

    fn value_pairs_to_iterate_over(
        target: &Self::Target,
    ) -> impl core::ops::Deref<Target = [(Self::Key, Self::Value)]> + '_ {
        core::cell::Ref::map(target.entries.borrow(), Vec::as_slice)
    }
}
