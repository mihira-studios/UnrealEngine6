---
name: theatre-review-patterns
description: Recurring defect patterns found reviewing Theatre plugin C++ (GenAnim review 2026-09-28) - check these first on any new Theatre review
metadata:
  type: project
---

Recurring patterns seen in Theatre C++ reviews (first recorded 2026-09-28, GenAnimTake core slice):

- **Copy-pasted file-local helpers across files in the same module.** Agents duplicate helpers "because the other file is outside my ownership". Two identical anonymous-namespace functions (e.g. `UnescapePythonStrRepr` in TheatreGenAnimDispatch.cpp + TheatreGenAnimEdit.cpp) collide when UBT unity-bundles them. It compiles on the dev box only because adaptive unity pulls git-modified files out of blobs.
  **Why:** a latent release/CI build break that the lead's local build can't show.
  **How to apply:** grep for same-signature anon-namespace/static helpers in the module on every review.
- **`UPROPERTY(Transient)` is not `NonTransactional`.** Transaction archives aren't persistent, so transient props get snapshotted by any `Modify()` and restored on undo. Theatre shots get `Modify()`'d from several places.
- **Lifecycle hooks with no caller.** `UTheatreShots::OnShotUnload()` had zero call sites (TheatreTimeline::LoadShot/UnloadShot never call it), so check that any "cleared on shot exit" claim is actually wired.
- **Bypass paths around a gatekeeper.** Console commands and UI buttons call Python directly and skip the service that enforces lock/transaction/undo rules. Grep every caller of the underlying Python cmd, not only the service.

Related: [[theatre-undo-fcommandchange]] (not yet written)
