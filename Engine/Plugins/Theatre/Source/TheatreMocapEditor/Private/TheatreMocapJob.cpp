// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapJob.h"

#include "TheatreMocapSettings.h"
#include "TheatreMocapUtils.h"
#include "TheatreStatics.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Internationalization/Regex.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY(LogTheatreMocap);

namespace TheatreMocapJob
{
	constexpr double PollIntervalSeconds = 0.5;
	/** The most of a log read in one poll; older text is skipped (only the newest lines matter for progress). */
	constexpr int64 MaxReadBytes = 8 * 1024 * 1024;

	const TCHAR* StageName(ETheatreMocapStage Stage)
	{
		switch (Stage)
		{
		case ETheatreMocapStage::Prepare:   return TEXT("Prepare");
		case ETheatreMocapStage::TrackBody: return TEXT("Track body");
		case ETheatreMocapStage::SolveBody: return TEXT("Solve body");
		case ETheatreMocapStage::WriteTake: return TEXT("Write take");
		}
		return TEXT("?");
	}

	const TCHAR* StateName(ETheatreMocapJobState State)
	{
		switch (State)
		{
		case ETheatreMocapJobState::Running:   return TEXT("running");
		case ETheatreMocapJobState::Succeeded: return TEXT("succeeded");
		case ETheatreMocapJobState::Failed:    return TEXT("failed");
		case ETheatreMocapJobState::Cancelled: return TEXT("cancelled");
		}
		return TEXT("?");
	}

	/** "15:13:05 [clip] text" -> "[clip] text": run.log prefixes every line with the wall clock. */
	FString StripClock(const FString& Line)
	{
		if (Line.Len() > 9 && Line[2] == TEXT(':') && Line[5] == TEXT(':') && Line[8] == TEXT(' ')
			&& FChar::IsDigit(Line[0]) && FChar::IsDigit(Line[7]))
		{
			return Line.Mid(9);
		}
		return Line;
	}

	FString Quote(const FString& Path)
	{
		return FString::Printf(TEXT("\"%s\""), *FPaths::ConvertRelativePathToFull(Path).Replace(TEXT("/"), TEXT("\\")));
	}

	/**
	 * The install wrapper (mocap.ps1) stops with a PowerShell error before the tool runs (no current.json, a component
	 * missing, the seed failing). Windows PowerShell prints the message, then "At <path>\mocap.ps1:<line> char:<col>":
	 * the line before that is the reason. Empty when the log holds no such error.
	 */
	FString ReadWrapperError(const FString& WrapperLogPath)
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *WrapperLogPath))
		{
			return FString();
		}
		for (int32 Index = 1; Index < Lines.Num(); ++Index)
		{
			if (Lines[Index].StartsWith(TEXT("At ")) && Lines[Index].Contains(TEXT("mocap.ps1:")))
			{
				return Lines[Index - 1].TrimStartAndEnd().Left(400);
			}
		}
		return FString();
	}

	TSharedPtr<FJsonObject> ReadJsonFile(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
	}
}

FTheatreMocapJob::FTheatreMocapJob(const FTheatreMocapJobSpec& InSpec)
	: Spec(InSpec)
{
}

FTheatreMocapJob::~FTheatreMocapJob()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	}
	// The tool is deliberately NOT stopped here: it runs in its own process so a solve carries on if Theatre goes
	// away (C4 "finished after Theatre stopped"). Only Cancel stops it.
	if (ToolProcess.IsValid())
	{
		FPlatformProcess::CloseProc(ToolProcess);
	}
}

void FTheatreMocapJob::DeleteJobOutput(const FString& InJobDir)
{
	if (!InJobDir.IsEmpty() && !GetDefault<UTheatreMocapSettings>()->bKeepSolveData)
	{
		TheatreMocap::RetireAndDeleteAsync(FPaths::Combine(InJobDir, TEXT("out")), TEXT("a solve's output"));
	}
}

