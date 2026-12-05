//! Local `.alproj` input (DESIGN.md §10.1). Only the descriptor is UTF-8 here;
//! member bytes belong to the lexer.

use std::collections::HashSet;
use std::ffi::CString;
use std::fmt::Display;
use std::fs::{File, Metadata};
use std::io::{self, Read};
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::unix::fs::OpenOptionsExt;

use serde::Deserialize;
use serde_json::{json, value::RawValue};

use crate::output::{EXIT_USAGE, Failure};

const FORMAT: &str = "agentlang.project/v1";
const MAX_MANIFEST_BYTES: usize = 65_536;
const MAX_SOURCES: usize = 256;
const MAX_SOURCE_BYTES: usize = 8 * 1024 * 1024;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Manifest<'a> {
    format: String,
    // Decode each entry at its own index, including errors on non-string values.
    #[serde(borrow)]
    sources: Vec<&'a RawValue>,
}

fn invalid(path: &str, reason: &str, message: impl Display) -> Failure {
    Failure::new(EXIT_USAGE, "E_USAGE", format!("invalid project {path}: {message}"),
        json!({"path": path, "reason": reason}))
}

fn limit(path: &str, bound: &str, message: impl Display) -> Failure {
    invalid(path, "limit", message).with_detail("limit", bound.into())
}

fn source_names(path: &str, bytes: &[u8]) -> Result<Vec<String>, Failure> {
    let text = std::str::from_utf8(bytes).map_err(|e| invalid(path, "schema", e))?;
    // Serde also accepts positional arrays for a derived struct; the manifest is an object.
    if !text.trim_start().starts_with('{') {
        return Err(invalid(path, "schema", "expected a JSON object"));
    }
    let manifest: Manifest = serde_json::from_str(text).map_err(|e| invalid(path, "schema", e))?;
    if manifest.format != FORMAT {
        return Err(invalid(path, "schema", format_args!("expected format {FORMAT}")));
    }
    let count = manifest.sources.len();
    if !(1..=MAX_SOURCES).contains(&count) {
        let error = limit(path, "source_count", format_args!("expected 1–{MAX_SOURCES} sources"));
        return Err(if count == 0 { error } else { error.with_detail("index", MAX_SOURCES.into()) });
    }
    let mut names = Vec::with_capacity(count);
    for (index, raw) in manifest.sources.into_iter().enumerate() {
        let name: String = serde_json::from_str(raw.get()).map_err(|_| {
            invalid(path, "schema", format_args!("sources[{index}] must be a string"))
                .with_detail("index", index.into())
        })?;
        let valid = name.strip_suffix(".al").is_some_and(|stem| stem.split('/').all(|part| {
            !part.is_empty() && part.bytes().all(|b| b.is_ascii_alphanumeric() || matches!(b, b'_' | b'-'))
        }));
        if !valid {
            return Err(invalid(path, "path", format_args!("invalid .al path at sources[{index}]"))
                .with_detail("index", index.into()));
        }
        names.push(name);
    }
    let mut seen = HashSet::with_capacity(count);
    for (index, name) in names.iter().enumerate() {
        if !seen.insert(name) {
            return Err(invalid(path, "duplicate", format_args!("sources[{index}] repeats {name}"))
                .with_detail("index", index.into()));
        }
    }
    Ok(names)
}

fn open_at(dir: &File, name: &str, flags: libc::c_int) -> io::Result<File> {
    let name = CString::new(name)?;
    let flags = flags | libc::O_PATH | libc::O_CLOEXEC | libc::O_NOFOLLOW;
    // SAFETY: dir and the NUL-terminated name live through openat; no creation flag needs a mode.
    let fd = unsafe { libc::openat(dir.as_raw_fd(), name.as_ptr(), flags) };
    if fd < 0 { return Err(io::Error::last_os_error()); }
    // SAFETY: a successful openat returns a new descriptor owned by this File.
    Ok(unsafe { File::from_raw_fd(fd) })
}

// Pin each directory before looking up its child, and the leaf before opening it for I/O.
fn read_at(root: &File, mut name: &str, budget: usize) -> io::Result<(Vec<u8>, Metadata)> {
    let mut dir = root;
    let mut child;
    while let Some((part, rest)) = name.split_once('/') {
        child = open_at(dir, part, libc::O_DIRECTORY)?;
        dir = &child;
        name = rest;
    }
    let entry = open_at(dir, name, 0)?;
    let metadata = entry.metadata()?;
    if !metadata.is_file() {
        return Err(io::Error::new(io::ErrorKind::InvalidInput, "expected a regular file"));
    }
    // O_PATH does not open a device or FIFO for I/O. Reopen only the pinned regular file.
    let file = File::open(format!("/proc/self/fd/{}", entry.as_raw_fd()))?;
    let mut bytes = Vec::new();
    file.take(budget as u64 + 1).read_to_end(&mut bytes)?;
    Ok((bytes, metadata))
}

