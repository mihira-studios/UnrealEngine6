// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreMocap, Log, All);

/** What the user asked for (the Video step's result). */
struct FTheatreMocapJobSpec
{
	FString VideoPath;            // absolute
	double InSeconds = -1.0;      // -1 = start of the video
	double OutSeconds = -1.0;     // -1 = end of the video
	int32 People = 1;             // 1 or 2
	FName ShotName;
	FString LayoutLayerPath;      // the shot's lay layer: fixes takes/mocap/ and the file names
	int32 ShotStartFrame = 1001;
	double ShotFps = 24.0;
};

/** The four stages the C2 progress screen shows. */
enum class ETheatreMocapStage : uint8
{
	Prepare,
	TrackBody,   // two people only (SAM 3 on the tracking server)
	SolveBody,
	WriteTake,
};

enum class ETheatreMocapJobState : uint8
{
	Running,
	Succeeded,
	Failed,
	Cancelled,
};

/** A snapshot for the UI, refreshed at 2 Hz. */
struct FTheatreMocapProgress
{
	ETheatreMocapStage Stage = ETheatreMocapStage::Prepare;
	/** 0..100, from the stage weights and, inside Solve body, the solver's own per-frame reports. */
	float Percent = 0.f;
	/** "pass 3 of 5 · p1 frame 96 of 160", "waiting on the tracking server · 1 job ahead", ... */
	FString Detail;
	double ElapsedSeconds = 0.0;
	/** Seconds per stage that has finished (index = ETheatreMocapStage); < 0 = not finished. */
	double StageSeconds[4] = { -1.0, -1.0, -1.0, -1.0 };
	/** No progress line for UTheatreMocapSettings::StallSeconds. */
	bool bStalled = false;
};

/** The result of a finished job. */
struct FTheatreMocapResult
{
	ETheatreMocapJobState State = ETheatreMocapJobState::Running;
	/** The stage it stopped in (failures). */
	ETheatreMocapStage Stage = ETheatreMocapStage::Prepare;
	/** Plain reason for a failure, from the tool's FAILED line where there is one. */
	FString Error;
	FString TakeDir;
	FString TakeName;              // mocap_v001
	TMap<FString, FString> Files;  // p1 -> .../sq01_0010_mocap_v001_p1.usda
	int32 FirstFrame = 0;
	int32 LastFrame = 0;
	FString JobDir;
	FString ToolLog;               // run.log
};

/**
 * One Solve Mocap run: mocap-to-metahuman.exe on Theatre's own Unreal and the MocapSolver project, then
 * animlib.write_mocap_take. Game thread only; polls on the core ticker. One job at a time (FTheatreMocapLauncher).
 *
 * Progress sources (user decision 2026-11-05: read the logs, no progress plugin):
 *   - the tool's run.log in the job's --out folder: stage lines ("trimmed ... (N frames)", "tracking people",
 *     "waiting on the server: K job(s) ahead", "starting Unreal", "[clip_pN] solve", "FAILED ...", "N/M clips done");
 *   - the solver editor's log (MocapSolver_mocap.log, LogMetaHumanPerformance=Verbose in the project's
 *     DefaultEngine.ini): "Processed Frame N (Frame range 1, Stage S)", every frame of each of the 5 passes.
 *
 * Work files stay under %LOCALAPPDATA%\Theatre\MocapJobs\<shot>_<time>\ (never in publish). job.json there records the
 * spec, the tool's pid and the state, for the "finished after Theatre stopped" prompt (C4).
 */
class FTheatreMocapJob : public TSharedFromThis<FTheatreMocapJob>
{
public:
	DECLARE_DELEGATE_OneParam(FOnFinished, const FTheatreMocapResult&);

	explicit FTheatreMocapJob(const FTheatreMocapJobSpec& InSpec);
	~FTheatreMocapJob();

	/** Starts the tool. False with OutError when it could not start (nothing is left running then). */
	bool Start(FString& OutError);