void FTheatreMocapJob::CleanUpFinishedSolves()
{
	if (GetDefault<UTheatreMocapSettings>()->bKeepSolveData)
	{
		return;
	}
	const FString LocalDir = GetTheatreLocalDir();
	// Before the 2026-12-03 release, every machine that solved kept a copy of the solver project here (several GB).
	TheatreMocap::RetireAndDeleteAsync(FPaths::Combine(LocalDir, TEXT("MocapSolver")), TEXT("the pre-release solver copy"));
	TheatreMocap::DeleteRetiredLeftovers(LocalDir);

	// A solve runs in its own process and outlives Theatre: a job whose job.json says "running" and was updated in
	// the last two days may still be solving (this Theatre or another one), so its data and the wrapper's project stay.
	const FDateTime Stale = FDateTime::UtcNow() - FTimespan::FromDays(2.0);
	bool bAnyRunning = false;
	const FString JobsDir = FPaths::Combine(LocalDir, TEXT("MocapJobs"));
	TArray<FString> Jobs;
	IFileManager::Get().FindFiles(Jobs, *FPaths::Combine(JobsDir, TEXT("*")), /*Files*/ false, /*Directories*/ true);
	for (const FString& Job : Jobs)
	{
		const FString Dir = FPaths::Combine(JobsDir, Job);
		TheatreMocap::DeleteRetiredLeftovers(Dir);
		bool bRunning = false;
		if (const TSharedPtr<FJsonObject> Record = TheatreMocapJob::ReadJsonFile(FPaths::Combine(Dir, TEXT("job.json"))))
		{
			FDateTime Updated;
			bRunning = Record->GetStringField(TEXT("state")) == TEXT("running")
				&& FDateTime::ParseIso8601(*Record->GetStringField(TEXT("updated_utc")), Updated) && Updated > Stale;
		}
		bAnyRunning |= bRunning;
		if (!bRunning)
		{
			DeleteJobOutput(Dir);
		}
	}

	TheatreMocap::FMocapInstall Install;
	FString Ignored;
	if (TheatreMocap::ResolveMocapInstall(Install, Ignored))
	{
		const FString WorkRoot = FPaths::GetPath(Install.WorkProjectDir);
		TheatreMocap::DeleteRetiredLeftovers(WorkRoot);
		if (!bAnyRunning)
		{
			TArray<FString> Versions;
			IFileManager::Get().FindFiles(Versions, *FPaths::Combine(WorkRoot, TEXT("*")), /*Files*/ false, /*Directories*/ true);
			for (const FString& Version : Versions)
			{
				// "<ver>.seeding-*" belongs to the wrapper (it clears its own); ".deleting-*" was handled above.
				if (!Version.Contains(TEXT(".seeding-")) && !Version.Contains(TEXT(".deleting-")))
				{
					TheatreMocap::RetireAndDeleteAsync(FPaths::Combine(WorkRoot, Version), TEXT("a solver working project"));
				}
			}
		}
	}
}

FString FTheatreMocapJob::GetTheatreLocalDir()
{
	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("Theatre"));
}

FString FTheatreMocapJob::GetToolLogPath() const
{
	return FPaths::Combine(OutDir, TEXT("run.log"));
}

