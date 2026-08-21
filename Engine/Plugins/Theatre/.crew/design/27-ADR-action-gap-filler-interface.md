# ADR — Swappable Action Gap-Filler Interface

**Status:** Proposed — awaiting lead ratification. **One-way door** (a function contract every
current and future action-source backend must satisfy — the brief's own closed decision already
commits to ARDY and MetaHuman-Animator-authored content feeding "the same proxy→retarget→bake
pipeline as the fixed v1 library," which makes this contract's shape load-bearing the moment a
second backend is ever built against it).
**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §3.2, §5.

---

## Context

v1 ships a fixed, curated action library (Motion Matching over a hand-authored animation database).
The brief's closed decision states ARDY (a future generative gap-filler, its own initiative, out of
scope here) and additional MetaHuman-Animator-authored library entries must both be able to slot into
the **same** proxy→retarget→bake pipeline later, without reworking that pipeline. That requirement
only holds if the boundary between "how a pose sequence for one mark-to-mark leg gets produced" and
"everything downstream of having one" is a real, stable interface today — not an implicit assumption
that gets discovered to be wrong when ARDY is eventually built.

This is exactly the kind of decision pushback-core flags as needing real rigor: it's an interface a
future system must satisfy, decided now, by people who have not built that future system. Getting the
contract shape wrong here is expensive precisely because it's not this feature's own code that would
have to change to fix it — it's whatever ARDY-integration work happens later, informed by
requirements (SOMA skeleton, streaming-only capture interface, on-prem GPU) that are explicitly
unresolved today (per the brief's own non-goals section). The right response to that uncertainty is
not to guess ARDY's real shape, but to make the *v1* side of the contract minimal and honest about
what it actually needs, so a future ARDY adapter has the smallest possible surface to satisfy.

---

## Decision

**D1. A single, backend-agnostic function contract**, implemented identically by v1's fixed-library
backend and any future backend (ARDY, additional MHA-ingested library entries):

```python
def generate_action_pose_sequence(
    start_pose: dict,          # proxy-rig joint local transforms, UE coords, at leg start
    start_context: dict,       # {"location": [x,y,z], "facing": [x,y,z] or None, "frame": int}
    target_mark: dict,         # {"location": [...], "facing": [...] or None, "arrival_frame": int,
                               #  "action_id": str, "target_prim_path": str or None}
    timing_budget_frames: int,
    scene_context: dict,       # {"path_corridor": [[x,y,z], ...],   # solved waypoints, UE coords
                               #  "obstacles": [{"aabb": {...}}, ...]}   # optional, near-path only
) -> dict:
    """
    Returns:
        {
            "pose_sequence": [ {joint_name: FTransform-shaped dict, ...}, ... ],  # per-frame,
                                                                                    # proxy rig space
            "duration_frames": int,
            "confidence": float,       # 0..1; backend's own estimate of fit quality
            "backend": str,            # "fixed_library_v1" | "ardy" | "mha_library" | ...
            "warnings": [str, ...],    # e.g. "timing budget exceeded by N frames"
        }
    """
```

**D2. The output space is always proxy-rig (Manny), never production-character space.** Every
backend produces a pose sequence in the *same* normalized rig space the rehearsal/retarget step
already consumes (per ADR 25, D2) — the retarget step downstream has no branch for "which backend
produced this." This is what makes "same pipeline" in the brief's closed decision literally true
rather than aspirational.

**D3. Backend selection is data-driven, not code-branching.** Each curated action-library entry
declares its own `"source"` key (e.g. `"fixed_library_v1"`). `blocklib.rehearse_blocking_take`
resolves the backend via a small registry keyed on that declared source, not an `if/elif` chain
inspecting the action. Adding a new backend (a future ARDY adapter, or MHA-authored entries) means
registering a new implementation of the same function signature and tagging library entries with the
new source key — **no call-site change**.

**D4. v1's own implementation is honest about what it actually does**, so the interface isn't
designed around a fiction: `generate_action_pose_sequence` for `"fixed_library_v1"` runs Motion
Matching search (the curated animation database as the `PoseSearchDatabase`) plus the already-
designed path-following controller (ADR 24) on the live proxy actor, and the "pose sequence" is a
by-product of that live tick — captured frame-by-frame exactly like `FWaypointCaptureWorker` already
captures bone transforms today. The function signature above is the *contract*, not a claim that v1
computes it in one synchronous call; a real v1 call may internally drive several frames of live
simulation before returning the assembled sequence. Future backends are free to be genuinely
synchronous (e.g., an ARDY call that returns a complete sequence in one round-trip) — the contract
doesn't presume either shape internally, only the input/output boundary.

### Why one-way

Once retarget/bake code, the rehearsal-recording path, and (eventually) an ARDY adapter are all built
against this exact input/output shape, changing it means touching every backend and every call site
simultaneously — the definition of a one-way door. This is precisely the "interface a future system
must satisfy" case pushback-core calls out for real rigor, and it's being ratified now, deliberately,
rather than left implicit until ARDY forces the question.

### Rejected alternatives

- **No formal interface — just wire v1's Motion-Matching call directly into the rehearsal step,
  design the ARDY seam later.** Rejected: this is exactly the trap the brief's closed decision is
  trying to avoid ("no separate runtime path... for either"). Deferring the interface until ARDY
  exists risks discovering the coupling is wrong only when it's expensive to fix — a second full
  round of retarget/bake integration work instead of a new registry entry.
- **Let each backend return production-character-space output directly** (skip a normalized proxy
  space, retarget per-backend). Rejected: this would duplicate retarget-integration work per backend
  and break D2's guarantee that "same pipeline" is literal — the whole point of routing everything
  through one proxy-space contract is that retarget/bake is written once, against one shape, forever.
- **Model the interface around ARDY's guessed requirements** (streaming interface, on-prem GPU
  round-trip shape) to "future-proof" it further. Rejected under this task's own instruction not to
  invent internals for a system not yet designed — ARDY's actual dependency chain (SOMA skeleton with
  no UE retarget mapping, streaming-only capture, unresolved license) is explicitly unresolved per the
  brief's non-goals. Over-fitting this contract to guessed ARDY internals risks getting it wrong in a
  different, harder-to-detect way than under-specifying it. The chosen contract asks only for what
  v1's own real backend needs to produce and what retarget/bake genuinely needs to consume — the
  minimal stable surface, not a speculative one.

