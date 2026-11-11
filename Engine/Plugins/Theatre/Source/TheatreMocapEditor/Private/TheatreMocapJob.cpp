// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapJob.h"

#include "TheatreMocapSettings.h"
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

FString FTheatreMocapJob::GetTheatreLocalDir()
{
	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("Theatre"));
}

FString FTheatreMocapJob::GetToolLogPath() const
{
	return FPaths::Combine(OutDir, TEXT("run.log"));
}

bool FTheatreMocapJob::EnsureSolverProject(FString& OutProject, FString& OutError)
{
	// The solver writes Content / Saved / Intermediate (several GB of caches) into its project, so it never runs where
	// it is kept: the project (uproject + Config + Binaries receipt) is copied to %LOCALAPPDATA% on first use. The tool
	// edits the copy's .uproject (it adds MovieRenderPipeline), so an existing copy is never overwritten. The path
	// must stay short (MAX_PATH: a deep scratchpad path broke the solve on 2026-11-03). Where the project is kept is a
	// setting (outside the engine, like the tool; user decision 2026-11-11).
	const FString SourceProject = FPaths::ConvertRelativePathToFull(GetDefault<UTheatreMocapSettings>()->SolverProject.FilePath);
	const FString SourceDir = FPaths::GetPath(SourceProject);
	const FString DestDir = FPaths::Combine(GetTheatreLocalDir(), TEXT("MocapSolver"));
	OutProject = FPaths::Combine(DestDir, TEXT("MocapSolver.uproject"));

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	// Binaries/Win64/UnrealEditor.target is the build receipt that tells the solver's editor which engine plugins were
	// built; without it Unreal reads the engine's receipt, tries an unbuilt default plugin (TextureGraph) and quits at
	// startup (2026-11-05, exit code 3). Copied even into an existing copy that lacks it.
	auto CopyBinaries = [&]() -> bool
	{
		const FString DestBinaries = FPaths::Combine(DestDir, TEXT("Binaries"));
		const FString SourceBinaries = FPaths::Combine(SourceDir, TEXT("Binaries"));
		if (PlatformFile.DirectoryExists(*DestBinaries) || !PlatformFile.DirectoryExists(*SourceBinaries))
		{
			return true;
		}
		return PlatformFile.CopyDirectoryTree(*DestBinaries, *SourceBinaries, /*bOverwriteAllExisting*/ false);
	};
	if (PlatformFile.FileExists(*OutProject))
	{
		if (!CopyBinaries())
		{
			OutError = FString::Printf(TEXT("could not copy the solver project's Binaries to %s"), *DestDir);
			return false;
		}
		return true;
	}
	if (!PlatformFile.FileExists(*SourceProject))
	{
		OutError = FString::Printf(TEXT("the MocapSolver project was not found at '%s'. Set it in Editor Preferences > Plugins > Theatre Mocap."), *SourceProject);
		return false;
	}
	if (!PlatformFile.CreateDirectoryTree(*DestDir)
		|| !PlatformFile.CopyFile(*OutProject, *SourceProject)
		|| !PlatformFile.CopyDirectoryTree(*FPaths::Combine(DestDir, TEXT("Config")), *FPaths::Combine(SourceDir, TEXT("Config")), /*bOverwriteAllExisting*/ false)
		|| !CopyBinaries())
	{
		OutError = FString::Printf(TEXT("could not copy the solver project to %s"), *DestDir);
		return false;
	}
	UE_LOG(LogTheatreMocap, Display, TEXT("Copied the solver project %s -> %s"), *SourceDir, *DestDir);
	return true;
}

bool FTheatreMocapJob::Start(FString& OutError)
{
	const UTheatreMocapSettings* Settings = GetDefault<UTheatreMocapSettings>();
	const FString ToolExe = FPaths::ConvertRelativePathToFull(Settings->ToolExe.FilePath);
	if (ToolExe.IsEmpty() || !FPaths::FileExists(ToolExe))
	{
		OutError = FString::Printf(TEXT("mocap-to-metahuman.exe was not found at '%s'. Set it in Editor Preferences > Plugins > Theatre Mocap."), *ToolExe);
		return false;
	}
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
	if (!EnsureSolverProject(SolverProject, OutError))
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
	SolverLogPath = FPaths::Combine(FPaths::GetPath(SolverProject), TEXT("Saved/Logs/MocapSolver_mocap.log"));
	SolverLogOffset = IFileManager::Get().FileSize(*SolverLogPath);
	SolverLogOffset = FMath::Max<int64>(SolverLogOffset, 0);

	// Theatre's own engine: the root that holds Engine/ (the tool takes the install root, not Engine/).
	FString EngineRoot = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
	EngineRoot.RemoveFromEnd(TEXT("/"));

	// Body only (--no-face), USD only (--no-fbx; the take is saved inside the shot as USD, user rule 2026-11-03), no
	// per-take Unreal project (--take-project off). Never --extra-projects: one solve at a time (decision 2026-11-04).
	FString Args = FString::Printf(TEXT("%s --out %s --engine %s --project %s --no-fbx --take-project off --no-face --people %d"),
		*TheatreMocapJob::Quote(Spec.VideoPath), *TheatreMocapJob::Quote(OutDir), *TheatreMocapJob::Quote(EngineRoot),
		*TheatreMocapJob::Quote(SolverProject), Spec.People);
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

	UE_LOG(LogTheatreMocap, Display, TEXT("Mocap job %s: \"%s\" %s"), *JobName, *ToolExe, *Args);

	// The tool writes no log file of its own: its progress lines go to the console. They are redirected into run.log in
	// the job folder through cmd.exe (a file, not a pipe, so the log keeps growing if Theatre goes away), with Python
	// unbuffered so each line lands as it is printed. Detached: the solve runs in its own process.
	FPlatformMisc::SetEnvironmentVar(TEXT("PYTHONUNBUFFERED"), TEXT("1"));
	const FString CmdLine = FString::Printf(TEXT("/S /C \"%s %s > %s 2>&1\""),
		*TheatreMocapJob::Quote(ToolExe), *Args, *TheatreMocapJob::Quote(GetToolLogPath()));
	ToolProcess = FPlatformProcess::CreateProc(TEXT("cmd.exe"), *CmdLine, /*bLaunchDetached*/ true, /*bLaunchHidden*/ true,
		/*bLaunchReallyHidden*/ true, &ToolPid, /*PriorityModifier*/ 0, /*OptionalWorkingDirectory*/ *OutDir, /*PipeWriteChild*/ nullptr);
	if (!ToolProcess.IsValid())
	{
		OutError = FString::Printf(TEXT("could not start '%s'"), *ToolExe);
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