bool FTheatreMocapJob::Start(FString& OutError)
{
	const UTheatreMocapSettings* Settings = GetDefault<UTheatreMocapSettings>();
	if (!FPaths::FileExists(Spec.VideoPath))
	{
		OutError = FString::Printf(TEXT("the video is missing: %s"), *Spec.VideoPath);
		return false;
	}
	if (Spec.People != 1 && Spec.People != 2)
	{
		OutError = FString::Printf(TEXT("one or two performers only (asked for %d)"), Spec.People);
		return false;
	}
	// Release 2026-12-03: the install's mocap.cmd picks the active engine, tool and model weights, and seeds and
	// solves in its own writable project. Theatre no longer copies a project or names an engine.
	TheatreMocap::FMocapInstall Install;
	if (!TheatreMocap::ResolveMocapInstall(Install, OutError))
	{
		return false;
	}

	const FString JobName = FString::Printf(TEXT("%s_%s"), *Spec.ShotName.ToString(), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")));
	JobDir = FPaths::Combine(GetTheatreLocalDir(), TEXT("MocapJobs"), JobName);
	OutDir = FPaths::Combine(JobDir, TEXT("out"));
	if (!IFileManager::Get().MakeDirectory(*OutDir, /*Tree*/ true))
	{
		OutError = FString::Printf(TEXT("could not create the job folder %s"), *JobDir);
		return false;
	}

	// The solver editor's log. An older file is skipped: Unreal renames it to a -backup- copy when the editor starts,
	// and the new, shorter file is then read from its start (ReadNewLines).
	// The wrapper's project is <root>/projects/MocapSolver/<solver version> (mocap.ps1); that rule is duplicated here.
	SolverLogPath = FPaths::Combine(Install.WorkProjectDir, TEXT("Saved/Logs/MocapSolver_mocap.log"));
	WorkProjectDir = Install.WorkProjectDir;
	SolverLogOffset = IFileManager::Get().FileSize(*SolverLogPath);
	SolverLogOffset = FMath::Max<int64>(SolverLogOffset, 0);

	// --engine and --project come from the wrapper (never passed here: a later one on the command line would win).
	// Body only (--no-face), USD only (--no-fbx; the take is saved inside the shot as USD, user rule 2026-11-03), no
	// per-take Unreal project (--take-project off). Never --extra-projects: one solve at a time (decision 2026-11-04).
	FString Args = FString::Printf(TEXT("%s --out %s --no-fbx --take-project off --no-face --people %d"),
		*TheatreMocapJob::Quote(Spec.VideoPath), *TheatreMocapJob::Quote(OutDir), Spec.People);
	if (Spec.InSeconds >= 0.0)
	{
		Args += FString::Printf(TEXT(" --start %.3f"), Spec.InSeconds);
	}
	if (Spec.OutSeconds >= 0.0)
	{
		Args += FString::Printf(TEXT(" --end %.3f"), Spec.OutSeconds);
	}
	if (Spec.People > 1 && !Settings->TrackingServerUrl.IsEmpty())
	{
		Args += FString::Printf(TEXT(" --comfy \"%s\""), *Settings->TrackingServerUrl);
	}

	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job %s: \"%s\" %s"), *JobName, *Install.MocapCmd, *Args);

	// The tool writes no log file of its own: its progress lines go to the console. They are redirected into run.log in
	// the job folder through cmd.exe (a file, not a pipe, so the log keeps growing if Theatre goes away), with Python
	// unbuffered so each line lands as it is printed. Detached: the solve runs in its own process.
	FPlatformMisc::SetEnvironmentVar(TEXT("PYTHONUNBUFFERED"), TEXT("1"));
	const FString CmdLine = FString::Printf(TEXT("/S /C \"%s %s > %s 2>&1\""),
		*TheatreMocapJob::Quote(Install.MocapCmd), *Args, *TheatreMocapJob::Quote(GetToolLogPath()));
	ToolProcess = FPlatformProcess::CreateProc(TEXT("cmd.exe"), *CmdLine, /*bLaunchDetached*/ true, /*bLaunchHidden*/ true,
		/*bLaunchReallyHidden*/ true, &ToolPid, /*PriorityModifier*/ 0, /*OptionalWorkingDirectory*/ *OutDir, /*PipeWriteChild*/ nullptr);
	if (!ToolProcess.IsValid())
	{
		OutError = FString::Printf(TEXT("could not start '%s'"), *Install.MocapCmd);
		return false;
	}

	StartSeconds = FPlatformTime::Seconds();
	StageStartSeconds = StartSeconds;
	LastActivitySeconds = StartSeconds;
	Result = FTheatreMocapResult();
	Result.JobDir = JobDir;
	Result.ToolLog = GetToolLogPath();
	Progress = FTheatreMocapProgress();
	Progress.Detail = TEXT("Starting the solver");
	WriteJobJson();

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FTheatreMocapJob::Tick), 0.0f);
	return true;
}

void FTheatreMocapJob::Cancel()
{
	if (!IsRunning())
	{
		return;
	}
	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job cancelled at %s; stopping the tool (pid %u) and its Unreal."), TheatreMocapJob::StageName(Progress.Stage), ToolPid);
	if (ToolProcess.IsValid() && FPlatformProcess::IsProcRunning(ToolProcess))
	{
		FPlatformProcess::TerminateProc(ToolProcess, /*KillTree*/ true);
	}
	Finish(ETheatreMocapJobState::Cancelled);
}

bool FTheatreMocapJob::Tick(float /*DeltaTime*/)
{
	if (!IsRunning())
	{
		TickerHandle.Reset();
		return false;
	}
	const TSharedRef<FTheatreMocapJob> Keep = AsShared();   // OnFinished may release the owner's reference

	const double Now = FPlatformTime::Seconds();
	if (Now - LastPollSeconds < TheatreMocapJob::PollIntervalSeconds)
	{
		return true;
	}
	LastPollSeconds = Now;

	PollToolLog();
	if (!IsRunning())
	{
		TickerHandle.Reset();
		return false;
	}
	// Always: the solver's frame lines are the ground truth for Solve body, even if the tool's stage line is late.
	if (Progress.Stage != ETheatreMocapStage::WriteTake)
	{
		PollSolverLog();
	}

	Progress.ElapsedSeconds = Now - StartSeconds;
	Progress.bStalled = Progress.Stage == ETheatreMocapStage::SolveBody
		&& Now - LastActivitySeconds > GetDefault<UTheatreMocapSettings>()->StallSeconds;
	UpdatePercent();

	if (!FPlatformProcess::IsProcRunning(ToolProcess))
	{
		PollToolLog();   // the last lines ("done ...", "1/1 clips done") may land just before exit
		OnToolExited();
		TickerHandle.Reset();
		return false;
	}
	return true;
}

