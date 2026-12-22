// Copyright Epic Games, Inc. All Rights Reserved.

#include "Theatre.h"
#include "HAL/IConsoleManager.h"
#include "TheatreGenAnimSettings.h"
#include "TheatreRecomposeHarness.h"	// measurement-only console commands
#include "Blocking/TheatreNavHarness.h"	// spike: procedural blocking nav solve
#include "Blocking/TheatreNavDrive.h"	// spike Part 0a: ADR 32 D4 polyline drive
#include "Blocking/TheatreNavGroup.h"	// formation baseline: ADR 35 D2 measurement
#include "Usd/TheatreTakeOffsetWriteBack.h"	// take-animated prim edits -> per-shot offset op
#include "Usd/TheatrePlaybackBounds.h"	// played-back characters' bounds follow the pose
#include "Usd/TheatreSceneFormat.h"	// "made with an older Theatre. Upgrade it?" on every stage open
#include "Sync/TheatreSync.h"	// show sync: a scene not checked out by this user opens read-only (slice D1)
#include "Usd/TheatrePrevizPins.h"	// previz pins: missing-version alarm + "vNNN is available" on every stage open
#include "Physics/TheatreStageCollision.h"	// stage-asset collision policy (doc 78 §3 B)
#include "TheatreStatics.h"
#include "TheatreLevelEnvironment.h"
#include "TheatreRenderChild.h"
#include "IPythonScriptPlugin.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformCrashContext.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "UnrealUSDWrapper.h"
#include "USDClassesModule.h"
#include "USDConversionUtils.h"
#include "USDErrorUtils.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "Actions/TheatreOpenUsdStage.h"
#include "Engine/Blueprint.h"
#include "Editor.h"
#include "Engine/World.h"

// JSON + base64 support
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/Base64.h"

#define LOCTEXT_NAMESPACE "FTheatreModule"

