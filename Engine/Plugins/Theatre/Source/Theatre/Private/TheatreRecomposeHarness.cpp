// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreRecomposeHarness.h"

#include "TheatreRecomposeMetrics.h"
#include "TheatreStatics.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "ScopedTransaction.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

#define LOCTEXT_NAMESPACE "TheatreRecomposeHarness"

namespace TheatreRecomposeHarness
{
	namespace Private
	{
		/** First AUsdStageActor in the editor world — same lookup EnterShotDesign itself does. */
		static AUsdStageActor* FindStageActor()
		{
			if (!GEditor)
			{
				return nullptr;
			}

			UWorld* World = GEditor->GetEditorWorldContext().World();
			if (!World)
			{
				return nullptr;
			}

			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				return *It;
			}
			return nullptr;
		}

		static FString ResolveStagePath(const FString& Explicit)
		{
			if (!Explicit.IsEmpty())
			{
				return Explicit;
			}

			if (const AUsdStageActor* Actor = FindStageActor())
			{
				return Actor->GetUsdStage().GetRootLayer().GetRealPath();
			}
			return FString();
		}

		/** Loud, once per command, so nobody captures a silent log and concludes "no cost". */
		static void WarnIfLoggingDisabled()
		{
			if (!TheatreRecompose::IsTimingLogEnabled())
			{
				UE_LOG(LogTheatreRecompose, Warning,
					TEXT("Theatre.Recompose.LogTimings is 0 — the run will execute but emit NO timings. ")
					TEXT("Enable it (and Theatre.Recompose.LogNotices 1) before capturing."));
			}
		}

		/** State for one Enter/Exit A/B run; one step per ticker fire. */
		struct FMeasureRun
		{
			FString StagePath;
			int32 Iterations = 1;
			int32 Step = 0;	   // even = Enter, odd = Exit
		};

