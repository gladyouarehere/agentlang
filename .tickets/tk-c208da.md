---
id: tk-c208da
type: task
status: done
priority: high
title: Boot two real principals with a persistent ext4 store on a disposable Linux guest
created_at: 2026-12-05T07:25:27Z
updated_at: 2026-12-05T09:30:53Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: v0.6
depends_on: tk-9477bf
---

DESIGN.md §§2.3, 7.8, 8.5.1, 10.5. The existing managed-counter launcher deletes its 64 MiB tmpfs on exit; do not extend that fixture into a pretend reboot.

## Owned Files
`tests/reboot/guest/`, `tests/reboot/vm.py`, guest fixture instructions in `tests/reboot/README.md`. Reuse the production supervisor, host stack-profile checker and §8.5.1 isolation unchanged. No new runtime or CLI option.

## Acceptance
- Provide a reproducible, checksum-pinned x86-64 Linux guest recipe using the already supported glibc/toolchain profile. Record guest kernel, exact userspace, selected executable digests and QEMU/cache/mount flags. Use an ordinary Linux guest, not a freestanding target. Missing requirements fail nonzero before the first case; never use an unqualified host or one UID.
- Under a fresh caller-owned private temp directory create an OS image/overlay and a separate bounded, flush-respecting ext4 store disk. Never accept or format a host block device, overwrite an existing image, share a writable host directory with the guest or require root on the outer host. No fixture output belongs in Git. Agent and operator are distinct unprivileged guest UIDs; use the real worker sandbox and source-only FD, not raw RPC for the agent.
- Expose to both scenario drivers a fresh boot, public agent/operator CLI calls, independent read-only journal observations by the operator, orderly shutdown, and an external unclean stop which cannot run guest shutdown hooks. Reboot the same disk without `--initial`, provisioning a fresh delegated FD on every boot. Do not mount tmpfs at the store on any boot. Keep controller observations outside the guest.

## Verify
Implement and run `python3 -B tests/reboot/vm.py --smoke`: two different boot IDs, same ext4 filesystem UUID and written marker, two distinct non-root UIDs, selected host/profile, working isolated verification. Prove a missing image/prerequisite or same-UID setup exits nonzero; record commands so scenario agents can reproduce the fixture.

## Log
- 2026-12-05T07:25:27Z [codex] created
- 2026-12-05T08:34:15Z [omp] claimed (ttl=2h)
- 2026-12-05T09:30:41Z [omp] heartbeat (ttl=30m)
- 2026-12-05T09:30:53Z [omp] done: Integrated in ac96699 (tests/reboot/vm.py, tests/reboot/guest/boot.py, tests/reboot/README.md). make build-compiler; python3 -B tests/reboot/vm.py --smoke passed 18/18 checks over three boots (orderly poweroff, live external SIGKILL, recovery), guest kernel 7.3.6-arch1-2, glibc 2.44+r50+g1848099f063e-1, prepared image 69a53d0a0e8b. Missing-image and same-UID preflights both exit 2 with JSON. No fixture output in Git.
