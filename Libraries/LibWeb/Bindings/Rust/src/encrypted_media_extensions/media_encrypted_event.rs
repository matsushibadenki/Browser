/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Utf16String;
use core::ffi::c_void;
use core::mem::offset_of;
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, Gc, Realm, Trace, Vm};

use crate::bindings::WebIdlResult;
use crate::bindings::event_target::CppEventTarget;
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate, with_temporary_execution_context_and_callbacks};
use crate::bindings::world::BrandedCallContext;
use crate::dom::element::CppElement;
use crate::dom::event::{Event, EventInit};

pub(crate) struct MediaEncryptedEventInit {
    pub(crate) parent: EventInit,
    pub(crate) init_data_type: Utf16String,
    pub(crate) init_data: Option<Gc<ArrayBuffer>>,
}

#[derive(Trace)]
#[repr(C)]
pub(crate) struct MediaEncryptedEvent {
    event: Event,
    #[gc(untraced)]
    init_data_type: Utf16String,
    init_data: Option<Gc<ArrayBuffer>>,
}

impl Inherits<Event> for MediaEncryptedEvent {
    const PARENT_IS_AT_START: bool = offset_of!(Self, event) == 0;

    fn parent(&self) -> &Event {
        &self.event
    }
}

impl Wrappable for MediaEncryptedEvent {}

impl MediaEncryptedEvent {
    fn create(vm: &Vm, realm: Gc<Realm>, name: &Utf16String, init: MediaEncryptedEventInit) -> Ref<Self> {
        let event = Event::new::<Self>(realm, name, &init.parent);
        allocate(vm, |_| Self {
            event,
            init_data_type: init.init_data_type,
            init_data: init.init_data,
        })
    }

    pub(crate) fn construct(
        cx: &BrandedCallContext<'_>,
        name: Utf16String,
        init: MediaEncryptedEventInit,
    ) -> WebIdlResult<Ref<Self>> {
        Ok(Self::create(cx.vm(), cx.realm(), &name, init))
    }

    pub(crate) fn init_data_type(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<Utf16String> {
        Ok(self.init_data_type.clone())
    }

    pub(crate) fn init_data(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<Option<Gc<ArrayBuffer>>> {
        Ok(self.init_data)
    }
}

/// Dispatch the task prepared by HTMLMediaElement. A null data pointer represents redacted initialization data.
///
/// # Safety
/// `element` is a live HTMLMediaElement on the main thread. If nonnull, `data` spans `size` bytes for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_eme_fire_encrypted(element: *mut c_void, data: *const u8, size: usize) {
    // SAFETY: The element and its EventTarget base start at the same address.
    let (element, target) = unsafe { (CppElement::from_raw(element), CppEventTarget::from_raw(element)) };
    let realm = element.relevant_settings_object().realm();
    let vm = Vm::of_this_thread();
    with_temporary_execution_context_and_callbacks(realm, || {
        let (init_data_type, init_data) = if data.is_null() {
            (Utf16String::from_ascii(b""), None)
        } else {
            // SAFETY: The caller keeps the bytes alive until dispatch returns.
            let bytes = unsafe { core::slice::from_raw_parts(data, size) };
            (
                Utf16String::from_ascii(b"cenc"),
                Some(ArrayBuffer::create_from_bytes(vm, realm, bytes, ArrayBufferShared::No)),
            )
        };
        let event = MediaEncryptedEvent::create(
            vm,
            realm,
            &Utf16String::from_ascii(b"encrypted"),
            MediaEncryptedEventInit {
                parent: EventInit::default(),
                init_data_type,
                init_data,
            },
        );
        event.event.core().set_is_trusted(true);
        target.dispatch_event(event);
    });
}