void FTheatreMocapJob::ReadNewLines(const FString& Path, int64& InOutOffset, FString& InOutPartial, TArray<FString>& OutLines)
{
	// FILEREAD_AllowWrite: the writer still has the file open.
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_AllowWrite | FILEREAD_Silent));
	if (!Reader)
	{
		return;
	}
	const int64 Size = Reader->TotalSize();
	if (Size < InOutOffset)
	{
		InOutOffset = 0;   // rotated
		InOutPartial.Reset();
	}
	if (Size == InOutOffset)
	{
		return;
	}
	if (Size - InOutOffset > TheatreMocapJob::MaxReadBytes)
	{
		InOutOffset = Size - TheatreMocapJob::MaxReadBytes;
		InOutPartial.Reset();
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(Size - InOutOffset);
	Reader->Seek(InOutOffset);
	Reader->Serialize(Bytes.GetData(), Bytes.Num());
	InOutOffset = Size;

	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	FString Text = InOutPartial + FString(Converted.Length(), Converted.Get());
	InOutPartial.Reset();

	int32 LineStart = 0;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		if (Text[Index] == TEXT('\n'))
		{
			FString Line = Text.Mid(LineStart, Index - LineStart);
			Line.RemoveFromEnd(TEXT("\r"));
			OutLines.Add(MoveTemp(Line));
			LineStart = Index + 1;
		}
	}
	InOutPartial = Text.Mid(LineStart);
}

void FTheatreMocapJob::PollToolLog()
{
	TArray<FString> Lines;
	ReadNewLines(GetToolLogPath(), ToolLogOffset, ToolLogPartial, Lines);
	if (!Lines.IsEmpty())
	{
		LastActivitySeconds = FPlatformTime::Seconds();
	}
	for (const FString& Line : Lines)
	{
		HandleToolLine(Line);
		if (!IsRunning())
		{
			return;
		}
	}
}