void FTheatreModule::StartupModule()
{
	// A viewport/details edit of a take-animated prim becomes a per-shot offset instead of UE's stock
	// write-back baking the whole take into `edits` (lead ruling 2026-10-08; TheatreTakeOffsetWriteBack.h).
	TheatreTakeOffsetWriteBack::Register();

	// Played-back characters' bounds follow their animated pose (they have no physics asset - see the
	// USD.GeneratePhysicsAssets note below - so the engine's own box is the bind pose; TheatrePlaybackBounds.h).
	TheatrePlaybackBounds::Register();

	// The Python crash trace (theatre_dispatch.py: faulthandler writes every thread's Python stack to this
	// file on a native crash, before UE's handler) travels with the crash report: the crash handler moves
	// registered files into the report folder. Same name rule as PYTHON_CRASH_FILE_PREFIX there. A session
	// whose Python never imported theatre_dispatch has no such file, and the handler skips it.
	FGenericCrashContext::AddFile(FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectLogDir(),
		FString::Printf(TEXT("TheatrePythonCrash-%u.log"), FPlatformProcess::GetCurrentProcessId()))));

	// The stock camera-preview PIP (ULevelEditorViewportSettings::bPreviewSelectedCameras) is NOT forced off
	// here any more. Lead ruling 2026-09-28 supersedes the earlier "disable it outright": PIPs stay available
	// everywhere EXCEPT while the Camera Console is open, which FTheatreCameraConsoleModule::BeginConsolePilot /
	// RestoreConsolePilot own (snapshot, force off, restore on close). Nothing else may turn it off.

	TheatreExecutePythonConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.TheatreExecutePythonCmd"),
			TEXT("Execute a python command via ExecutePythonCmd(PythonCmd, Args, KeyArgs). "
				"Usage: Theatre.ExecutePython python_cmd arg1 arg2 key1=value1"),
			FConsoleCommandWithArgsDelegate::CreateRaw(
				this,
				&FTheatreModule::HandleTheatreExecutePythonCmd
			)
		)
	);

	// --- MEASUREMENT ONLY: stage re-composition cost harness -----------------------------
	// Same registration pattern as above. These only sequence existing UTheatreStatics calls
	// and mark the log; the timings themselves are gated behind Theatre.Recompose.LogTimings.
	MeasureRecomposeConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose"),
			TEXT("Measurement only. Enter/Exit Shot Design N times, one op per tick, for a repeatable capture. "
				"Usage: Theatre.MeasureRecompose [StagePath] [Iterations] [SettleSeconds]. "
				"StagePath defaults to the loaded USD stage actor's root layer. "
				"Requires Theatre.Recompose.LogTimings 1 to emit numbers."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunMeasureRecompose)
		)
	);

	MeasureRecomposeDispatchConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose.Dispatch"),
			TEXT("Measurement only. One theatre_dispatch call on the same timer+transaction scaffold as "
				"Enter/ExitShotDesign, for a controlled fast-vs-slow comparison. "
				"Usage: Theatre.MeasureRecompose.Dispatch [-notransaction] <cmd> <arg|key=value>... "
				"All args are sent as strings."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunInstrumentedDispatch)
		)
	);

	MeasureRecomposeSetTransformConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose.SetTransform"),
			TEXT("Measurement only. The known-FAST case (set_prim_transform, typed translate list) on the "
				"same instrument as Enter/ExitShotDesign. "
				"Usage: Theatre.MeasureRecompose.SetTransform [-notransaction] <PrimPath> <X> <Y> <Z> [StagePath]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunSetTransform)
		)
	);

	// --- SPIKE: procedural blocking nav solve ---------------------------------------------
	// Same registration pattern again. Console-driven rather than Python- or automation-driven
	// because it must fire AFTER the USD stage has finished spawning actors — ADR 22 §1.1's earlier
	// spike found that continuation outlives a single synchronous script call.
	NavProbeConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavProbe"),
			TEXT("Spike. Gather collision geometry in a box spanning two world-space points, log the "
				"bake report, and dump the triangle soup to OBJ. "
				"Usage: Theatre.NavProbe <X0> <Y0> <Z0> <X1> <Y1> <Z1> [ObjPath]. "
				"Requires the Theatre.Nav.Agent* CVars to be set first - they have no usable defaults "
				"by design."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavHarness::RunNavProbe)
		)
	);

	// --- SPIKE Part 0a: does RequestMove actually drive a polyline FNavigationPath? -------
	// ADR 32 D4 chose that mechanism and states it has ZERO production mileage engine-wide.
	// Settle it before the 2.7GB proxy-animation payload lands and before Part 2 is built on
	// top of it. Consumes the path Theatre.NavProbe just solved rather than re-solving, so a
	// movement failure cannot be confused with a different path.
	NavDriveConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavDrive"),
			TEXT("Spike. Drive a bare ATheatreActor along the path Theatre.NavProbe last solved, via "
				"UTheatrePathFollowingComponent and a bare polyline FNavigationPath. "
				"Usage: Theatre.NavDrive [AcceptanceRadiusCm]. "
				"Run Theatre.NavProbe first - this command does not solve its own path. "
				"Logs status transitions and dumps the traversed positions to OBJ."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavDrive::RunNavDrive)
		)
	);

	NavDriveAbortConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavDrive.Abort"),
			TEXT("Cancels an in-flight Theatre.NavDrive and removes its tick instrument. Safe when idle."),
			FConsoleCommandDelegate::CreateStatic(&TheatreNavDrive::AbortActiveDrive)
		)
	);

	// --- Formation baseline: do N characters' paths funnel through one corner? ------------
	// The measurement that ADR 35 D2 and the formation offset will be judged against. Solve-side
	// only and deliberately so - convergence is a property of the path, not of the driving, so it
	// needs no actor, no AnimBP and no motion matching to observe. See Blocking/TheatreNavGroup.h
	// for why this is one bake over N mark pairs rather than N runs of Theatre.NavProbe.
	NavGroupAddConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupAdd"),
			TEXT("Append one character to the formation roster. "
				"Usage: Theatre.NavGroupAdd <sx> <sy> <sz> <gx> <gy> <gz>, UE world cm."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupAdd)
		)
	);

	NavGroupClearConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupClear"),
			TEXT("Empty the formation roster."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupClear)
		)
	);

	NavGroupListConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupList"),
			TEXT("Log the formation roster and its authored spread, without solving."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupList)
		)
	);

	NavGroupSolveConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupSolve"),
			TEXT("Solve every rostered character over ONE navmesh baked across the union of their "
				"marks, then report the shared-waypoint census and the spread-versus-arc-length "
				"profile. Usage: Theatre.NavGroupSolve [ObjPath]. "
				"Requires the Theatre.Nav.Agent* CVars, same as Theatre.NavProbe."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupSolve)
		)
	);

	// Mark authoring from the console. Theatre.exe has no Place Actors panel, so these ARE the
	// authoring surface for nav marks - not a convenience alongside dragging.
	NavMarkAddConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkAdd"),
			TEXT("Create or move a nav mark actor. "
				"Usage: Theatre.NavMarkAdd <characterIndex> <start|goal> <x> <y> <z>, UE world cm. "
				"Re-running with new coordinates moves the existing mark rather than adding a second."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkAdd)
		)
	);

	NavMarkFromPrimConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkFromPrim"),
			TEXT("Place a nav mark at a USD prim's generated component, plus an optional offset. "
				"Usage: Theatre.NavMarkFromPrim <characterIndex> <start|goal> <primPath> [dx] [dy] [dz]."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkFromPrim)
		)
	);

	NavMarkNudgeConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkNudge"),
			TEXT("Move a nav mark relative to where it is. "
				"Usage: Theatre.NavMarkNudge <characterIndex> <start|goal> <dx> <dy> <dz>."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkNudge)
		)
	);

	NavMarkActionConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkAction"),
			TEXT("Author what a character does on arrival at a nav mark - a hold, a turn, or both. "
				"Usage: Theatre.NavMarkAction <characterIndex> <start|goal|viaN> <holdSeconds> "
				"[travel | arrow <yawDeg> | rel <deltaDeg>] [turnfirst]."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkAction)
		)
	);

	NavMarkListConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkList"),
			TEXT("Log every nav mark as a replayable Theatre.NavMarkAdd line. Mark actors are "
				"transient and die with the process; this is how a placement is kept."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkList)
		)
	);

	NavMarkClearConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavMarkClear"),
			TEXT("Destroy every nav mark actor. Does not clear the solve roster."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavMarkClear)
		)
	);

	NavDeferredConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavDeferred"),
			TEXT("Run a console command after a wall-clock delay. "
				"Usage: Theatre.NavDeferred <DelaySeconds> <command and args...>. "
				"Exists because -ExecCmds fires at engine init, before the USD stage has spawned its "
				"actors - an unattended run without this reads an empty world."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavDeferred)
		)
	);

	NavGroupClearDrawConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupClearDraw"),
			TEXT("Remove the persistent debug lines Theatre.NavGroupSolve drew for the paths."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupClearDraw)
		)
	);

	NavGroupDriveConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupDrive"),
			TEXT("Spawn one proxy per solved character and drive them ALL AT ONCE along the paths "
				"Theatre.NavGroupSolve produced, logging the group's cross-track width over time. "
				"Usage: Theatre.NavGroupDrive [AcceptanceRadiusCm]. Run Theatre.NavGroupSolve first."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupDrive)
		)
	);

	NavGroupDriveAbortConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupDrive.Abort"),
			TEXT("Cancels an in-flight Theatre.NavGroupDrive and removes its tick instrument."),
			FConsoleCommandDelegate::CreateStatic(&TheatreNavGroup::AbortGroupDrive)
		)
	);

	NavGroupFromWorldConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupFromWorld"),
			TEXT("Build the formation roster from ATheatreNavMark actors placed in the viewport. "
				"Marks pair by CharacterIndex; each character needs exactly one Start and one Goal. "
				"Refuses without changing the roster if any pair is malformed."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupFromWorld)
		)
	);

	NavGroupStashConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.NavGroupStash"),
			TEXT("Hand one solved character's path to Theatre.NavDrive, so each can be driven in turn. "
				"Usage: Theatre.NavGroupStash <index>. Run Theatre.NavGroupSolve first."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreNavGroup::RunNavGroupStash)
		)
	);

	// Keep the stock editor camera-frustum gizmo in sync with each camera's Filmback -
	// see UTheatreStatics::RefreshCameraGizmos for the root cause this works around
	// (Epic's own USD camera translator never calls UCineCameraComponent::RecalcDerivedData()).
	OnUsdStageActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddRaw(this, &FTheatreModule::HandleUsdStageActorLoaded);

	// No fog, atmosphere or clouds in the level under a Theatre scene (editor start-up level and render child level).
	TheatreLevelEnvironment::Startup();

	// A sequence older than this Theatre's scene format (doc 105): offer the upgrade however its stage was opened (scene
	// root, shot root, level load, USD Stage editor), once per sequence per session.
	// Show sync (slice D1): a scene not checked out by this user on this machine opens read-only. Before the upgrade offer:
	// it decides synchronously on every stage open, so a read-only sequence is locked before the (deferred) offer looks.
	TheatreSync::Startup();
	TheatreSceneFormat::Startup();

	// Previz pins (doc 113 section 4, slice D2): the same open hook; silent while theatre_py's versioned layout is off.
	TheatrePrevizPins::Startup();

	// Theatre does no physics simulation, so the auto-generated per-bone PhysicsAsset that
	// FUsdSkelSkeletonTranslator builds for every skinned mesh (FPhysicsAssetUtils::CreateFromSkeletalMesh,
	// USDSkelSkeletonTranslator.cpp) is pure overhead here - it can dominate stage-load time for any
	// character with more than a handful of bones (confirmed live: tens of seconds for one skeleton).
	// NOT free, though (found 2026-10-25): the physics asset is what USkinnedMeshComponent::CalcMeshBound
	// uses to bound a posed character. Without it a generated component's bounds are the bind-pose box
	// moved by the root bone, which a folded / fallen / ragdolled body leaves (culled while on screen).
	// TheatrePlaybackBounds (registered above) restores pose-following bounds without the physics asset;
	// re-enabling this CVar would make it step aside (it skips components that have one). Scoped to skeletal meshes only -
	// this CVar is specific to FUsdSkelSkeletonTranslator's PhysicsAsset step and has no effect on static
	// mesh collision. Set here (not project config) so the behaviour travels with the plugin.
	if (IConsoleVariable* GeneratePhysicsAssetsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.GeneratePhysicsAssets")))
	{
		GeneratePhysicsAssetsCVar->Set(false, ECVF_SetByCode);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("USD.GeneratePhysicsAssets CVar not found - USDImporter's skeleton "
			"translator may not be loaded, or the CVar was renamed. Skeletal mesh stage loads will pay "
			"the PhysicsAsset generation cost."));
	}

	// Importing theatre_dispatch regenerates theatre_api.pyi / theatre_tools.json in the plugin's Content when a lib
	// is newer - a render child doing that concurrently with the lead's editor races a git-tracked file. The render
	// path runs no Python, so a render child skips the import outright. Everything above (the physics-asset CVar,
	// the camera derived-data hook) stays: it changes how the stage translates, and the render must match the editor.
	if (TheatreRenderChild::IsRenderChild())
	{
		UE_LOG(LogTemp, Display, TEXT("[render child] Theatre Python modules NOT imported."));
	}
	else
	{
		ImportTheatrePythonModules();
	}

	// Phase F (doc 55 PF8/PF9): push the persistent GenAnim/nav solver settings INTO their existing
	// Theatre.Nav.*/Theatre.Nav.Corner.* CVars at ECVF_SetByProjectSetting. Deliberately once, here, at
	// startup only - PostEditChangeProperty re-exports on every settings edit; nothing else needs to
	// call this. No CVar default changes, no new CVar (PF9) - see TheatreGenAnimSettings.h/.cpp.
	GetMutableDefault<UTheatreGenAnimSettings>()->ApplyToConsoleVariables();
}

