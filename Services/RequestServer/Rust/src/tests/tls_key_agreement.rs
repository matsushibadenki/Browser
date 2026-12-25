/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use std::ffi::CStr;
use std::sync::mpsc;

use libhttp_rust::cache::CacheMode;

use super::certificate_exceptions::{CA_CERTIFICATE, DEVICE_NAME_CERTIFICATE, DEVICE_NAME_KEY, run_test_trusting};
use super::harness::start_request;
use super::tls_server::{ApplicationProtocol, TlsServer};
use crate::ipc_types::{HTTP_CacheMode, HTTP_Cookie_IncludeCredentials, RequestServer_SiteBinding, request_server};
use crate::openssl_sys::{OPENSSL_version_major, OPENSSL_version_minor};

fn verify_group(groups: &CStr, expected: &CStr) {
    run_test_trusting(CA_CERTIFICATE, async |mut service| {
        let (send_group, receive_group) = mpsc::channel();
        let server = TlsServer::start_with_groups(
            DEVICE_NAME_CERTIFICATE,
            DEVICE_NAME_KEY,
            ApplicationProtocol::Unnegotiated,
            Some(groups),
            move |stream| {
                if stream.read_request_head().is_none() {
                    return;
                }
                let group = stream.negotiated_group().map(CStr::to_owned);
                let _ = send_group.send(group);
                stream.write_all(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            },
        );
        let mut client = service.connect_client(RequestServer_SiteBinding::Unrestricted).await;
        client.post(request_server::messages::StartRequest {
            cache_mode: HTTP_CacheMode(CacheMode::NoStore),
            include_credentials: HTTP_Cookie_IncludeCredentials::No,
            ..start_request(1, &format!("https://device.test:{}/", server.port()))
        });
        let finished = client.wait_for_request_finished(1).await;
        assert_eq!(finished.network_error, None, "TLS request with {groups:?}");
        let negotiated = receive_group
            .try_recv()
            .expect("the server recorded the key agreement group")
            .expect("OpenSSL negotiated a named group");
        assert!(
            negotiated.to_bytes().eq_ignore_ascii_case(expected.to_bytes()),
            "expected {expected:?} with {groups:?}, negotiated {negotiated:?}"
        );
    });
}

#[test]
fn negotiates_hybrid_key_agreement() {
    // SAFETY: These functions only report the version of the linked library.
    if unsafe { (OPENSSL_version_major(), OPENSSL_version_minor()) } < (3, 5) {
        eprintln!("The hybrid key agreement test requires OpenSSL 3.5 or later");
        return;
    }
    verify_group(c"X25519MLKEM768", c"X25519MLKEM768");
    verify_group(c"X25519:X25519MLKEM768", c"X25519MLKEM768");
}

#[test]
fn negotiates_classical_key_agreement_with_classical_only_peer() {
    verify_group(c"X25519", c"X25519");
}