/// Returns `(diagnostic label, original bytes)` in manifest order, ready for `parse_project`.
/// The caller selects the manifest; no other program input is discovered or reopened.
pub fn read_project(path: &str) -> Result<Vec<(String, Vec<u8>)>, Failure> {
    read_project_recorded(path, |_, _| {})
}

pub(crate) fn read_project_recorded(
    path: &str, mut record: impl FnMut(&str, Metadata),
) -> Result<Vec<(String, Vec<u8>)>, Failure> {
    // Keep the supplied directory spelling (including its separator) for member diagnostics.
    let (parent, leaf) = path.split_at(path.rfind('/').map_or(0, |slash| slash + 1));
    let manifest_io = |e| Failure::io(path, "read", &e);
    let root = File::options().read(true).custom_flags(libc::O_PATH | libc::O_DIRECTORY)
        .open(if parent.is_empty() { "." } else { parent }).map_err(manifest_io)?;
    let (bytes, metadata) = read_at(&root, leaf, MAX_MANIFEST_BYTES).map_err(manifest_io)?;
    if bytes.len() > MAX_MANIFEST_BYTES {
        return Err(limit(path, "manifest_bytes", format_args!("manifest exceeds {MAX_MANIFEST_BYTES} bytes")));
    }
    let names = source_names(path, &bytes)?;
    record(path, metadata);
    let mut members = Vec::with_capacity(names.len());
    let mut remaining = MAX_SOURCE_BYTES;
    for (index, name) in names.into_iter().enumerate() {
        let result = read_at(&root, &name, remaining);
        let label = if parent.is_empty() { name } else { format!("{parent}{name}") };
        let (bytes, metadata) = result.map_err(|e| Failure::io(label.as_str(), "read", &e))?;
        if bytes.len() > remaining {
            return Err(limit(path, "source_bytes", format_args!("sources exceed {MAX_SOURCE_BYTES} bytes at index {index}"))
                .with_detail("index", index.into()));
        }
        remaining -= bytes.len();
        record(&label, metadata);
        members.push((label, bytes));
    }
    Ok(members)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::output::{EXIT_DIAGNOSTICS, EXIT_TARGET};
    use crate::pipeline::Scratch;
    use std::fs::{self, FileTimes};
    use std::os::unix::fs::{PermissionsExt, symlink};
    use std::path::Path;
    use std::sync::mpsc;
    use std::time::{Duration, UNIX_EPOCH};

    fn manifest(path: &Path, names: impl serde::Serialize) {
        fs::write(path, serde_json::to_vec(&json!({"sources": names, "format": FORMAT})).unwrap()).unwrap();
    }

    fn read(path: &Path) -> Result<Vec<(String, Vec<u8>)>, Failure> {
        read_project(path.to_str().unwrap())
    }

    fn usage(path: &Path, reason: &str, index: Option<usize>) -> Failure {
        let e = read(path).unwrap_err();
        assert_eq!((e.code.as_str(), e.exit), ("E_USAGE", EXIT_USAGE), "{e:?}");
        assert_eq!(e.details["path"], json!(path));
        assert_eq!(e.details["reason"], reason);
        assert_eq!(e.details.get("index").cloned(), index.map(|i| json!(i)));
        e
    }

    fn assert_io(e: Failure, path: &Path) {
        assert_eq!((e.code.as_str(), e.exit), ("E_IO", EXIT_TARGET), "{e:?}");
        assert_eq!(e.details["path"], json!(path));
    }

    #[test]
    fn ordered_nested_sources_keep_their_bytes_and_selected_parent() {
        let tmp = Scratch::new("project-input").unwrap();
        let root = tmp.0.join("project");
        let selected = tmp.0.join("selected");
        fs::create_dir_all(root.join("Queue-1/_ops")).unwrap();
        symlink(&root, &selected).unwrap(); // The selected manifest's parent may be a link.
        assert_ne!(std::env::current_dir().unwrap(), root);
        let path = selected.join("work.alproj");
        let bad = b"// hi\n\xff";
        fs::write(root.join("Queue-1/_ops/Z_9.al"), bad).unwrap();
        fs::write(root.join("a.al"), b"// no newline").unwrap();
        manifest(&path, ["Queue-1/_ops/Z_9.al", "a.al"]);
        let members = read(&path).unwrap();
        let label = selected.join("Queue-1/_ops/Z_9.al");
        assert_eq!(members[0], (label.to_str().unwrap().to_owned(), bad.to_vec()));
        assert_eq!(members[1], (selected.join("a.al").to_str().unwrap().to_owned(), b"// no newline".to_vec()));
        let (_, diagnostics) = al_syntax::parse_project(members);
        let e = Failure::diagnostics(&diagnostics);
        assert_eq!((e.code.as_str(), e.exit), ("E_LEX_INVALID_UTF8", EXIT_DIAGNOSTICS));
        assert_eq!(diagnostics[0].span.file.as_ref(), label.to_str().unwrap());
        assert_eq!(diagnostics[0].span.start, 6);
    }

    #[test]
    fn searchable_directories_need_not_be_listable() {
        let tmp = Scratch::new("project-search").unwrap();
        let root = tmp.0.join("project");
        let nested = root.join("nested");
        fs::create_dir_all(&nested).unwrap();
        let path = root.join("work.alproj");
        manifest(&path, ["nested/a.al"]);
        fs::write(nested.join("a.al"), b"// source").unwrap();
        for dir in [&nested, &root] { fs::set_permissions(dir, fs::Permissions::from_mode(0o100)).unwrap(); }
        let result = read(&path);
        for dir in [&root, &nested] { fs::set_permissions(dir, fs::Permissions::from_mode(0o700)).unwrap(); }
        assert_eq!(result.unwrap()[0].1, b"// source");
    }

    #[test]
    fn only_the_two_required_keys_and_supported_format_are_accepted() {
        let tmp = Scratch::new("project-schema").unwrap();
        let path = tmp.0.join("work.alproj");
        for bytes in [
            b"".as_slice(), b"{", b"{}", b"null", b"\xff",
            br#"["agentlang.project/v1",["a.al"]]"#,
            br#"{"format":"agentlang.project/v1"}"#,
            br#"{"sources":["a.al"]}"#,
            br#"{"format":"agentlang.project/v2","sources":["a.al"]}"#,
            br#"{"format":1,"sources":["a.al"]}"#,
            br#"{"format":"agentlang.project/v1","sources":"a.al"}"#,
            br#"{"format":"agentlang.project/v1","sources":["a.al"],"extra":0}"#,
            br#"{"format":"agentlang.project/v1","format":"agentlang.project/v1","sources":["a.al"]}"#,
            br#"{"format":"agentlang.project/v1","sources":["a.al"],"\u0073ources":["b.al"]}"#,
            br#"{"format":"agentlang.project/v1","sources":["a.al"]} {}"#,
            b"{\"format\":\"agentlang.project/v1\",\"sources\":[\"\xff.al\"]}",
        ] {
            fs::write(&path, bytes).unwrap();
            usage(&path, "schema", None);
        }
        manifest(&path, json!(["missing.al", 42]));
        usage(&path, "schema", Some(1));
    }

    #[test]
    fn invalid_spellings_and_decoded_duplicates_precede_member_io() {
        let tmp = Scratch::new("project-paths").unwrap();
        let path = tmp.0.join("work.alproj");
        for bad in ["", "/a.al", "./a.al", "p/../a.al", "p//a.al", "p/a.al/", "p\\a.al",
            "p/.al", "a.AL", "a.alproj", "a.al/b.al", "a*.al", "a b.al", "x\0.al", "é.al"] {
            manifest(&path, ["missing.al", bad]);
            usage(&path, "path", Some(1));
        }
        fs::write(&path, br#"{"format":"agentlang.project/v1","sources":["a.al","\u0061.al"]}"#).unwrap();
        usage(&path, "duplicate", Some(1));
    }

    #[test]
    fn manifest_byte_limit_is_inclusive() {
        let tmp = Scratch::new("project-manifest-limit").unwrap();
        let path = tmp.0.join("work.alproj");
        fs::write(tmp.0.join("a.al"), b"a").unwrap();
        let mut bytes = br#"{"format":"agentlang.project/v1","sources":["a.al"]}"#.to_vec();
        bytes.resize(65_536, b' ');
        fs::write(&path, &bytes).unwrap();
        assert_eq!(read(&path).unwrap()[0].1, b"a");
        bytes.push(b' ');
        fs::write(&path, bytes).unwrap();
        assert_eq!(usage(&path, "limit", None).details["limit"], "manifest_bytes");
    }

    #[test]
    fn source_count_is_one_through_256_distinct_spellings() {
        let tmp = Scratch::new("project-count").unwrap();
        let path = tmp.0.join("work.alproj");
        manifest(&path, json!([]));
        assert_eq!(usage(&path, "limit", None).details["limit"], "source_count");
        let mut names = Vec::new();
        for i in 0..=255u8 {
            let name = format!("{i}.al");
            fs::write(tmp.0.join(&name), [i]).unwrap();
            names.push(name);
        }
        manifest(&path, &names);
        let members = read(&path).unwrap();
        assert_eq!(members.len(), 256);
        for (i, (_, bytes)) in members.iter().enumerate() { assert_eq!(bytes, &[i as u8]); }
        names.push("extra.al".into());
        manifest(&path, names);
        assert_eq!(usage(&path, "limit", Some(256)).details["limit"], "source_count");
    }

    #[test]
    fn actual_source_bytes_share_one_inclusive_budget() {
        let tmp = Scratch::new("project-bytes").unwrap();
        let path = tmp.0.join("work.alproj");
        let tail = tmp.0.join("tail.al");
        File::create(tmp.0.join("large.al")).unwrap().set_len(8 * 1024 * 1024 - 1).unwrap();
        fs::write(tmp.0.join("last.al"), [7]).unwrap();
        fs::write(&tail, []).unwrap();
        manifest(&path, ["large.al", "last.al", "tail.al"]);
        let members = read(&path).unwrap();
        assert_eq!(members[0].1.len(), 8 * 1024 * 1024 - 1);
        assert_eq!(members[1].1, [7]);
        assert!(members[2].1.is_empty());
        fs::write(tail, [8]).unwrap();
        assert_eq!(usage(&path, "limit", Some(2)).details["limit"], "source_bytes");
    }

    #[test]
    fn leaf_and_directory_links_are_rejected_without_reading_their_targets() {
        let tmp = Scratch::new("project-links").unwrap();
        let root = tmp.0.join("project");
        fs::create_dir_all(root.join("nested")).unwrap();
        let outside = tmp.0.join("outside");
        fs::create_dir(&outside).unwrap();
        let target = outside.join("a.al");
        fs::write(&target, b"readable source").unwrap();
        let descriptor = outside.join("real.alproj");
        manifest(&descriptor, ["a.al"]);
        for p in [&target, &descriptor] {
            File::open(p).unwrap().set_times(FileTimes::new().set_accessed(UNIX_EPOCH)).unwrap();
        }
        let linked = root.join("link.alproj");
        symlink(&descriptor, &linked).unwrap();
        assert_io(read(&linked).unwrap_err(), &linked);
        let path = root.join("work.alproj");
        symlink(&target, root.join("leaf.al")).unwrap();
        symlink(&outside, root.join("nested/link")).unwrap();
        for member in ["leaf.al", "nested/link/a.al"] {
            manifest(&path, [member]);
            assert_io(read(&path).unwrap_err(), &root.join(member));
        }
        for p in [&target, &descriptor] { assert_eq!(fs::metadata(p).unwrap().accessed().unwrap(), UNIX_EPOCH); }
    }

    #[test]
    fn missing_files_and_non_regular_leaves_report_the_selected_path() {
        let tmp = Scratch::new("project-io").unwrap();
        let path = tmp.0.join("work.alproj");
        assert_io(read(&path).unwrap_err(), &path);
        assert_io(read(&tmp.0).unwrap_err(), &tmp.0);
        fs::create_dir(tmp.0.join("dir.al")).unwrap();
        for name in ["missing.al", "dir.al"] {
            manifest(&path, [name]);
            assert_io(read(&path).unwrap_err(), &tmp.0.join(name));
        }
    }

    #[test]
    fn a_fifo_with_no_writer_cannot_block_either_read() {
        let tmp = Scratch::new("project-fifo").unwrap();
        let path = tmp.0.join("work.alproj");
        let fifo = tmp.0.join("pipe.al");
        let fifo_name = CString::new(fifo.as_os_str().as_encoded_bytes()).unwrap();
        // SAFETY: the C string lives through mkfifo and the directory is private to this test.
        assert_eq!(unsafe { libc::mkfifo(fifo_name.as_ptr(), 0o600) }, 0);
        let fifo_manifest = tmp.0.join("pipe.alproj");
        fs::hard_link(&fifo, &fifo_manifest).unwrap();
        manifest(&path, ["pipe.al"]);
        let (tx, rx) = mpsc::channel();
        let inputs = [fifo_manifest.clone(), path];
        std::thread::spawn(move || {
            for path in inputs { tx.send(read(&path).unwrap_err()).unwrap(); }
        });
        for expected in [fifo_manifest, fifo] {
            assert_io(rx.recv_timeout(Duration::from_secs(5)).expect("FIFO read blocked"), &expected);
        }
    }
}