void FTheatreModule::ShutdownModule()
{
	TheatreTakeOffsetWriteBack::Unregister();
	TheatrePlaybackBounds::Unregister();

	TheatreRecomposeHarness::CancelActiveRun();

	TheatrePrevizPins::Shutdown();
	TheatreSceneFormat::Shutdown();
	TheatreSync::Shutdown();
	TheatreLevelEnvironment::Shutdown();

	AUsdStageActor::OnActorLoaded.Remove(OnUsdStageActorLoadedHandle);
	OnUsdStageActorLoadedHandle.Reset();

	for (const TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>& Pair : UsdPrimChangedHandles)
	{
		if (AUsdStageActor* StageActor = Pair.Key.Get())
		{
			StageActor->OnPrimChanged.Remove(Pair.Value);
		}
	}
	UsdPrimChangedHandles.Empty();

	TheatreExecutePythonConsoleCmd.Reset();
	MeasureRecomposeConsoleCmd.Reset();
	MeasureRecomposeDispatchConsoleCmd.Reset();
	MeasureRecomposeSetTransformConsoleCmd.Reset();
}

void FTheatreModule::HandleUsdStageActorLoaded(AUsdStageActor* StageActor)
{
	if (!IsValid(StageActor))
		return;

	// Bind this stage actor's own OnPrimChanged exactly once, even if OnActorLoaded fires for
	// it again later (e.g. RootLayer re-set) - TMap::Add on an existing key just overwrites the
	// old (already-removed-below) handle rather than double-binding.
	TWeakObjectPtr<AUsdStageActor> WeakStageActor(StageActor);
	if (FDelegateHandle* Existing = UsdPrimChangedHandles.Find(WeakStageActor))
	{
		StageActor->OnPrimChanged.Remove(*Existing);
	}

	UsdPrimChangedHandles.Add(
		WeakStageActor,
		StageActor->OnPrimChanged.AddRaw(this, &FTheatreModule::HandleUsdPrimChanged, StageActor)
	);

	// Cameras just got (re)generated by the translator; sync their gizmos immediately rather
	// than waiting on the first incremental OnPrimChanged.
	UTheatreStatics::RefreshCameraGizmos(StageActor);

	// Stage-asset collision policy (doc 78 §3 B): complex-as-simple on every generated static mesh. OnActorLoaded fires
	// BEFORE the load (USDStageActor.cpp:4136), so the pass is deferred to the next tick.
	TheatreStageCollision::RequestPass(StageActor, TEXT("stage loaded"));
}

