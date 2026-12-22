// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Sync/TheatreSyncAccess.h"

class AUsdStageActor;

/**
 * Show sync inside Theatre (slice D1, plugin doc 115 row D1 = doc 111 slice 6 + doc 112 S5). The editor half of
 * "a scene not held by this user on this machine opens read-only".
 *
 * ON EVERY STAGE OPEN (each editor stage actor's OnStageChanged, as TheatreSceneFormat's upgrade offer, but
 * synchronously so it runs BEFORE that deferred offer): find the sequence (D/master/{D}_master.usda), read
 * D/.theatre_sync/checkout.json and decide with TheatreSyncRules::DecideForSequence (identity = MVL_COGNITO_SUB +
 * MVL_MACHINE_ID from the launcher). NO `.theatre_sync/` = unmanaged = nothing happens at all (every scene today).
 *   - read-only: TheatreSceneFormat::LockReadOnly (SetPermissionToSave(false) on the sequence's layers, every Theatre
 *     save gate refuses incl. the format-3 scene-data save and uasset saves, no upgrade offer, one notice), and theatre_py
 *     is told (utils.sync_access.note_editor_sequence) so its write guard refuses write handlers;
 *   - managed (held or not): `.theatre_sync/session.json` is written for this process (showsync session.py format 1),
 *     unless another live Theatre already has the sequence open (then read-only, "open_elsewhere");
 *   - a badge on the viewport says who holds it (or "Checked out by you").
 * WHILE OPEN: checkout.json is polled every 2 s; a lock broken by an admin shows a persistent banner (the session stays
 *   writable: what is saved is orphaned by the launcher, doc 111 section 12).
 * AT CLOSE: a save prompt for the managed sequences this session could write (unsaved in-memory layers are not
 *   uploaded, and the prompt says so), `deps.json` (theatre_py stagelib.write_sync_deps), and at engine pre-exit the
 *   clean-close marker `sessions/<id>.clean` as the last thing written.
 * Console: Theatre.Sync.Prepare [stage path], Theatre.Sync.Status.
 */
namespace TheatreSync
{
	void Startup();
	void Shutdown();

	/** SaveStage's refusal for a read-only stage, with the right reason (newer format or show sync), throttled to once
	 *  a minute per sequence (autosave asks every interval). */
	void LogSaveRefused(const AUsdStageActor* Stage, const TCHAR* What);
}