---

## Consequences

- **Positive:** v1 ships against a real, working implementation of the contract (not a paper
  interface); the brief's "same pipeline for ARDY and MHA content" closed decision has a concrete
  mechanism, not just a stated intent; adding a backend later is a registry entry, not a rework.
- **Negative / accepted:** the contract is necessarily a guess about ARDY's eventual shape at the
  boundary (inputs it can consume, outputs it can produce) — deliberately minimal to reduce that risk,
  but not zero risk. If ARDY's real interface (once its own initiative resolves the SOMA-skeleton/
  streaming-capture/licensing questions) turns out incompatible with a discrete
  start/target/budget/context → pose-sequence call shape, this contract will need revision at that
  time — named here as the honest limit of what can be ratified now.
- **Deferred:** the actual ARDY adapter, and any MHA-library-ingestion tooling beyond "tag library
  entries with a source key" — both out of scope per the brief's non-goals, and both should implement
  D1's contract when they're built, not before.

---

## Ratification checklist for the lead

1. **D1 accepted?** The exact input/output shape of `generate_action_pose_sequence`.
2. **D2 accepted?** All backends output proxy-rig-space pose sequences; retarget is always
   downstream, never backend-specific.
3. **D3 accepted?** Data-driven backend selection via a per-action `"source"` key and a registry, not
   code branching.
4. **D4 acknowledged?** v1's own implementation is a live-simulation-driven capture, not a synchronous
   generative call — the contract doesn't presume either shape, and this is intentional, not a gap.

> **Ratification record:** _pending._
