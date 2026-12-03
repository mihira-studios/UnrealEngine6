// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class FUICommandInfo;
class FUICommandList;

/**
 * Keeps the "Save All" / "Choose Files to Save" keyboard chords (Ctrl+Shift+S, Ctrl+Alt+Shift+S) dead in Theatre.exe.
 *
 * WHY. MainFrame's FMainFrameCommands::RegisterCommands installs FSlateApplication's unhandled-key handler and maps those
 * two commands into its global action list. In this shell a chord nobody consumed falls through to that list, so either
 * chord opens a save flow (the second a MODAL dialog) over a session whose scene data is meant to be saved only through
 * Theatre's own paths (lead ruling 2026-11-30, brief 138 ruling 8: "agree").
 *
 * HOW. This is a program-side fix: it lives in the launcher, so it exists only in Theatre.exe and the stock UnrealEditor never
 * sees it; no engine file is edited. We UNMAP the two commands from the MainFrame action list instead of unbinding the whole
 * unhandled-key handler, because that same handler also carries Undo / Redo (Ctrl+Z / Ctrl+Y: FGenericCommands mapped to
 * TRANSACTION UNDO / REDO) and the global play-world actions, which Theatre relies on (every choreoGRAPH edit is one Ctrl+Z).
 * Dropping the handler would also lose Ctrl+Shift+W (widget reflector); unmapping loses neither. Nothing re-installs a
 * mapping: RegisterCommands runs once, in FMainFrameModule::StartupModule, and the shell polls Apply() for the session
 * anyway, so a late MainFrame load is covered too.
 */
namespace TheatreShellKeyGuard
{
	/** The MainFrame binding context (FMainFrameCommands' context name). */
	FName GetMainFrameContextName();

	/** Command names, inside the MainFrame context, whose keyboard route is removed. */
	const TArray<FName>& GetBlockedCommandNames();

	/**
	 * Pure core: for each blocked command name, resolve its FUICommandInfo through LookupCommand and, if List still maps an
	 * action for it, unmap it. Returns how many were unmapped by THIS call (0 once everything is already unmapped).
	 */
	int32 UnmapBlockedCommands(FUICommandList& List, TFunctionRef<TSharedPtr<const FUICommandInfo>(FName)> LookupCommand);

	/**
	 * Resolve MainFrame's real action list and apply UnmapBlockedCommands to it. Idempotent and cheap (one module-pointer
	 * lookup plus two map finds), so the run loop may call it periodically.
	 *
	 * @return Number of commands unmapped by this call, or INDEX_NONE if the MainFrame module is not loaded (nothing to do).
	 */
	int32 Apply();
}