void FTheatreMocapJob::HandleToolLine(const FString& RawLine)
{
	const FString Line = TheatreMocapJob::StripClock(RawLine);
	if (Line.IsEmpty() || Line.StartsWith(TEXT("Traceback")) || Line.StartsWith(TEXT("  ")))
	{
		return;
	}

	if (Line.StartsWith(TEXT("FAILED ")))
	{
		// "FAILED <video>: <reason>". After a tracking failure the tool still starts Unreal and closes it ~35 s later
		// (2026-11-04); Theatre stops the job itself rather than waiting for that.
		bSawFailed = true;
		ToolFailure = Line.Mid(7);
		int32 Colon = INDEX_NONE;
		if (ToolFailure.FindChar(TEXT(':'), Colon) && Colon + 2 < ToolFailure.Len())
		{
			ToolFailure = ToolFailure.Mid(Colon + 2);
		}
		ToolFailure = ToolFailure.Left(400);
		UE_LOG(LogTheatreMocap, Warning, TEXT("Mocap tool failed at %s: %s"), TheatreMocapJob::StageName(Progress.Stage), *ToolFailure);
		if (ToolProcess.IsValid() && FPlatformProcess::IsProcRunning(ToolProcess))
		{
			FPlatformProcess::TerminateProc(ToolProcess, /*KillTree*/ true);
		}
		Finish(ETheatreMocapJobState::Failed, ToolFailure);
		return;
	}

	// "[clip] trimmed 0.0-5.0 s (120 frames)"
	{
		static const FRegexPattern TrimPattern(TEXT("trimmed .* \\((\\d+) frames\\)"));
		FRegexMatcher Matcher(TrimPattern, Line);
		if (Matcher.FindNext())
		{
			FramesTotal = FCString::Atoi(*Matcher.GetCaptureGroup(1));
			Progress.Detail = FString::Printf(TEXT("Trimmed the video: %d frames"), FramesTotal);
			return;
		}
	}

	if (Line.Contains(TEXT("tracking people")))
	{
		bTrackingUsed = true;
		SetStage(ETheatreMocapStage::TrackBody);
		Progress.Detail = TEXT("Finding the performers on the tracking server");
		return;
	}
	{
		static const FRegexPattern WaitPattern(TEXT("waiting on the server: (\\d+) job"));
		FRegexMatcher Matcher(WaitPattern, Line);
		if (Matcher.FindNext())
		{
			const int32 Ahead = FCString::Atoi(*Matcher.GetCaptureGroup(1));
			Progress.Detail = FString::Printf(TEXT("Waiting on the tracking server · %d job%s ahead"), Ahead, Ahead == 1 ? TEXT("") : TEXT("s"));
			return;
		}
	}
	if (Line.Contains(TEXT("running on the server")))
	{
		Progress.Detail = TEXT("Tracking the performers on the server");
		return;
	}
	if (Line.Contains(TEXT("tracking the 2 performers again")) || Line.Contains(TEXT("identity check")))
	{
		Progress.Detail = TEXT("Following each performer through the video");
		return;
	}
	if (Line.Contains(TEXT("painted out")))
	{
		Progress.Detail = TEXT("Painting the others out of each performer's video");
		return;
	}
	if (Line.StartsWith(TEXT("starting Unreal")))
	{
		Progress.Detail = TEXT("Starting the solver's Unreal");
		return;
	}
	if (Line.StartsWith(TEXT("editor ready")))
	{
		Progress.Detail = TEXT("Solver ready");
		return;
	}

	// "[clip_p2] solve" / "[clip] solve": a performer's body solve begins. "[clip] solve running 1:05" is elapsed only.
	if (Line.EndsWith(TEXT("] solve")))
	{
		++PerformersStarted;   // the performer index itself comes from the solver's frames (PollSolverLog)
		SetStage(ETheatreMocapStage::SolveBody);
		return;
	}
	if (Line.EndsWith(TEXT("] export")) || Line.EndsWith(TEXT("] manny")))
	{
		SolverPass = SolverPasses;
		SolverFrame = FramesTotal > 0 ? FramesTotal - 1 : SolverFrame;
		Progress.Detail = Spec.People > 1
			? FString::Printf(TEXT("p%d solved, exporting"), FMath::Max(PerformersStarted, 1))
			: FString(TEXT("Solved, exporting"));
		return;
	}
}

void FTheatreMocapJob::PollSolverLog()
{
	TArray<FString> Lines;
	ReadNewLines(SolverLogPath, SolverLogOffset, SolverLogPartial, Lines);

	static const FRegexPattern FramePattern(TEXT("Processed Frame (\\d+) \\(Frame range \\d+, Stage (\\d+)\\)"));
	for (const FString& Line : Lines)
	{
		if (!Line.Contains(TEXT("Processed Frame")))
		{
			continue;
		}
		FRegexMatcher Matcher(FramePattern, Line);
		if (!Matcher.FindNext())
		{
			continue;
		}
		const int32 Frame = FCString::Atoi(*Matcher.GetCaptureGroup(1));
		const int32 Pass = FMath::Clamp(FCString::Atoi(*Matcher.GetCaptureGroup(2)), 1, SolverPasses);
		const double Now = FPlatformTime::Seconds();
		LastActivitySeconds = Now;

		if (SolverPerformer == 0)
		{
			// The first frame of the first performer: Solve body has started whatever the tool's log says.
			SolverPerformer = 1;
			SolverPass = Pass;
			SolverFrame = -1;
			SetStage(ETheatreMocapStage::SolveBody);
		}
		else if (Pass < SolverPass)
		{
			// Pass 1 again after pass 4-5 = the next performer (performers are solved one after the other in the one
			// solver editor). Anything else going backwards is a straggler from the pass before.
			if (SolverPass >= SolverPasses - 1 && Pass == 1 && SolverPerformer < FMath::Max(Spec.People, 1))
			{
				++SolverPerformer;
				SolverPass = 1;
				SolverFrame = -1;
				PassCompleteSeconds = 0.0;
			}
			else
			{
				continue;
			}
		}
		if (Pass > SolverPass && FramesTotal <= 0 && MaxFrameSeen >= 0)
		{
			FramesTotal = MaxFrameSeen + 1;   // pass 1 reported every frame: that is the clip's length
		}
		if (Pass > SolverPass)
		{
			SolverFrame = -1;
			PassCompleteSeconds = 0.0;
		}
		SolverPass = Pass;
		SolverFrame = FMath::Max(SolverFrame, Frame);
		MaxFrameSeen = FMath::Max(MaxFrameSeen, Frame);
		if (FramesTotal > 0 && SolverFrame + 1 >= FramesTotal && PassCompleteSeconds <= 0.0)
		{
			PassCompleteSeconds = Now;   // the next pass computes before it reports (pass 3: ~40 s, then a burst)
		}
	}

	if (SolverPerformer > 0)
	{
		const FString Who = Spec.People > 1 ? FString::Printf(TEXT("p%d · "), SolverPerformer) : FString();
		const bool bBetweenPasses = PassCompleteSeconds > 0.0 && SolverPass < SolverPasses;
		if (bBetweenPasses)
		{
			Progress.Detail = FString::Printf(TEXT("%spass %d of %d · computing"), *Who, SolverPass + 1, SolverPasses);
		}
		else
		{
			Progress.Detail = FramesTotal > 0
				? FString::Printf(TEXT("%spass %d of %d · frame %d of %d"), *Who, SolverPass, SolverPasses, FMath::Max(SolverFrame + 1, 0), FramesTotal)
				: FString::Printf(TEXT("%spass %d of %d · frame %d"), *Who, SolverPass, SolverPasses, FMath::Max(SolverFrame + 1, 0));
		}
	}
}

