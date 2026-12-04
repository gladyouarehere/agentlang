use al_cli::managed_ledger::*;
use al_cli::managed_wire::{Decision, Hash, Receipt, RpcError, SubmitParams, VerifyResult};
use std::fs::{self, DirBuilder, OpenOptions};
use std::io::{self, Write};
use std::os::unix::fs::{DirBuilderExt, PermissionsExt, symlink};
use std::path::PathBuf;
use std::sync::atomic::{AtomicU64, Ordering};

struct Store(PathBuf);
impl Store {
    fn new() -> Self {
        static N: AtomicU64 = AtomicU64::new(0);
        let path = std::env::temp_dir().join(format!(
            "al-ledger-{}-{}",
            std::process::id(),
            N.fetch_add(1, Ordering::Relaxed)
        ));
        DirBuilder::new().mode(0o700).create(&path).unwrap();
        Self(path)
    }
    fn init(&self) -> Ledger {
        Ledger::bootstrap(&self.0, identity()).unwrap()
    }
    fn open(&self) -> io::Result<Ledger> {
        Ledger::reopen(&self.0, "counter")
    }
    fn journal(&self) -> PathBuf {
        self.0.join("control/ledger.ndjson")
    }
    fn objects(&self) -> PathBuf {
        self.0.join("control/objects")
    }
    fn append(&self, bytes: &[u8]) {
        OpenOptions::new()
            .append(true)
            .open(self.journal())
            .unwrap()
            .write_all(bytes)
            .unwrap();
    }
}
impl Drop for Store {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).unwrap();
    }
}
fn hash(n: u8) -> Hash {
    format!("{n:064x}").parse().unwrap()
}
fn identity() -> Identity {
    Identity {
        cell: "counter".into(),
        seed_hash: hash(1),
        seed_grants: vec![],
    }
}
fn params(n: u8) -> SubmitParams {
    SubmitParams {
        source: "// private review: λ\r\npatch counter base #00000001 {}\n".into(),
        base_commit: 1,
        base_ir_hash: hash(1),
        nonce: format!("{n:032x}").parse().unwrap(),
    }
}
fn checked(grant: bool) -> VerifyResult {
    VerifyResult {
        ir_hash: hash(1),
        added_caps: if grant { vec!["log".into()] } else { vec![] },
    }
}
fn error(code: &str) -> RpcError {
    RpcError::with_reason(code, "operation failed", "test")
}

#[test]
fn exact_review_idempotence_and_denial_never_touch_the_host_store() {
    let store = Store::new();
    let mut l = store.init();
    let p = params(1);
    let id = p.proposal_id("counter");
    let q = params(2);
    let other = q.proposal_id("counter");
    let cell = store.0.join("cell");
    DirBuilder::new().mode(0o700).create(&cell).unwrap();
    fs::write(cell.join("journal.ndjson"), "host owned\n").unwrap();
    assert!(matches!(
        l.submit(&p, checked(true)).unwrap(),
        Publication::Recorded(Receipt::Pending { .. })
    ));
    assert_eq!(
        l.submit(&q, checked(true)).unwrap_err().kind(),
        io::ErrorKind::WouldBlock
    );
    assert!(matches!(
        l.submit(&q, checked(false)).unwrap(),
        Publication::Recorded(Receipt::Dispatching { .. })
    ));
    assert_eq!(
        l.approve(&id).unwrap_err().kind(),
        io::ErrorKind::WouldBlock
    );
    assert_eq!(fs::read_dir(store.objects()).unwrap().count(), 1);
    let done = Receipt::Committed {
        proposal_id: other.clone(),
        commit_id: 7,
        generation: 2,
    };
    l.finish(done.clone()).unwrap();
    let denial = match l.deny(&id).unwrap() {
        Publication::Recorded(r @ Receipt::Denied { .. }) => r,
        x => panic!("{x:?}"),
    };
    drop(l);
    let mut l = store.open().unwrap();
    let before = fs::read(store.journal()).unwrap();
    assert_eq!(l.identity(), &identity());
    assert_eq!(l.proposal(&id).unwrap(), &denial);
    assert_eq!(
        l.submit(&p, checked(false)).unwrap(),
        Publication::Existing(denial.clone())
    );
    assert_eq!(l.approve(&id).unwrap(), Publication::Existing(denial));
    assert_eq!(
        l.submit(&q, checked(true)).unwrap(),
        Publication::Existing(done.clone())
    );
    assert!(l.finish(done).is_err());
    let review = l.review(&id).unwrap();
    assert_eq!(
        (
            review.source,
            review.base_commit,
            review.base_ir_hash,
            review.candidate_ir_hash,
            review.added_caps,
            review.decision
        ),
        (
            p.source,
            1,
            hash(1),
            hash(1),
            vec!["log".to_string()],
            Decision::Denied
        )
    );
    let public = serde_json::to_string(l.proposal(&id).unwrap()).unwrap();
    assert!(!public.contains("private review") && !public.contains(p.nonce.as_str()));
    assert_eq!(before, fs::read(store.journal()).unwrap());
    assert_eq!(
        fs::read(cell.join("journal.ndjson")).unwrap(),
        b"host owned\n"
    );
}

