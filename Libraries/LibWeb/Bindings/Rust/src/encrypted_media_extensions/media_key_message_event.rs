/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use ak::Utf16String;
use core::mem::offset_of;
use libjs_rust::api::{ArrayBuffer, Gc, Realm, Trace, Vm};

use crate::bindings::WebIdlResult;
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate};
use crate::bindings::world::BrandedCallContext;
use crate::dom::event::{Event, EventInit};

#[derive(Clone, Copy)]
pub(crate) enum MediaKeyMessageType {
    LicenseRequest,
    LicenseRenewal,
    LicenseRelease,
    IndividualizationRequest,
}

pub(crate) struct MediaKeyMessageEventInit {
    pub(crate) parent: EventInit,
    pub(crate) message_type: MediaKeyMessageType,
    pub(crate) message: Gc<ArrayBuffer>,
}

#[derive(Trace)]
#[repr(C)]
pub(crate) struct MediaKeyMessageEvent {
    event: Event,
    #[gc(untraced)]
    message_type: MediaKeyMessageType,
    message: Gc<ArrayBuffer>,
}

impl Inherits<Event> for MediaKeyMessageEvent {
    const PARENT_IS_AT_START: bool = offset_of!(Self, event) == 0;

    fn parent(&self) -> &Event {
        &self.event
    }
}

impl Wrappable for MediaKeyMessageEvent {}

impl MediaKeyMessageEvent {
    fn create(vm: &Vm, realm: Gc<Realm>, name: &Utf16String, init: MediaKeyMessageEventInit) -> Ref<Self> {
        let event = Event::new::<Self>(realm, name, &init.parent);
        allocate(vm, |_| Self {
            event,
            message_type: init.message_type,
            message: init.message,
        })
    }

    pub(super) fn trusted_message(
        vm: &Vm,
        realm: Gc<Realm>,
        message_type: MediaKeyMessageType,
        message: Gc<ArrayBuffer>,
    ) -> Ref<Self> {
        let event = Self::create(
            vm,
            realm,
            &Utf16String::from_ascii(b"message"),
            MediaKeyMessageEventInit {
                parent: EventInit::default(),
                message_type,
                message,
            },
        );
        event.event.core().set_is_trusted(true);
        event
    }

    pub(crate) fn construct(
        cx: &BrandedCallContext<'_>,
        name: Utf16String,
        init: MediaKeyMessageEventInit,
    ) -> WebIdlResult<Ref<Self>> {
        Ok(Self::create(cx.vm(), cx.realm(), &name, init))
    }

    pub(crate) fn message_type(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<MediaKeyMessageType> {
        Ok(self.message_type)
    }

    pub(crate) fn message(&self, _: &BrandedCallContext<'_>) -> WebIdlResult<Gc<ArrayBuffer>> {
        Ok(self.message)
    }
}