void FTheatreMocapJob::SetStage(ETheatreMocapStage NewStage)
{
	if (NewStage == Progress.Stage)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	Progress.StageSeconds[static_cast<int32>(Progress.Stage)] = Now - StageStartSeconds;
	StageStartSeconds = Now;
	Progress.Stage = NewStage;
	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job: %s (%.0f s in)"), TheatreMocapJob::StageName(NewStage), Now - StartSeconds);
}

void FTheatreMocapJob::GetStageWeights(int32 People, float OutWeights[4])
{
	// From the measured runs (2026-11-04): one person = Unreal start ~15-20 s + solve ~5 min; two people = tracking
	// ~2-3 min + two solves ~4 min each.
	const bool bTwo = People > 1;
	OutWeights[0] = bTwo ? 5.f : 10.f;   // Prepare
	OutWeights[1] = bTwo ? 20.f : 0.f;   // Track body
	OutWeights[2] = bTwo ? 70.f : 85.f;  // Solve body
	OutWeights[3] = 5.f;                 // Write take
}

bool FTheatreMocapJob::RetryWriteTake()
{
	if (Result.State != ETheatreMocapJobState::Failed || Result.Stage != ETheatreMocapStage::WriteTake)
	{
		return false;
	}
	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job: retrying Write take from the kept solve."));
	Result.State = ETheatreMocapJobState::Running;
	Result.Error.Reset();
	Progress.Stage = ETheatreMocapStage::WriteTake;
	StageStartSeconds = FPlatformTime::Seconds();
	WriteTake();
	return true;
}

void FTheatreMocapJob::UpdatePercent()
{
	// Inside Solve body the fraction is real: every frame of each of the 5 passes, performers one after the other.
	float Weights[4];
	GetStageWeights(Spec.People, Weights);
	const float WPrepare = Weights[0];
	const float WTrack = Weights[1];
	const float WSolve = Weights[2];

	float Percent = 0.f;
	switch (Progress.Stage)
	{
	case ETheatreMocapStage::Prepare:
		Percent = 0.f;
		break;
	case ETheatreMocapStage::TrackBody:
		Percent = WPrepare;
		break;
	case ETheatreMocapStage::SolveBody:
	{
		// Each pass weighted by its measured time (Walk 150 frames, 2026-11-05: 59 / 52 / 46 / 99 / 5 s), so the bar
		// moves at a steady pace instead of racing through pass 5 and crawling through pass 4. Inside a pass: frames.
		// Between passes (the next one computes before it reports - pass 3 for ~40 s) it advances with time, capped at
		// 90% of that pass, until its frames arrive.
		static const double PassSeconds[SolverPasses] = { 59.0, 52.0, 46.0, 99.0, 5.0 };
		double TotalSeconds = 0.0;
		for (const double S : PassSeconds) { TotalSeconds += S; }

		const int32 Performers = FMath::Max(Spec.People, 1);
		const int32 Performer = FMath::Clamp(SolverPerformer, 1, Performers) - 1;
		double Within = 0.0;   // 0..1 of this performer's solve
		if (SolverPerformer > 0)
		{
			for (int32 P = 0; P < SolverPass - 1; ++P) { Within += PassSeconds[P] / TotalSeconds; }
			const double FrameFrac = FramesTotal > 0 ? FMath::Clamp((SolverFrame + 1) / (double)FramesTotal, 0.0, 1.0) : 0.0;
			Within += PassSeconds[SolverPass - 1] / TotalSeconds * FrameFrac;
			if (PassCompleteSeconds > 0.0 && SolverPass < SolverPasses)
			{
				const double Scale = FramesTotal > 0 ? FramesTotal / 150.0 : 1.0;
				const double Expected = FMath::Max(PassSeconds[SolverPass] * Scale, 1.0);
				const double Gap = FMath::Min(0.9, (FPlatformTime::Seconds() - PassCompleteSeconds) / Expected);
				Within += PassSeconds[SolverPass] / TotalSeconds * Gap;
			}
		}
		const double Fraction = (Performer + FMath::Clamp(Within, 0.0, 1.0)) / Performers;
		Percent = WPrepare + WTrack + WSolve * FMath::Clamp((float)Fraction, 0.f, 1.f);
		break;
	}
	case ETheatreMocapStage::WriteTake:
		Percent = WPrepare + WTrack + WSolve;
		break;
	}
	Progress.Percent = FMath::Max(Progress.Percent, FMath::Min(Percent, 99.f));   // never goes back; 100 = written
}