fn no_space(_: Boundary) -> io::Result<()> {
    Err(io::Error::from_raw_os_error(libc::ENOSPC))
}
#[test]
fn known_failures_before_object_rename_or_append_publish_no_receipt() {
    for boundary in [Boundary::BeforeObjectRename, Boundary::BeforeAppend] {
        let store = Store::new();
        let mut l = store.init();
        let p = params(1);
        let id = p.proposal_id("counter");
        let before = fs::read(store.journal()).unwrap();
        l.set_write_hook(if boundary == Boundary::BeforeObjectRename {
            |b| {
                if b == Boundary::BeforeObjectRename {
                    no_space(b)
                } else {
                    Ok(())
                }
            }
        } else {
            |b| {
                if b == Boundary::BeforeAppend {
                    no_space(b)
                } else {
                    Ok(())
                }
            }
        });
        assert_eq!(
            l.submit(&p, checked(true)).unwrap_err().raw_os_error(),
            Some(libc::ENOSPC)
        );
        assert_eq!(l.proposal(&id).unwrap_err().kind(), io::ErrorKind::NotFound);
        drop(l);
        let mut l = store.open().unwrap();
        assert_eq!(fs::read(store.journal()).unwrap(), before);
        assert!(l.identity().seed_grants.is_empty() && !store.0.join("cell").exists());
        assert!(matches!(
            l.submit(&p, checked(true)).unwrap(),
            Publication::Recorded(Receipt::Pending { .. })
        ));
    }
}
#[test]
fn approval_and_dispatch_survive_as_one_record_or_neither() {
    for (before_sync, survives) in [(true, false), (true, true), (false, true)] {
        let store = Store::new();
        let mut l = store.init();
        let p = params(1);
        let id = p.proposal_id("counter");
        l.submit(&p, checked(true)).unwrap();
        let pending_len = fs::metadata(store.journal()).unwrap().len();
        l.set_write_hook(if before_sync {
            |b| {
                if b == Boundary::BeforeSync {
                    no_space(b)
                } else {
                    Ok(())
                }
            }
        } else {
            |b| {
                if b == Boundary::AfterSync {
                    Err(io::Error::other("lost acknowledgement"))
                } else {
                    Ok(())
                }
            }
        });
        assert!(l.approve(&id).is_err());
        assert!(l.proposal(&id).is_err() && l.deny(&id).is_err());
        drop(l);
        if !survives {
            OpenOptions::new()
                .write(true)
                .open(store.journal())
                .unwrap()
                .set_len(pending_len + 5)
                .unwrap();
        }
        let mut l = store.open().unwrap();
        if survives {
            assert_eq!(l.review(&id).unwrap().decision, Decision::Approved);
            assert_eq!(l.dispatching().unwrap(), Some(&id));
            assert!(matches!(
                l.approve(&id).unwrap(),
                Publication::Existing(Receipt::Dispatching { .. })
            ));
            assert!(
                l.finish(Receipt::Failed {
                    proposal_id: id.clone(),
                    error: error("E_TRANSPORT")
                })
                .is_err()
            );
            l.finish(Receipt::NotCommitted {
                proposal_id: id.clone(),
                error: error("E_STORE_WRITE"),
            })
            .unwrap();
        } else {
            assert_eq!(fs::metadata(store.journal()).unwrap().len(), pending_len);
            assert_eq!(l.pending().unwrap(), Some(&id));
            assert_eq!(l.review(&id).unwrap().decision, Decision::Pending);
            l.reject_recheck(&id, error("E_PATCH_STALE_BASE")).unwrap();
        }
        drop(l);
        let l = store.open().unwrap();
        assert!(matches!(
            (survives, l.proposal(&id).unwrap()),
            (true, Receipt::NotCommitted { .. }) | (false, Receipt::Failed { .. })
        ));
        assert_eq!(
            (l.dispatching().unwrap(), l.pending().unwrap()),
            (None, None)
        );
    }
}

