/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use std::ffi::c_void;

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use crate::web_extensions::zip_archive::ZipArchive;

const MAX_ARCHIVE_BYTES: usize = 32 * 1024 * 1024;
const MAX_BOOKMARK_BYTES: u64 = 16 * 1024 * 1024;

fn bookmark_document(bytes: &[u8]) -> Option<Vec<u8>> {
    if bytes.len() > MAX_ARCHIVE_BYTES {
        return None;
    }
    let archive = ZipArchive::new(bytes.to_vec()).ok()?;
    // Safari places a single bookmark HTML document in the archive root, with a localized name.
    let mut candidates = archive.file_names().filter(|name| {
        !name.contains('/')
            && !name.starts_with('.')
            && name
                .rsplit_once('.')
                .is_some_and(|(_, ext)| ext.eq_ignore_ascii_case("html"))
    });
    let name = candidates.next()?;
    if candidates.next().is_some() || archive.file_length(name)? > MAX_BOOKMARK_BYTES {
        return None;
    }
    archive.read(name)?.ok()
}

/// # Safety
/// The input bytes must be live for the call. The callback must copy any bytes it retains.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_view_read_bookmark_archive(
    archive: FfiBytes,
    context: *mut c_void,
    callback: unsafe extern "C" fn(*mut c_void, FfiBytes),
) -> bool {
    abort_on_panic(|| {
        // SAFETY: The caller provides the bytes for this call.
        let Some(document) = bookmark_document(unsafe { archive.as_slice() }) else {
            return false;
        };
        // SAFETY: The caller provides a callback that may borrow the document until it returns.
        unsafe { callback(context, FfiBytes::from_slice(&document)) };
        true
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::web_extensions::zip_archive::tests::{TestEntry, archive_of};

    #[test]
    fn reads_a_localized_document_without_reading_other_exported_data() {
        let html = b"<!DOCTYPE NETSCAPE-Bookmark-file-1><DL><DT><A HREF='https://example.net/'>Example</A></DL>";
        let mut credentials = TestEntry::new("Passwords.csv", b"unrelated", true);
        credentials.crc32 = Some(0); // Reading this entry would fail its checksum.
        let archive = archive_of(&[
            TestEntry::new("ブックマーク.html", html, true),
            TestEntry::new("Default/History.json", b"{}", false),
            credentials,
        ]);
        assert_eq!(bookmark_document(&archive).as_deref(), Some(html.as_slice()));
    }

    #[test]
    fn rejects_missing_ambiguous_and_corrupt_bookmark_documents() {
        let missing = archive_of(&[TestEntry::new("Default/Bookmarks.html", b"nested", false)]);
        assert!(bookmark_document(&missing).is_none());
        let ambiguous = archive_of(&[
            TestEntry::new("Bookmarks.html", b"one", false),
            TestEntry::new("Another.html", b"two", false),
        ]);
        assert!(bookmark_document(&ambiguous).is_none());
        let mut corrupt = TestEntry::new("Bookmarks.html", b"data", true);
        corrupt.crc32 = Some(0);
        assert!(bookmark_document(&archive_of(&[corrupt])).is_none());
    }
}