void FTheatreModule::HandleUsdPrimChanged(const FString& PrimPath, bool bResync, AUsdStageActor* StageActor)
{
	if (!IsValid(StageActor))
		return;

	// Any change can rebuild a mesh (a resync, or an Update that re-runs the translator), and a rebuilt mesh comes back with
	// the engine's CTF_UseDefault. Debounced to one pass per tick; a pass over unchanged meshes only walks components.
	TheatreStageCollision::RequestPass(StageActor, bResync ? TEXT("prim resync") : TEXT("prim update"));

	// Cheap (no Python dispatch) pre-filter: for a plain attribute/property change on a single
	// prim, only bother re-syncing gizmos if that prim is itself a camera. A structural resync
	// (sublayer insert/remove, payload load - e.g. a DCC camera-take/animation import) can report
	// an ancestor path while swapping in a camera further down the subtree, so for those we can't
	// cheaply rule it out and just run the (still python-dispatch-free) refresh unconditionally.
	if (!bResync && !UTheatreStatics::IsCameraPrim(PrimPath, StageActor))
		return;

	UTheatreStatics::RefreshCameraGizmos(StageActor);
}

void FTheatreModule::HandleTheatreExecutePythonCmd(const TArray<FString>& Args)
{
	if (Args.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Usage: Theatre.ExecutePython python_cmd arg1 arg2 key1=value1"));
		return;
	}

	// First arg: function / command string
	const FString PythonCmd = Args[0];

	TArray<FPythonArg> PosArgs;
	TMap<FString, FPythonArg> KeyArgs;

	for (int32 i=1; i<Args.Num(); i++)
	{
		const FString& Token = Args[i];

		FString key, value;
		if (Token.Split(TEXT("="), &key, &value))
		{
			FPythonArg arg;
			arg.JsonValue = TheatreJson::Val(value);
			KeyArgs.Add(key, arg);
		}
		else
		{
			FPythonArg arg;
			arg.JsonValue = TheatreJson::Val(Token);
			PosArgs.Add(arg);
		}
	}

	const FString Result = UTheatreStatics::TheatreExecutePythonCmd(PythonCmd, PosArgs, KeyArgs);
	if (Result == FString::Printf(TEXT("")))
	{
		UE_LOG(LogTemp, Error, TEXT("Execute Python Cmd failed for: %s"), *PythonCmd);
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("%s"), *Result);
}

