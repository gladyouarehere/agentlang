//! Native stack qualification of the final object (DESIGN.md §6 "Native stack qualification",
//! §7.4, amendment A28).
//!
//! The object is compiled once, with `-fstack-usage` added (it changes no code), and the compiler's
//! own per-function report for that exact object is the input. For every checked activation (a
//! generated function that samples its frame address with `al_stack_check` at entry) two distances
//! must fit `F = 256 KiB`: from its sampled frame address to its lowest native stack access, and to
//! the frame address of the next checked callee. Both are bounded by
//!
//! ```text
//! frame(f) + return address + saved frame pointer + red zone + Σ (frame(u) + call overhead)
//! ```
//!
//! where the sum runs over every *unchecked* function of the object (header helpers the compiler
//! kept out of line, destruction helpers, clones). These functions are not recursive, so any chain
//! of unchecked calls below `f` is bounded by the sum of all of them. Checked callees renew the
//! bound. Calls into the host API, the imports and the allow-listed libc symbols are native
//! services: their stack use is the host profile's `H` bound (DESIGN.md §7.4), not part of `F`.
//!
//! A report entry with unbounded dynamic usage, a missing report, or a bound above `F` fails with
//! `E_CC_FAILED`; nothing is inferred from source layouts.

use std::collections::BTreeSet;
use std::path::Path;

use serde_json::json;

use crate::CodegenError;

/// `F`, the admission ceiling of one checked frame and of the descent to the next check.
pub const FRAME_LIMIT: u64 = 256 * 1024;

/// ABI costs of the x86-64 System V profile.
const RETURN_ADDRESS: u64 = 8;
const SAVED_FRAME_POINTER: u64 = 8;
const RED_ZONE: u64 = 128;
/// Return address plus alignment padding of each unchecked call.
const CALL_OVERHEAD: u64 = 16;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FrameBound {
    pub function: String,
    /// Bytes reported by the compiler for this function's frame.
    pub frame: u64,
    /// Upper bound of both distances of §6 for this activation.
    pub bound: u64,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct StackReport {
    pub profile: String,
    pub limit: u64,
    /// Checked activations that remain out of line.
    pub checked: Vec<FrameBound>,
    /// Unchecked out-of-line functions folded into every checked caller.
    pub unchecked: Vec<FrameBound>,
    pub unchecked_total: u64,
    pub max_bound: u64,
    /// What this bound does not establish by itself; each item is an obligation elsewhere.
    pub not_covered: Vec<&'static str>,
}

/// Parts of §6 qualification that the object's stack-usage data cannot establish.
pub const NOT_COVERED: &[&str] = &[
    "native services (host API, platform imports, memcpy/memmove/memset/memcmp, __stack_chk_fail) are bounded by the host profile H, not by this object",
    "call edges between unchecked functions are known from code generation (non-recursive helpers), not read back from machine code",
    "the guard's dispatch frame before the first wrapper belongs to the host profile",
];

impl StackReport {
    pub fn to_json(&self) -> serde_json::Value {
        let rows = |v: &[FrameBound]| v.iter().map(|f| json!({"function": f.function, "frame": f.frame, "bound": f.bound})).collect::<Vec<_>>();
        json!({"profile": self.profile, "limit": self.limit, "max_bound": self.max_bound,
            "unchecked_total": self.unchecked_total, "checked": rows(&self.checked), "unchecked": rows(&self.unchecked),
            "not_covered": self.not_covered})
    }
}

fn failed(message: String, details: serde_json::Value) -> CodegenError {
    CodegenError::new("E_CC_FAILED", message, details)
}

/// Qualifies the object whose `-fstack-usage` reports (`*.su`) are in `dir`.
pub fn qualify_stack(dir: &Path, checked: &[String], profile: &str) -> Result<StackReport, CodegenError> {
    let mut reports: Vec<_> = std::fs::read_dir(dir)
        .map_err(|e| failed(format!("cannot read the build directory: {e}"), json!({})))?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().is_some_and(|x| x == "su"))
        .collect();
    reports.sort();
    if reports.is_empty() {
        return Err(failed("the C compiler wrote no stack-usage report; the native stack bound is unproved".into(),
            json!({"profile": profile})));
    }
    let checked_set: BTreeSet<&str> = checked.iter().map(String::as_str).collect();
    let mut frames = Vec::new();
    for path in &reports {
        let text = std::fs::read_to_string(path).map_err(|e| failed(format!("cannot read {}: {e}", path.display()), json!({})))?;
        for line in text.lines().filter(|l| !l.trim().is_empty()) {
            let mut cols = line.split('\t');
            let (Some(location), Some(size), Some(qualifier)) = (cols.next(), cols.next(), cols.next()) else {
                return Err(failed(format!("unreadable stack-usage line: {line}"), json!({"line": line})));
            };
            let name = location.rsplit(':').next().unwrap_or(location).trim().to_string();
            let size: u64 = size.trim().parse().map_err(|_| failed(format!("unreadable stack size: {line}"), json!({"line": line})))?;
            match qualifier.trim() {
                "static" | "dynamic,bounded" => {}
                other => return Err(failed(format!("{name} has {other} stack usage; its native stack bound is unproved"),
                    json!({"function": name, "qualifier": other, "profile": profile}))),
            }
            frames.push((name, size));
        }
    }
    frames.sort();
    frames.dedup();
    // Only exact names renew the bound. A compiler clone (`f.part.0`, `f.constprop.0`, `f.isra.0`)
    // may lack the entry check (partial inlining moves it into the caller), so it is counted as
    // unchecked. Every clone that recurses keeps a check on its cycle: either its own (constprop,
    // isra) or the inlined entry of the function it calls (part), so no unchecked function occurs
    // twice between two checks and the sum stays an upper bound.
    let (checked_frames, unchecked_frames): (Vec<_>, Vec<_>) = frames.into_iter()
        .partition(|(n, _)| checked_set.contains(n.as_str()));
    let unchecked_total: u64 = unchecked_frames.iter().map(|(_, s)| s + CALL_OVERHEAD).sum();
    let mut report = StackReport { profile: profile.into(), limit: FRAME_LIMIT, checked: Vec::new(), unchecked: Vec::new(),
        unchecked_total, max_bound: 0, not_covered: NOT_COVERED.to_vec() };
    for (name, size) in unchecked_frames {
        report.unchecked.push(FrameBound { function: name, frame: size, bound: size + CALL_OVERHEAD });
    }
    for (name, size) in checked_frames {
        let bound = size + RETURN_ADDRESS + SAVED_FRAME_POINTER + RED_ZONE + unchecked_total;
        report.max_bound = report.max_bound.max(bound);
        if bound > FRAME_LIMIT {
            return Err(failed(format!("{name} may use {bound} bytes of native stack between two checks; the limit is {FRAME_LIMIT}"),
                json!({"function": name, "bound": bound, "limit": FRAME_LIMIT, "profile": profile})));
        }
        report.checked.push(FrameBound { function: name, frame: size, bound });
    }
    // With no checked function out of line, the wrappers were inlined into nothing: impossible,
    // the descriptor holds their addresses.
    if report.checked.is_empty() {
        return Err(failed("no checked activation appears in the stack-usage report".into(), json!({"profile": profile})));
    }
    Ok(report)
}
