// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;

/** May this user write a sequence under show sync (slice D1, plugin doc 115 row D1)? */
struct FTheatreSyncAccess
{
	/** The sequence directory (`D` with `D/master/{D}_master.usda`); empty when the path is not inside a sequence. */
	FString SequenceDir;
	/** `.theatre_sync/` exists. An unmanaged sequence is always writable (every scene before show sync). */
	bool bManaged = false;
	bool bWritable = true;
	/** unmanaged, held_by_you, no_checkout, unparseable, newer_format, lock_broken, not_held, no_identity, other_user,
	 *  other_machine, wrong_unit, open_elsewhere; dev_override (writable: -TheatreDevNoLocks, see IsDevLockOverride). */
	FString Reason;
	/** Why it is read-only, one sentence for the user ("it is checked out by Jane Doe on WS-042 since ..."); empty
	 *  when writable. */
	FString Message;
	/** Who holds it, for display only. */
	FString HolderName, HolderMachine, HolderSince;
	/** The lock was broken by an admin WHILE this session had it open: still writable here (doc 111 section 12: what
	 *  is saved is moved to .orphaned by the launcher, never published). */
	bool bBrokenWhileOpen = false;
};

namespace TheatreSync
{
	/** DEV ONLY (lead 2026-11-26): `-TheatreDevNoLocks` on the command line. Developers run Theatre without the launcher,
	 *  so a MANAGED scene (one the launcher imported: `.theatre_sync/` exists) has no identity and opens read-only. With
	 *  the flag, a managed scene that would open read-only for show sync reasons opens WRITABLE instead (reason
	 *  `dev_override`), with an amber viewport badge, and Theatre writes NOTHING into `.theatre_sync/` (no session.json, no
	 *  clean-close marker, no deps.json), so the launcher never sees the session and never checks its edits in. NOT
	 *  bypassed: a scene made with a newer Theatre (scene format) stays read-only. Unmanaged scenes were always writable.
	 *  theatre_py reads the same flag (utils.sync_access.dev_lock_override). Read once per process. */
	THEATRE_API bool IsDevLockOverride();

	/** The query other features call (e.g. the previz pin check): is the sequence holding AnyPathInSequence (a layer,
	 *  a directory inside it, or the sequence directory) writable by this user on this machine, and why not. The
	 *  decision is made once per sequence per session (sticky, like the layer lock). Game thread. */
	THEATRE_API FTheatreSyncAccess QuerySequenceAccess(const FString& AnyPathInSequence);

	/** QuerySequenceAccess for the sequence a stage actor shows (its master layer's sequence). */
	THEATRE_API FTheatreSyncAccess QueryStageAccess(const AUsdStageActor* StageActor);

	/** Is the actor's sequence open READ-ONLY this session, for ANY reason: a newer scene format (slice A0) or show
	 *  sync (slice D1, or any other TheatreSceneFormat::LockReadOnly). The one C++ check for code outside the Theatre
	 *  module (theatre_py's twin is utils.write_guard.is_read_only). False with no actor. Game thread. */
	THEATRE_API bool IsStageReadOnly(const AUsdStageActor* StageActor);

	/** The ONE read-only gate for switching a take (lead 2026-11-24): UTheatreShots::ActivateTakeForPrim (camera / anim /
	 *  VCam / waypoint takes), TheatreGenAnim::ActivateTake and TheatreRoute::ActivateTake call it BEFORE anything changes.
	 *  Read-only = IsStageReadOnly(StageActor) OR AnyPathInSequence lies in a sequence locked read-only this session.
	 *  Read-only: posts ONE fail notice (auto-expiring) and returns the refusal sentence
	 *  "REFUSED: <What> - this scene is open READ-ONLY (<why>); nothing was changed." for the caller to log or return as
	 *  its error ONCE (this function does not log). Writable: returns empty, posts nothing. Game thread. */
	THEATRE_API FString RefuseTakeSwitchIfReadOnly(const AUsdStageActor* StageActor, const FString& AnyPathInSequence, const FString& What);
}
