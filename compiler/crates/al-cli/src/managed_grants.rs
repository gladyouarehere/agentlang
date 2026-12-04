//! The agent can publish a checked intent; only the operator can turn a pending intent into a dispatch.
use super::*;
use wire::ReviewResult;

struct Candidate {
    base: Base,
    checked: VerifyResult,
    binary: PathBuf,
    _bundle: Bundle,
}

fn published(result: io::Result<Publication>, id: &Hash, slot: &str) -> Result<Publication, RpcError> {
    result.map_err(|e| match e.kind() {
        io::ErrorKind::WouldBlock => busy(ServiceStatus::Ready, slot),
        _ => {
            eprintln!("agentlangd: cannot publish proposal {id}: {e}");
            rpc("E_STORE_WRITE", "the proposal record could not be confirmed; nothing was dispatched",
                details(json!({"reason": "control_ledger", "proposal_id": id})))
        }
    })
}

fn receipt(publication: Publication) -> Receipt {
    match publication { Publication::Recorded(r) | Publication::Existing(r) => r }
}

impl Daemon {
    fn candidate(&self, commit: u64, hash: &Hash, source: impl Into<String>) -> Result<Candidate, RpcError> {
        let (base, job) = self.patch_job(commit, hash, source)?;
        let bundle = Bundle(self.bundle_path());
        let built = self.build(&job, Some(&bundle.0))?;
        let checked = facts(&built)?;
        let binary = bundle_binary(&bundle.0).map_err(|e| rpc("E_CC_FAILED",
            format!("the verified bundle is unusable: {e}"), details(json!({"reason": "isolation_unavailable"}))))?;
        Ok(Candidate { base, checked, binary, _bundle: bundle })
    }

    fn recheck(host: &mut ManagedHost, base: &Base) -> Result<(), RpcError> {
        let live = Self::base(host)?;
        Self::stale(&live, base.commit_id, &base.ir_hash)?;
        if live.grants != base.grants {
            return Err(rpc("E_PATCH_STALE_BASE", "the cell's grants changed since the proposal was checked",
                details(json!({"base_commit": base.commit_id, "commit_id": live.commit_id}))));
        }
        Ok(())
    }

    fn after_publication(&self, host: &mut ManagedHost, publication: Publication, c: Candidate) -> Result<Receipt, RpcError> {
        match publication {
            Publication::Recorded(Receipt::Dispatching { proposal_id }) =>
                self.dispatch(host, &proposal_id, c.base, &c.binary, c.checked),
            other => Ok(receipt(other)),
        }
    }

    pub(super) fn submit(&self, p: &SubmitParams) -> Result<Receipt, RpcError> {
        let id = p.proposal_id(&self.cell);
        {
            let mut guard = self.lock();
            let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
            if let Some(r) = Self::existing(host, &id)? { return Ok(r); }
        }
        let c = self.candidate(p.base_commit, &p.base_ir_hash, &p.source)?;
        let mut guard = self.lock();
        let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
        if let Some(r) = Self::existing(host, &id)? { return Ok(r); }
        Self::recheck(host, &c.base)?;
        let slot = if c.checked.added_caps.is_empty() { "dispatch_unresolved" } else { "approval_pending" };
        let publication = published(host.ledger().submit(p, c.checked.clone()), &id, slot)?;
        self.after_publication(host, publication, c)
    }

    pub(super) fn approve(&self, id: &Hash, review: ReviewResult) -> Result<Receipt, RpcError> {
        // Rebuild only from the source object verified by the ledger, never from operator input.
        let candidate = self.candidate(review.base_commit, &review.base_ir_hash, review.source);
        let mut guard = self.lock();
        let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
        let current = host.ledger().proposal(id).map_err(ledger_error)?;
        if !matches!(current, Receipt::Pending { .. }) { return Ok(current.clone()); }
        let candidate = candidate.and_then(|c| {
            Self::recheck(host, &c.base)?;
            if c.checked.ir_hash != review.candidate_ir_hash || c.checked.added_caps != review.added_caps {
                return Err(rpc("E_PATCH_STALE_BASE", "the candidate or capability delta no longer matches the reviewed proposal",
                    details(json!({"proposal_id": id}))));
            }
            Ok(c)
        });
        let c = match candidate {
            Ok(c) => c,
            Err(e) if e.code == "E_CELL_BUSY" => return Err(e), // transient host loss is not a decision
            Err(e) => return published(host.ledger().reject_recheck(id, e), id, "dispatch_unresolved").map(receipt),
        };
        let publication = published(host.ledger().approve(id), id, "dispatch_unresolved")?;
        self.after_publication(host, publication, c)
    }

    pub(super) fn deny(host: &mut ManagedHost, id: &Hash) -> Result<Receipt, RpcError> {
        let current = host.ledger().proposal(id).map_err(ledger_error)?;
        if !matches!(current, Receipt::Pending { .. }) { return Ok(current.clone()); }
        if host.status() != ServiceStatus::Ready { return Err(busy(host.status(), "host_unavailable")); }
        published(host.ledger().deny(id), id, "dispatch_unresolved").map(receipt)
    }
}