void FTheatreModule::ImportTheatrePythonModules()
{
	if (!IPythonScriptPlugin::Get())
	{
		UE_LOG(LogTemp, Log, TEXT("PythonScriptPlugin not loaded. Skipping loading Theatre Python Modules."));
		return;
	}

	// Find Theatre's Content/Python folder
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));

	const FString PluginContentDir = Plugin->GetContentDir();
	const FString PythonDir = FPaths::Combine(PluginContentDir, TEXT("Python"));

	if (!FPaths::DirectoryExists(PythonDir))
	{
		UE_LOG(LogTemp, Error, TEXT("Couldn't find the Theatre python directory."));
		return;
	}

	// Make sure that the Content/python directory is in sys.path
	IFileManager& FileManager = IFileManager::Get();
	FileManager.IterateDirectory(*FPaths::Combine(PythonDir, TEXT("scripts")),
		[this](const TCHAR* FileNameOrDir, bool bIsDir)->bool
		{
			if (bIsDir)
			{
				return true;
			}

			const FString FullPath(FileNameOrDir);
			if (FPaths::GetExtension(FullPath) != TEXT("py"))
			{
				return true;
			}

			const FString ModuleName = FPaths::GetBaseFilename(FullPath);

			// Python identifiers can't have spaces, dashes etc.
			if (!FChar::IsAlpha(ModuleName[0]))
			{
				UE_LOG(LogTemp, Warning, TEXT("Skipping python file with non-standard naming %s"), *ModuleName);
				return true;
			}

			const FString ImportCmd = FString::Printf(
				TEXT("from scripts.%s import %s"),
				*ModuleName,
				*ModuleName
			);

			FPythonCommandEx LdMdlCmdEx;
			LdMdlCmdEx.Command = ImportCmd;
			LdMdlCmdEx.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;

			const bool bOk = IPythonScriptPlugin::Get()->ExecPythonCommandEx(LdMdlCmdEx);
			if (!bOk)
			{
				UE_LOG(LogTemp, Error, TEXT("Failed to import python command %s"), *ModuleName);
			}
			else
			{
				UE_LOG(LogTemp, Log, TEXT("Imported Python command %s"), *ModuleName);
			}

			return true;
		}
	);
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FTheatreModule, Theatre)