void FTheatreMocapJob::OnToolExited()
{
	int32 ExitCode = -1;
	FPlatformProcess::GetProcReturnCode(ToolProcess, &ExitCode);
	FPlatformProcess::CloseProc(ToolProcess);
	ToolProcess = FProcHandle();
	if (!IsRunning())
	{
		return;
	}
	if (ExitCode != 0)
	{
		if (ToolFailure.IsEmpty())
		{
			ToolFailure = TheatreMocapJob::ReadWrapperError(GetToolLogPath());
		}
		Finish(ETheatreMocapJobState::Failed, ToolFailure.IsEmpty()
			? FString::Printf(TEXT("the solver stopped (exit code %d); see the log"), ExitCode)
			: ToolFailure);
		return;
	}
	SetStage(ETheatreMocapStage::WriteTake);
	Progress.Detail = Spec.People > 1 ? TEXT("Writing p1, p2 USD") : TEXT("Writing the take USD");
	UpdatePercent();
	WriteTake();
}

void FTheatreMocapJob::WriteTake()
{
	// The package: <out>/<clip>/usd/<clip>/<clip>.usda (the clip name is the tool's, e.g. the video stem plus the
	// trimmed range), so it is found rather than predicted.
	FString PackageUsda;
	FString SolverReport;
	TArray<FString> ClipDirs;
	IFileManager::Get().FindFiles(ClipDirs, *FPaths::Combine(OutDir, TEXT("*")), /*Files*/ false, /*Directories*/ true);
	for (const FString& Clip : ClipDirs)
	{
		const FString Candidate = FPaths::Combine(OutDir, Clip, TEXT("usd"), Clip, Clip + TEXT(".usda"));
		if (FPaths::FileExists(Candidate))
		{
			PackageUsda = Candidate;
			const FString Report = FPaths::Combine(OutDir, Clip, TEXT("report.json"));
			SolverReport = FPaths::FileExists(Report) ? Report : FString();
			break;
		}
	}
	if (PackageUsda.IsEmpty())
	{
		Finish(ETheatreMocapJobState::Failed, TEXT("the solver finished but wrote no USD package"));
		return;
	}

	const FString ResultPath = FPaths::Combine(JobDir, TEXT("take_result.json"));
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("layout_layer_path"), Spec.LayoutLayerPath);
	Kwargs->SetStringField(TEXT("package_usda"), PackageUsda);
	Kwargs->SetStringField(TEXT("source_video"), Spec.VideoPath);
	Kwargs->SetNumberField(TEXT("in_seconds"), Spec.InSeconds);
	Kwargs->SetNumberField(TEXT("out_seconds"), Spec.OutSeconds);
	Kwargs->SetNumberField(TEXT("start_frame"), Spec.ShotStartFrame);
	Kwargs->SetNumberField(TEXT("fps"), Spec.ShotFps);
	Kwargs->SetStringField(TEXT("solver_report"), SolverReport);
	Kwargs->SetStringField(TEXT("job_dir"), JobDir);
	Kwargs->SetStringField(TEXT("result_json"), ResultPath);

	FString PythonResult;
	if (!UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("animlib.write_mocap_take"), Kwargs, PythonResult))
	{
		Finish(ETheatreMocapJobState::Failed, FString::Printf(TEXT("writing the take failed: %s"), *PythonResult.Left(400)));
		return;
	}
	const TSharedPtr<FJsonObject> Written = TheatreMocapJob::ReadJsonFile(ResultPath);
	if (!Written)
	{
		Finish(ETheatreMocapJobState::Failed, FString::Printf(TEXT("the take writer left no result at %s"), *ResultPath));
		return;
	}
	Result.TakeDir = Written->GetStringField(TEXT("take_dir"));
	Result.TakeName = Written->GetStringField(TEXT("take_name"));
	Result.FirstFrame = static_cast<int32>(Written->GetNumberField(TEXT("first_frame")));
	Result.LastFrame = static_cast<int32>(Written->GetNumberField(TEXT("last_frame")));
	if (const TSharedPtr<FJsonObject>* Files = nullptr; Written->TryGetObjectField(TEXT("files"), Files))
	{
		for (const auto& Pair : (*Files)->Values)
		{
			Result.Files.Add(FString(Pair.Key), Pair.Value->AsString());
		}
	}
	Finish(ETheatreMocapJobState::Succeeded);
}