#[test]
fn bootstrap_is_private_exclusive_and_bound_to_cell_seed_and_grants() {
    let store = Store::new();
    fs::write(store.0.join("foreign"), "x").unwrap();
    assert!(Ledger::bootstrap(&store.0, identity()).is_err());
    fs::remove_file(store.0.join("foreign")).unwrap();
    let l = store.init();
    assert!(matches!(store.open(), Err(e) if e.kind() == io::ErrorKind::WouldBlock));
    drop(l);
    for wrong in [
        Identity {
            cell: "other".into(),
            ..identity()
        },
        Identity {
            seed_hash: hash(3),
            ..identity()
        },
        Identity {
            seed_grants: vec!["log".into()],
            ..identity()
        },
    ] {
        assert!(Ledger::bootstrap(&store.0, wrong).is_err());
    }
    assert!(Ledger::reopen(&store.0, "other").is_err());
    drop(store.init());
    let alias = Store::new();
    symlink(&store.0, alias.0.join("alias")).unwrap();
    assert!(Ledger::reopen(&alias.0.join("alias"), "counter").is_err());
    fs::set_permissions(store.journal(), fs::Permissions::from_mode(0o644)).unwrap();
    assert!(store.open().is_err());
    fs::set_permissions(store.journal(), fs::Permissions::from_mode(0o600)).unwrap();
    fs::rename(store.journal(), store.0.join("control/saved")).unwrap();
    symlink("saved", store.journal()).unwrap();
    assert!(store.open().is_err());
}

#[test]
fn bootstrap_resumes_only_its_own_unpublished_prefix() {
    let s = Store::new();
    drop(s.init());
    let row = fs::read(s.journal()).unwrap();
    use sha2::{Digest, Sha256};
    let staging = s.0.join(format!(".bootstrap-{:x}", Sha256::digest(&row)));
    fs::rename(s.0.join("control"), &staging).unwrap();
    fs::write(staging.join("ledger.ndjson"), &row[..12]).unwrap();
    assert!(
        Ledger::bootstrap(
            &s.0,
            Identity {
                seed_hash: hash(4),
                ..identity()
            }
        )
        .is_err()
    );
    assert!(s.open().is_err());
    let l = s.init();
    assert_eq!(l.identity(), &identity());
    assert_eq!(fs::read(s.journal()).unwrap(), row);
}

#[test]
fn corrupted_complete_lines_and_conflicting_objects_fail_closed() {
    let s = Store::new();
    let mut l = s.init();
    let p = params(1);
    let id = p.proposal_id("counter");
    l.submit(&p, checked(true)).unwrap();
    l.deny(&id).unwrap();
    drop(l);
    let prefix = fs::read(s.journal()).unwrap();
    s.append(b"broken\npartial");
    assert!(s.open().is_err());
    assert!(fs::read(s.journal()).unwrap().ends_with(b"broken\npartial"));
    fs::write(s.journal(), &prefix).unwrap();
    // Correct sequence and checksum, but a second terminal transition is impossible.
    let event = format!(r#"{{"op":"operator_deny","id":"{id}"}}"#);
    use sha2::{Digest, Sha256};
    let sum = Sha256::digest(format!("[4,{event}]"));
    s.append(format!("[4,{event},\"{sum:x}\"]\n").as_bytes());
    assert!(s.open().is_err());
    fs::write(s.journal(), &prefix).unwrap();
    let mut l = s.open().unwrap();
    let path = fs::read_dir(s.objects())
        .unwrap()
        .next()
        .unwrap()
        .unwrap()
        .path();
    fs::write(&path, "different").unwrap();
    assert!(l.submit(&params(2), checked(false)).is_err());
    drop(l);
    assert!(s.open().is_err());
    assert_eq!(fs::read(s.journal()).unwrap(), prefix);
    fs::remove_file(&path).unwrap();
    symlink(s.journal(), path).unwrap();
    assert!(s.open().is_err());
}

#[test]
fn restart_attempts_and_latch_survive_until_explicit_reset() {
    let s = Store::new();
    let mut l = s.init();
    for _ in 0..3 {
        l.record_restart(RestartEvent::Attempt).unwrap();
    }
    assert!(l.record_restart(RestartEvent::Attempt).is_err());
    l.record_restart(RestartEvent::Latch).unwrap();
    drop(l);
    let mut l = s.open().unwrap();
    assert_eq!(
        l.restart_budget().unwrap(),
        RestartBudget {
            attempts: 3,
            crash_loop: true
        }
    );
    assert!(l.record_restart(RestartEvent::HealthyReset).is_err());
    l.record_restart(RestartEvent::OperatorReset).unwrap();
    l.record_restart(RestartEvent::Attempt).unwrap();
    l.record_restart(RestartEvent::HealthyReset).unwrap();
    drop(l);
    assert_eq!(
        s.open().unwrap().restart_budget().unwrap(),
        RestartBudget::default()
    );
}