		static bool GRunActive = false;
		static FTSTicker::FDelegateHandle GRunTickerHandle;
	}

	void CancelActiveRun()
	{
		if (Private::GRunTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Private::GRunTickerHandle);
			Private::GRunTickerHandle.Reset();
		}
		Private::GRunActive = false;
	}

	void RunMeasureRecompose(const TArray<FString>& Args)
	{
		using namespace Private;

		if (GRunActive)
		{
			UE_LOG(LogTheatreRecompose, Warning, TEXT("Theatre.MeasureRecompose: a run is already in progress."));
			return;
		}

		const TSharedRef<FMeasureRun> Run = MakeShared<FMeasureRun>();
		Run->StagePath = ResolveStagePath(Args.IsValidIndex(0) ? Args[0] : FString());
		Run->Iterations = Args.IsValidIndex(1) ? FMath::Max(1, FCString::Atoi(*Args[1])) : 1;

		// Seconds between steps. Default 1s so work that lands on later ticks (async DDC/Nanite
		// completion, texture streaming) settles before the next measured operation starts and
		// contaminates it.
		const float SettleSeconds = Args.IsValidIndex(2) ? FMath::Max(0.0f, FCString::Atof(*Args[2])) : 1.0f;

		if (Run->StagePath.IsEmpty())
		{
			UE_LOG(LogTheatreRecompose, Error,
				TEXT("Theatre.MeasureRecompose: no stage path given and no AUsdStageActor found in the editor world. ")
				TEXT("Usage: Theatre.MeasureRecompose [StagePath] [Iterations] [SettleSeconds]"));
			return;
		}

		WarnIfLoggingDisabled();

		UE_LOG(LogTheatreRecompose, Log,
			TEXT("=== MeasureRecompose RUN BEGIN iterations=%d settle=%.2fs t=%.6f stage=\"%s\" ==="),
			Run->Iterations, SettleSeconds, FPlatformTime::Seconds(), *Run->StagePath);
		TRACE_BOOKMARK(TEXT("Theatre.MeasureRecompose.RunBegin"));

		GRunActive = true;

		GRunTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda(
				[Run, SettleSeconds](float /*DeltaTime*/) -> bool
				{
					const int32 TotalSteps = Run->Iterations * 2;
					if (Run->Step >= TotalSteps)
					{
						UE_LOG(LogTheatreRecompose, Log, TEXT("=== MeasureRecompose RUN END t=%.6f ==="),
							FPlatformTime::Seconds());
						TRACE_BOOKMARK(TEXT("Theatre.MeasureRecompose.RunEnd"));
						Private::GRunActive = false;
						Private::GRunTickerHandle.Reset();	// self-unregistering; drop the stale handle
						return false;	// unregister
					}

					const int32 Iteration = Run->Step / 2;
					const bool bEnter = (Run->Step % 2) == 0;
					++Run->Step;

					UE_LOG(LogTheatreRecompose, Log, TEXT("--- MeasureRecompose iteration=%d/%d step=%s ---"),
						Iteration + 1, Run->Iterations, bEnter ? TEXT("Enter") : TEXT("Exit"));

					// The two-number timing comes from inside these functions
					// (FTheatreScopedRecomposeTimer in TheatreStatics.cpp) — the harness only marks
					// the log. Deliberately no timer here: a second nested timer would double-count.
					if (bEnter)
					{
						UTheatreStatics::EnterShotDesign(Run->StagePath);
					}
					else
					{
						UTheatreStatics::ExitShotDesign(Run->StagePath);
					}

					return true;	// keep ticking; SettleSeconds spaces the next step
				}),
			SettleSeconds);
	}

	void RunInstrumentedDispatch(const TArray<FString>& Args)
	{
		using namespace Private;

		bool bUseTransaction = true;
		TArray<FString> Rest;
		Rest.Reserve(Args.Num());
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("-notransaction"), ESearchCase::IgnoreCase))
			{
				bUseTransaction = false;
			}
			else
			{
				Rest.Add(Arg);
			}
		}

		if (Rest.IsEmpty())
		{
			UE_LOG(LogTheatreRecompose, Error,
				TEXT("Usage: Theatre.MeasureRecompose.Dispatch [-notransaction] <cmd> <arg|key=value>..."));
			return;
		}

		const FString Cmd = Rest[0];

		TArray<FPythonArg> PosArgs;
		TMap<FString, FPythonArg> KeyArgs;
		for (int32 i = 1; i < Rest.Num(); ++i)
		{
			FString Key;
			FString Value;
			if (Rest[i].Split(TEXT("="), &Key, &Value))
			{
				KeyArgs.Add(Key, FPythonArg::From(Value));
			}
			else
			{
				PosArgs.Add(FPythonArg::From(Rest[i]));
			}
		}

		WarnIfLoggingDisabled();

		AUsdStageActor* Stage = FindStageActor();
		if (!Stage)
		{
			UE_LOG(LogTheatreRecompose, Error, TEXT("Theatre.MeasureRecompose.Dispatch: no AUsdStageActor in the editor world."));
			return;
		}

		const FString Label = FString::Printf(TEXT("Dispatch:%s%s"), *Cmd, bUseTransaction ? TEXT("") : TEXT("[no-transaction]"));

		// Same scaffold as EnterShotDesign: timer declared OUTSIDE the transaction's block so it
		// closes strictly after the transaction destructor, which is where the notice drain runs.
		FTheatreScopedRecomposeTimer Timer(*Label, Cmd);
		{
			TOptional<FScopedTransaction> Transaction;
			if (bUseTransaction)
			{
				Transaction.Emplace(NSLOCTEXT("Theatre", "TheatreMeasureDispatch", "Theatre Measure Dispatch"));
				Stage->Modify();
			}

			const FString Result = UTheatreStatics::TheatreExecutePythonCmd(Cmd, PosArgs, KeyArgs);
			Timer.MarkAuthoringDone();

			UE_LOG(LogTheatreRecompose, Log, TEXT("Dispatch %s returned: %s"), *Cmd, *Result);
		}	// transaction (if any) destructs here -> HandleAccumulatedNotices
	}

	void RunSetTransform(const TArray<FString>& Args)
	{
		using namespace Private;

		bool bUseTransaction = true;
		TArray<FString> Rest;
		Rest.Reserve(Args.Num());
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("-notransaction"), ESearchCase::IgnoreCase))
			{
				bUseTransaction = false;
			}
			else
			{
				Rest.Add(Arg);
			}
		}

		if (Rest.Num() < 4)
		{
			UE_LOG(LogTheatreRecompose, Error,
				TEXT("Usage: Theatre.MeasureRecompose.SetTransform [-notransaction] <PrimPath> <X> <Y> <Z> [StagePath]"));
			return;
		}

		const FString PrimPath = Rest[0];
		const FString StagePath = ResolveStagePath(Rest.IsValidIndex(4) ? Rest[4] : FString());
		if (StagePath.IsEmpty())
		{
			UE_LOG(LogTheatreRecompose, Error, TEXT("Theatre.MeasureRecompose.SetTransform: could not resolve a stage path."));
			return;
		}

		AUsdStageActor* Stage = FindStageActor();
		if (!Stage)
		{
			UE_LOG(LogTheatreRecompose, Error, TEXT("Theatre.MeasureRecompose.SetTransform: no AUsdStageActor in the editor world."));
			return;
		}

		// set_prim_transform declares `translate: list | None` and indexes it, so send a plain
		// JSON array of three doubles. FPythonArg::From(FVector) would instead emit the
		// __type__=="vec3" form, which the dispatcher decodes to a Gf.Vec3f.
		const TArray<double> Translate{
			FCString::Atod(*Rest[1]), FCString::Atod(*Rest[2]), FCString::Atod(*Rest[3])};

		TArray<FPythonArg> PosArgs;
		PosArgs.Add(FPythonArg::From(StagePath));
		PosArgs.Add(FPythonArg::From(PrimPath));

		TMap<FString, FPythonArg> KeyArgs;
		KeyArgs.Add(TEXT("translate"), FPythonArg::From(Translate));

		WarnIfLoggingDisabled();

		const FString Label = FString::Printf(TEXT("SetPrimTransform%s"), bUseTransaction ? TEXT("") : TEXT("[no-transaction]"));

		FTheatreScopedRecomposeTimer Timer(*Label, PrimPath);
		{
			TOptional<FScopedTransaction> Transaction;
			if (bUseTransaction)
			{
				Transaction.Emplace(NSLOCTEXT("Theatre", "TheatreMeasureSetTransform", "Theatre Measure Set Transform"));
				Stage->Modify();
			}

			const FString Result = UTheatreStatics::TheatreExecutePythonCmd(TEXT("set_prim_transform"), PosArgs, KeyArgs);
			Timer.MarkAuthoringDone();

			UE_LOG(LogTheatreRecompose, Log, TEXT("set_prim_transform returned: %s"), *Result);
		}	// transaction (if any) destructs here -> HandleAccumulatedNotices
	}
}

#undef LOCTEXT_NAMESPACE