	/** Stops the tool and its Unreal at once. Nothing is written; OnFinished fires with Cancelled. */
	void Cancel();

	/**
	 * Polls the logs and the process now. The core ticker does this on its own, but it does not run inside a modal
	 * loop (the paused C2 screen), so that screen calls Poll from its Tick. Rate-limited to 2 Hz either way.
	 */
	void Poll() { Tick(0.f); }

	/** After a failure in Write take (e.g. disk full): writes the take again from the kept solve. */
	bool RetryWriteTake();

	/** The four stages' shares of the bar (index = ETheatreMocapStage), summing to 100. Track body is 0 for one person. */
	static void GetStageWeights(int32 People, float OutWeights[4]);

	bool IsRunning() const { return Result.State == ETheatreMocapJobState::Running; }
	const FTheatreMocapProgress& GetProgress() const { return Progress; }
	const FTheatreMocapJobSpec& GetSpec() const { return Spec; }
	const FString& GetJobDir() const { return JobDir; }
	FString GetToolLogPath() const;

	FOnFinished OnFinished;

	/** %LOCALAPPDATA%\Theatre (FPlatformProcess::UserSettingsDir()/Theatre). */
	static FString GetTheatreLocalDir();

	/**
	 * Module start: deletes solve data that a finished (or long-dead) solve left behind - the pre-release solver copy
	 * (%LOCALAPPDATA%\Theatre\MocapSolver), out\ of every job that is no longer running, the wrapper's working
	 * projects when no solve is running, and any interrupted delete. Unless UTheatreMocapSettings::bKeepSolveData.
	 */
	static void CleanUpFinishedSolves();

	/** Deletes JobDir's out\ folder in the background (Review closed, or the solve failed). */
	static void DeleteJobOutput(const FString& InJobDir);

private:
	static constexpr int32 SolverPasses = 5;

	bool Tick(float DeltaTime);
	void PollToolLog();
	void PollSolverLog();
	void HandleToolLine(const FString& Line);
	void UpdatePercent();
	void OnToolExited();
	void WriteTake();
	void Finish(ETheatreMocapJobState InState, const FString& InError = FString());
	void WriteJobJson() const;
	void SetStage(ETheatreMocapStage NewStage);

	/** Reads lines appended to Path since Offset (shared read; a shorter file = rotated, read from 0). */
	static void ReadNewLines(const FString& Path, int64& InOutOffset, FString& InOutPartial, TArray<FString>& OutLines);

	FTheatreMocapJobSpec Spec;
	FTheatreMocapProgress Progress;
	FTheatreMocapResult Result;

	FString JobDir;
	FString OutDir;
	FString SolverLogPath;
	FString WorkProjectDir;   // the wrapper's project for this solve: deleted when the solve ends

	FProcHandle ToolProcess;
	uint32 ToolPid = 0;
	FTSTicker::FDelegateHandle TickerHandle;

	double StartSeconds = 0.0;
	double StageStartSeconds = 0.0;
	double LastPollSeconds = 0.0;
	double LastActivitySeconds = 0.0;

	int64 ToolLogOffset = 0;
	FString ToolLogPartial;
	int64 SolverLogOffset = 0;
	FString SolverLogPartial;

	// Solve accounting.
	int32 FramesTotal = 0;          // from "trimmed ... (N frames)", else the largest frame seen in a finished pass
	int32 PerformersStarted = 0;    // "[clip_pN] solve" lines seen (the tool's view)
	int32 SolverPerformer = 0;      // 1-based performer the solver's frames belong to (0 = no frame yet)
	double PassCompleteSeconds = 0.0; // when the current pass reported its last frame (the next one is computing)
	int32 SolverPass = 0;           // 1..5, current performer
	int32 SolverFrame = -1;         // last processed frame, current pass
	int32 MaxFrameSeen = -1;
	bool bSawFailed = false;
	bool bTrackingUsed = false;
	FString ToolFailure;
};