void FTheatreMocapJob::Finish(ETheatreMocapJobState InState, const FString& InError)
{
	if (!IsRunning())
	{
		return;
	}
	const TSharedRef<FTheatreMocapJob> Keep = AsShared();

	Progress.StageSeconds[static_cast<int32>(Progress.Stage)] = FPlatformTime::Seconds() - StageStartSeconds;
	Progress.ElapsedSeconds = FPlatformTime::Seconds() - StartSeconds;
	if (InState == ETheatreMocapJobState::Succeeded)
	{
		Progress.Percent = 100.f;
	}
	Result.State = InState;
	Result.Stage = Progress.Stage;
	Result.Error = InError;
	WriteJobJson();

	// The solve is done: delete its data unless the user keeps it. The solver editor's log is copied next to run.log
	// first (support), then the wrapper's working project goes (the next solve re-seeds it, 16 MB). out\ stays for a
	// successful solve until Review closes (two-performer Review plays the tracking crops from it).
	if (!GetDefault<UTheatreMocapSettings>()->bKeepSolveData)
	{
		if (FPaths::FileExists(SolverLogPath))
		{
			IFileManager::Get().Copy(*FPaths::Combine(JobDir, TEXT("solver.log")), *SolverLogPath, /*Replace*/ true, /*EvenIfReadOnly*/ true, /*Attributes*/ false, nullptr, FILEREAD_AllowWrite, FILEWRITE_AllowRead);
		}
		TheatreMocap::RetireAndDeleteAsync(WorkProjectDir, TEXT("the solver's working project"));
		if (InState != ETheatreMocapJobState::Succeeded)
		{
			DeleteJobOutput(JobDir);
		}
	}

	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job %s at %s after %.0f s%s%s"), TheatreMocapJob::StateName(InState),
		TheatreMocapJob::StageName(Progress.Stage), Progress.ElapsedSeconds, InError.IsEmpty() ? TEXT("") : TEXT(": "), *InError);

	OnFinished.ExecuteIfBound(Result);
}

void FTheatreMocapJob::WriteJobJson() const
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetStringField(TEXT("state"), TheatreMocapJob::StateName(Result.State));
	Root->SetStringField(TEXT("stage"), TheatreMocapJob::StageName(Progress.Stage));
	Root->SetStringField(TEXT("error"), Result.Error);
	Root->SetNumberField(TEXT("tool_pid"), ToolPid);
	Root->SetStringField(TEXT("updated_utc"), FDateTime::UtcNow().ToIso8601());
	Root->SetStringField(TEXT("video"), Spec.VideoPath);
	Root->SetNumberField(TEXT("in_seconds"), Spec.InSeconds);
	Root->SetNumberField(TEXT("out_seconds"), Spec.OutSeconds);
	Root->SetNumberField(TEXT("people"), Spec.People);
	Root->SetStringField(TEXT("shot"), Spec.ShotName.ToString());
	Root->SetStringField(TEXT("layout_layer_path"), Spec.LayoutLayerPath);
	Root->SetNumberField(TEXT("shot_start_frame"), Spec.ShotStartFrame);
	Root->SetNumberField(TEXT("shot_fps"), Spec.ShotFps);
	Root->SetStringField(TEXT("take_dir"), Result.TakeDir);
	Root->SetStringField(TEXT("take_name"), Result.TakeName);

	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Root, Writer);
	FFileHelper::SaveStringToFile(Text, *FPaths::Combine(JobDir, TEXT("job.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
