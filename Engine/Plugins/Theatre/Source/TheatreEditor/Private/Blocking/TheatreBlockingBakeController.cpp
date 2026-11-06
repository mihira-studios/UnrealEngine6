// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingBakeController.h"

#include "TheatreBlockingTieService.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteClearanceService.h"
#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Editor.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreToast.h"

#define LOCTEXT_NAMESPACE "TheatreBlockingBakeController"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBlockingBake, Log, All);

// The bar's controller while choreoGRAPH's dock exists (one at a time), for the console twins of its Play / Record buttons
// (main agent 2026-10-25: unattended batch test runs).
static FTheatreBlockingBakeController* GActiveBakeController = nullptr;

static FAutoConsoleCommand GTheatreBlockingPlayCmd(
	TEXT("Theatre.Blocking.Play"),
	TEXT("Press choreoGRAPH's bar Play (simulate every dirty take, then play). Needs choreoGRAPH open."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (!GActiveBakeController)
		{
			UE_LOG(LogTheatreBlockingBake, Warning, TEXT("Theatre.Blocking.Play: open choreoGRAPH first."));
			return;
		}
		GActiveBakeController->HandlePlayClicked();
	}));

static FAutoConsoleCommand GTheatreBlockingRecordCmd(
	TEXT("Theatre.Blocking.Record"),
	TEXT("Press choreoGRAPH's bar Record (write every dirty take, reusing Play's results). Needs choreoGRAPH open."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (!GActiveBakeController)
		{
			UE_LOG(LogTheatreBlockingBake, Warning, TEXT("Theatre.Blocking.Record: open choreoGRAPH first."));
			return;
		}
		GActiveBakeController->HandleRecordClicked();
	}));

FTheatreBlockingBakeController::FTheatreBlockingBakeController()
{
	GActiveBakeController = this;
	if (UTheatreGenAnimBaker* Baker = GetBaker())
	{
		BoundBaker = Baker;
		BatchFinishedHandle = Baker->OnRouteBatchFinished.AddRaw(this, &FTheatreBlockingBakeController::HandleBatchFinished);
	}
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		ExitingHandle = Mode->OnExiting.AddRaw(this, &FTheatreBlockingBakeController::HandleExiting);
		StateChangedHandle = Mode->OnStateChanged.AddRaw(this, &FTheatreBlockingBakeController::PushCastToClearance);
		Mode->OnRecordRequested.BindRaw(this, &FTheatreBlockingBakeController::HandleRecordClicked);
	}
	PushCastToClearance();
}

FTheatreBlockingBakeController::~FTheatreBlockingBakeController()
{
	if (GActiveBakeController == this)
	{
		GActiveBakeController = nullptr;
	}
	if (DeferredButtonHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DeferredButtonHandle);
		DeferredButtonHandle.Reset();
	}
	UTheatreGenAnimBaker* Baker = BoundBaker.Get();
	if (Baker)
	{
		Baker->OnRouteBatchFinished.Remove(BatchFinishedHandle);
		// Normally already done by HandleExiting (the dock goes with the mode); a bar torn down any other way must not leave its batch
		// running with nobody to play / report it.
		if (bOurBatch && Baker->IsRouteBatchOpen())
		{
			Baker->CancelRouteBatch();
		}
	}
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		Mode->OnExiting.Remove(ExitingHandle);
		Mode->OnStateChanged.Remove(StateChangedHandle);
		if (Mode->OnRecordRequested.IsBoundToObject(this))
		{
			Mode->OnRecordRequested.Unbind();
		}
	}
	PopEscape();
}

void FTheatreBlockingBakeController::PushCastToClearance() const
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		Clearance->SetCast(Mode ? Mode->GetCast() : TArray<FString>());
	}
}

UTheatreGenAnimBaker* FTheatreBlockingBakeController::GetBaker()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
}

UTheatreShots* FTheatreBlockingBakeController::GetCurrentShot()
{
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return Timeline ? Timeline->GetCurrentShot() : nullptr;
}

void FTheatreBlockingBakeController::PlayTimeline()
{
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->Play();
	}
}

bool FTheatreBlockingBakeController::IsTransportLocked()
{
	const UTheatreGenAnimBaker* Baker = GetBaker();
	return Baker && Baker->IsBaking();
}

UTheatreRouteTake* FTheatreBlockingBakeController::FindChosenTake(UTheatreShots* Shot, const FString& PrimPath)
{
	UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	if (!Shot || !Service || PrimPath.IsEmpty())
	{
		return nullptr;
	}
	const FString TakePath = Service->GetChosenTakeForPrim(Shot, PrimPath);
	return TakePath.IsEmpty() ? nullptr : TheatreRoute::FindTakeByPath(Shot, TakePath);
}

FString FTheatreBlockingBakeController::NameOfTake(const FString& TakePath)
{
	UTheatreShots* Shot = GetCurrentShot();
	const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, TakePath) : nullptr;
	return Take ? FTheatreBlockingMode::GetPrimDisplayName(Take->GetRoutePrimPath()) : FPaths::GetBaseFilename(TakePath);
}

FString FTheatreBlockingBakeController::JoinSkips(const TArray<FSkip>& Skips)
{
	return FString::JoinBy(Skips, TEXT("; "), [](const FSkip& S) { return FString::Printf(TEXT("%s (%s)"), *S.Name, *S.Reason); });
}

void FTheatreBlockingBakeController::SetOutcome(const FString& TakePath, const FString& Text)
{
	UTheatreShots* Shot = GetCurrentShot();
	const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, TakePath) : nullptr;
	FOutcome& Outcome = Outcomes.FindOrAdd(TakePath);
	Outcome.Text = Text;
	Outcome.InputHash = Take ? Take->GetInputHash() : FString();
}

void FTheatreBlockingBakeController::GatherCast(bool bRecord, TArray<FString>& OutQueue, TArray<FString>& OutRechecks, TArray<FSkip>& OutSkips)
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	UTheatreShots* Shot = GetCurrentShot();
	if (!Mode || !Shot)
	{
		return;
	}
	const ETheatreRouteBatchMode BatchMode = bRecord ? ETheatreRouteBatchMode::Record : ETheatreRouteBatchMode::Play;
	// D2 (main-agent reading of the lead's "every dirty take"): ONE take per cast member - the take the tray shows for it.
	// Doc 94 S9 / 15.9 R11: the selected characters go first after the selected tab (one member is not a group).
	// Doc 94 S6 / 6.3 rule 1: leaders first. Each cast member's chosen take says which prims it waits for (UTheatreRouteTake::
	// GetDependsOnPrims, from get_shot_direction's depends_on); OrderCast keeps only those in the cast and breaks no tie it need not.
	const FTheatreBlockingShellState& ShellState = Mode->GetState();
	const TArray<FString> Group = ShellState.IsGroup() ? ShellState.SelectedGroup : TArray<FString>();
	TMap<FString, TArray<FString>> LeadersOf;
	for (const FString& Prim : Mode->GetCast())
	{
		if (const UTheatreRouteTake* Chosen = FindChosenTake(Shot, Prim); Chosen && Chosen->GetDependsOnPrims().Num() > 0)
		{
			LeadersOf.Add(Prim, Chosen->GetDependsOnPrims());
		}
	}
	const TArray<FString> Ordered = TheatreRouteButtons::OrderCast(Mode->GetCast(), ShellState.SelectedTab, LeadersOf, Group);
	TMap<FString, UTheatreRouteTake*> TakeOf;
	TSet<FString> Queued;
	TSet<FString> Fresh;
	for (const FString& Prim : Ordered)
	{
		UTheatreRouteTake* Take = FindChosenTake(Shot, Prim);
		if (!Take)
		{
			continue; // no Route take: nothing to play / record for this cast member (its row says so)
		}
		TakeOf.Add(Prim, Take);
		FString Reason;
		const TheatreRouteButtons::EAction Action = TheatreRouteButtons::Classify(TheatreRouteButtons::FactsOf(*Take), BatchMode, Reason);
		switch (Action)
		{
		case TheatreRouteButtons::EAction::Simulate:
		case TheatreRouteButtons::EAction::Write:
			Queued.Add(Prim);
			break;
		case TheatreRouteButtons::EAction::Skip:
			OutSkips.Add({ FTheatreBlockingMode::GetPrimDisplayName(Prim), Reason });
			SetOutcome(Take->GetTakePath(), FString::Printf(TEXT("Skipped: %s"), *Reason));
			break;
		case TheatreRouteButtons::EAction::PlayRecording:
		case TheatreRouteButtons::EAction::Nothing:
			// Doc 99 H5 (D7): FRESH prop / camera takes are pullable too - a holder pulls its held props in, a re-recorded character the
			// cameras aimed at it. The baker's kinematic branch re-checks them (TheatreRouteButtons::KinematicRecheck: they run only when
			// a leader of the batch produced new motion), so a FRESH prop is never re-recorded unasked. Characters: unchanged.
			if (TheatreRouteButtons::IsPullableForRecheck(Action, Take->GetBody()))
			{
				Fresh.Add(Prim);
			}
			break;
		}
	}
	// Doc 94 6.3 rule 2 (closure): a dirty leader pulls in its FRESH followers, transitively - not as dirty: the baker decides each after
	// its leaders ran (UpToDate, or simulated / written).
	const TArray<FString> Rechecks = TheatreRouteButtons::FollowersToRecheck(Ordered, Queued, Fresh, LeadersOf);
	for (const FString& Prim : Ordered)
	{
		const bool bRecheck = Rechecks.Contains(Prim);
		if (!Queued.Contains(Prim) && !bRecheck)
		{
			continue;
		}
		UTheatreRouteTake* Take = TakeOf.FindRef(Prim);
		OutQueue.Add(Take->GetTakePath());
		if (bRecheck)
		{
			OutRechecks.Add(Take->GetTakePath());
		}
		Outcomes.Remove(Take->GetTakePath());
		// Review fix 3: hold this choice while its preview is shown (the recorded take reads not active then).
		if (UTheatreRouteEditService* Service = UTheatreRouteEditService::Get())
		{
			Service->PinTakeForPreview(Prim, Take->GetTakePath());
		}
	}
}

bool FTheatreBlockingBakeController::StartBatch(const TArray<FString>& Queue, const TArray<FString>& Rechecks, bool bRecord)
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	FString Error;
	if (!Baker || !Baker->StartRouteBatch(Queue, bRecord ? ETheatreRouteBatchMode::Record : ETheatreRouteBatchMode::Play, Error, Rechecks))
	{
		UE_LOG(LogTheatreBlockingBake, Warning, TEXT("%s: the batch could not start: %s"), bRecord ? TEXT("Record") : TEXT("Play"), *Error);
		STheatreToast::Show(FText::Format(LOCTEXT("BatchRefused", "Could not start: {0}"), FText::FromString(Baker ? Error : FString(TEXT("no baker")))));
		return false;
	}
	bOurBatch = true;
	bOurBatchRecords = bRecord;
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		EscapeScopeId = Mode->PushEscapeScope([this]() { return CancelOurBatch(); });
	}
	UE_LOG(LogTheatreBlockingBake, Log, TEXT("%s: %d take(s) queued, %d skipped (%s) - Esc cancels."), bRecord ? TEXT("Record") : TEXT("Play"), Queue.Num(),
		PendingSkips.Num(), *JoinSkips(PendingSkips));
	if (Rechecks.Num() > 0)
	{
		// Doc 94 6.3 rule 2: the grep key for the closure.
		UE_LOG(LogTheatreBlockingBake, Log, TEXT("%s: re-checked after their leaders (not dirty): %s"), bRecord ? TEXT("Record") : TEXT("Play"),
			*FString::JoinBy(Rechecks, TEXT(", "), [](const FString& TakePath) { return NameOfTake(TakePath); }));
	}
	return true;
}

FReply FTheatreBlockingBakeController::HandlePlayClicked()
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (Baker && Baker->IsBaking())
	{
		// The transport is locked while anything bakes (IsTransportLocked); this is the belt to that brace.
		STheatreToast::Show(LOCTEXT("PlayWhileBaking", "A simulation is running - wait for it, or press Esc to cancel it."));
		return FReply::Handled();
	}
	if (ReplaceStaleContactsFirst(/*bRecord*/ false))
	{
		return FReply::Handled(); // pressed again once the re-place has landed
	}
	TArray<FString> Queue;
	TArray<FString> Rechecks;
	PendingSkips.Reset();
	GatherCast(/*bRecord*/ false, Queue, Rechecks, PendingSkips);
	if (Queue.Num() == 0 || !Baker)
	{
		// Nothing dirty: Play exactly as before (the Scene tab, an empty cast, all clean).
		if (PendingSkips.Num() > 0)
		{
			STheatreToast::Show(FText::Format(LOCTEXT("PlaySkippedOnly", "Not simulated: {0}. Playing what is recorded."), FText::FromString(JoinSkips(PendingSkips))), 8.0f);
		}
		PendingSkips.Reset();
		PlayTimeline();
		return FReply::Handled();
	}
	if (!StartBatch(Queue, Rechecks, /*bRecord*/ false))
	{
		PendingSkips.Reset();
		PlayTimeline(); // the recordings still play
	}
	return FReply::Handled();
}

void FTheatreBlockingBakeController::HandleRecordClicked()
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (Baker && Baker->IsBaking())
	{
		STheatreToast::Show(LOCTEXT("RecordWhileBaking", "A simulation or recording is running - wait for it, or press Esc to cancel it."));
		return;
	}
	// The bake owns the clock: a playing timeline would refuse every simulate-then-write take.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		if (Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			Timeline->Pause();
		}
	}
	if (ReplaceStaleContactsFirst(/*bRecord*/ true))
	{
		return; // pressed again once the re-place has landed
	}
	TArray<FString> Queue;
	TArray<FString> Rechecks;
	PendingSkips.Reset();
	GatherCast(/*bRecord*/ true, Queue, Rechecks, PendingSkips);
	if (Queue.Num() == 0 || !Baker)
	{
		UE_LOG(LogTemp, Display, TEXT("[blocking] Record: nothing to record (%d skipped%s)"), PendingSkips.Num(), Baker ? TEXT("") : TEXT(", no baker")); // unattended runs wait on this line
		STheatreToast::Show(PendingSkips.Num() > 0
			? FText::Format(LOCTEXT("RecordNothingSkipped", "Nothing recorded. Skipped: {0}."), FText::FromString(JoinSkips(PendingSkips)))
			: LOCTEXT("RecordNothing", "Nothing to record: every cast take is up to date."), 8.0f);
		PendingSkips.Reset();
		return;
	}
	if (!StartBatch(Queue, Rechecks, /*bRecord*/ true))
	{
		PendingSkips.Reset();
	}
}

bool FTheatreBlockingBakeController::ReplaceStaleContactsFirst(bool bRecord)
{
	if (bSkipContactCheck)
	{
		bSkipContactCheck = false;
		return false;
	}
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const FTheatreBlockingTieService* Ties = Mode ? Mode->GetTieService() : nullptr;
	UTheatreShots* Shot = GetCurrentShot();
	if (!Ties || !Shot || GUndo != nullptr || GIsTransacting)
	{
		return false;
	}
	// The attackers the ties already know (no extra read for anyone else), and only takes this button would run: a FRESH attacker's
	// recording already aimed at its victim's recording (MY call - re-placing it would make it dirty for nothing).
	const ETheatreRouteBatchMode BatchMode = bRecord ? ETheatreRouteBatchMode::Record : ETheatreRouteBatchMode::Play;
	TArray<FString> Attackers;
	for (const TheatreBlockingTies::FTieLink& Link : Ties->GetGraph().Links)
	{
		if (Link.Kind != TheatreBlockingTies::ETieKind::Takedown || Attackers.Contains(Link.FollowerTake))
		{
			continue;
		}
		const UTheatreRouteTake* Take = TheatreRoute::FindTakeByPath(Shot, Link.FollowerTake);
		FString Reason;
		const TheatreRouteButtons::EAction Action = Take ? TheatreRouteButtons::Classify(TheatreRouteButtons::FactsOf(*Take), BatchMode, Reason)
			: TheatreRouteButtons::EAction::Nothing;
		if (Action == TheatreRouteButtons::EAction::Simulate || Action == TheatreRouteButtons::EAction::Write)
		{
			Attackers.Add(Link.FollowerTake);
		}
	}
	if (Attackers.Num() == 0)
	{
		return false;
	}
	TArray<FString> Log;
	const int32 Fixed = FTheatreBlockingTieService::FixContactsNow(Attackers, /*bOnlyIfStale*/ true,
		bRecord ? TEXT("for the takedown (before Record)") : TEXT("for the takedown (before Play)"), Log);
	for (const FString& Line : Log)
	{
		UE_LOG(LogTheatreBlockingBake, Log, TEXT("%s: takedown contact check: %s"), bRecord ? TEXT("Record") : TEXT("Play"), *Line);
	}
	if (Fixed == 0)
	{
		return false;
	}
	STheatreToast::Show(FText::Format(LOCTEXT("ContactReplaced", "Re-placed {0} takedown mark(s) onto the victim's takedown first (one Ctrl+Z)."), FText::AsNumber(Fixed)));
	// Press the button again once the edit has landed (the projection then says what is dirty).
	if (DeferredButtonHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DeferredButtonHandle);
	}
	DeferredButtonHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, bRecord](float) -> bool
	{
		const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
		if (Edit && Edit->IsBusy())
		{
			return true; // still landing
		}
		DeferredButtonHandle.Reset();
		bSkipContactCheck = true;
		if (bRecord)
		{
			HandleRecordClicked();
		}
		else
		{
			HandlePlayClicked();
		}
		return false;
	}), 0.1f);
	return true;
}

bool FTheatreBlockingBakeController::CancelOurBatch()
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!bOurBatch || !Baker || !Baker->IsRouteBatchOpen() || Baker->GetRouteBatchStatus().bCancelled)
	{
		return false;
	}
	Baker->CancelRouteBatch();
	return true;
}

void FTheatreBlockingBakeController::PopEscape()
{
	if (EscapeScopeId != 0)
	{
		if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			Mode->PopEscapeScope(EscapeScopeId);
		}
		EscapeScopeId = 0;
	}
}

void FTheatreBlockingBakeController::HandleBatchFinished(const FTheatreRouteBatchStatus& Finished)
{
	if (!bOurBatch)
	{
		return;
	}
	bOurBatch = false;
	PopEscape();
	const bool bRecord = Finished.Mode == ETheatreRouteBatchMode::Record;

	TArray<FString> Done, UpToDate, NotActivated, Skipped, Failed, Cancelled;
	bool bAnyPlayable = false;
	for (const FTheatreRouteBatchItem& Item : Finished.Items)
	{
		const FString Name = NameOfTake(Item.TakePath);
		switch (Item.State)
		{
		case ETheatreRouteBatchItemState::UpToDate:
			// Doc 94 6.3 rule 2: re-checked after its leader - its recording still matches (Play plays it; Record had nothing to write).
			UpToDate.Add(Name);
			break;
		case ETheatreRouteBatchItemState::Simulated:
		case ETheatreRouteBatchItemState::Reused:
			bAnyPlayable = true;
			Done.Add(Name);
			break;
		case ETheatreRouteBatchItemState::Written:
			Done.Add(Item.bReused ? FString::Printf(TEXT("%s (as played)"), *Name) : Name);
			break;
		case ETheatreRouteBatchItemState::NotActivated:
			NotActivated.Add(FString::Printf(TEXT("%s (%s)"), *Name, *Item.Detail));
			SetOutcome(Item.TakePath, FString::Printf(TEXT("Recorded, not active: %s"), *Item.Detail));
			break;
		case ETheatreRouteBatchItemState::Skipped:
			Skipped.Add(FString::Printf(TEXT("%s (%s)"), *Name, *Item.Detail));
			SetOutcome(Item.TakePath, FString::Printf(TEXT("Skipped: %s"), *Item.Detail));
			break;
		case ETheatreRouteBatchItemState::Failed:
			Failed.Add(FString::Printf(TEXT("%s (%s)"), *Name, *Item.Detail));
			SetOutcome(Item.TakePath, FString::Printf(TEXT("Failed: %s"), *Item.Detail));
			break;
		default:
			Cancelled.Add(Name);
			break;
		}
	}
	for (const FSkip& S : PendingSkips)
	{
		Skipped.Add(FString::Printf(TEXT("%s (%s)"), *S.Name, *S.Reason));
	}
	PendingSkips.Reset();

	TArray<FString> Parts;
	auto AddPart = [&Parts](const TCHAR* Label, const TArray<FString>& Names)
	{
		if (Names.Num() > 0)
		{
			Parts.Add(FString::Printf(TEXT("%s: %s."), Label, *FString::Join(Names, TEXT(", "))));
		}
	};
	AddPart(bRecord ? TEXT("Recorded") : TEXT("Simulated"), Done);
	AddPart(TEXT("Still up to date after their leaders"), UpToDate);
	AddPart(TEXT("Recorded but NOT active"), NotActivated);
	AddPart(TEXT("Skipped"), Skipped);
	AddPart(TEXT("Failed"), Failed);
	AddPart(TEXT("Cancelled"), Cancelled);
	// Doc 94 S7: two characters that play too close are said here too (a warning only - nothing was refused). The batch just ended, so
	// the read is made now rather than next tick: the summary must see what this batch simulated / recorded.
	TArray<FString> ClearanceLines;
	if (UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		PushCastToClearance();
		Clearance->RefreshImmediately();
		ClearanceLines = Clearance->BuildSummaryLines();
		if (ClearanceLines.Num() > 0)
		{
			Parts.Add(FString::Printf(TEXT("Too close: %s."), *FString::Join(ClearanceLines, TEXT("; "))));
		}
	}
	const FString Summary = FString::Join(Parts, TEXT(" "));
	UE_LOG(LogTheatreBlockingBake, Log, TEXT("%s finished%s: %s"), bRecord ? TEXT("Record") : TEXT("Play"), Finished.bCancelled ? TEXT(" (cancelled)") : TEXT(""), *Summary);

	if (bRecord)
	{
		// D5: Record cannot be undone - the toast names every take it wrote.
		STheatreToast::Show(FText::FromString(Summary.IsEmpty() ? FString(TEXT("Nothing was recorded.")) : Summary), 10.0f);
		return;
	}
	if (Finished.bCancelled)
	{
		// D4: the simulations that finished stay kept, so the next Play is shorter.
		STheatreToast::Show(FText::Format(LOCTEXT("PlayCancelled", "Simulation cancelled - nothing plays. {0}"), FText::FromString(Summary)), 8.0f);
		return;
	}
	if (Skipped.Num() > 0 || Failed.Num() > 0 || NotActivated.Num() > 0 || ClearanceLines.Num() > 0)
	{
		STheatreToast::Show(FText::FromString(Summary), 8.0f);
	}
	// Doc 92 section 7: play when at least one simulation is there to show, or when nothing failed.
	if (bAnyPlayable || Failed.Num() == 0)
	{
		PlayTimeline();
	}
}

void FTheatreBlockingBakeController::HandleExiting()
{
	// Doc 92 kill shot 5: leaving the mode stops a running batch (the mode also runs every Esc scope on exit) and drops every kept
	// simulation (its session payloads would otherwise keep playing outside the mode).
	CancelOurBatch();
	if (UTheatreGenAnimBaker* Baker = GetBaker())
	{
		Baker->DiscardAllRoutePreviews(TEXT("left choreoGRAPH"));
	}
	if (UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		Clearance->Clear(); // the warnings belong to the mode: gone with its lines
	}
	Outcomes.Reset();
}

FText FTheatreBlockingBakeController::GetStatusText() const
{
	const UTheatreGenAnimBaker* Baker = GetBaker();
	if (!bOurBatch || !Baker || !Baker->IsRouteBatchOpen())
	{
		return FText::GetEmpty();
	}
	const FTheatreRouteBatchStatus& Status = Baker->GetRouteBatchStatus();
	const int32 Count = Status.Items.Num();
	if (!Status.Items.IsValidIndex(Status.Current))
	{
		return FText::FromString(Status.bCancelled ? TEXT("Cancelling...") : TEXT("Starting... - Esc to cancel"));
	}
	const FString Name = NameOfTake(Status.Items[Status.Current].TakePath);
	const float Fraction = Baker->GetActiveFraction();
	const FString Verb = Status.Mode == ETheatreRouteBatchMode::Play ? TEXT("Simulating") : TEXT("Recording");
	const FString Pct = Fraction >= 0.0f ? FString::Printf(TEXT(" - %d%%"), FMath::RoundToInt(Fraction * 100.0f)) : FString();
	return FText::FromString(FString::Printf(TEXT("%s %s (%d of %d)%s - %s"), *Verb, *Name, Status.Current + 1, Count, *Pct,
		Status.bCancelled ? TEXT("cancelling") : TEXT("Esc to cancel")));
}

TOptional<float> FTheatreBlockingBakeController::GetProgress() const
{
	const UTheatreGenAnimBaker* Baker = GetBaker();
	if (!bOurBatch || !Baker || !Baker->IsRouteBatchOpen())
	{
		return TOptional<float>();
	}
	const FTheatreRouteBatchStatus& Status = Baker->GetRouteBatchStatus();
	if (Status.Items.Num() == 0)
	{
		return TOptional<float>();
	}
	const float Fraction = FMath::Clamp(Baker->GetActiveFraction(), 0.0f, 1.0f);
	const int32 Index = FMath::Max(0, Status.Current);
	return FMath::Clamp((static_cast<float>(Index) + Fraction) / static_cast<float>(Status.Items.Num()), 0.0f, 1.0f);
}

bool FTheatreBlockingBakeController::IsRecording() const
{
	const UTheatreGenAnimBaker* Baker = GetBaker();
	return bOurBatch && bOurBatchRecords && Baker && Baker->IsRouteBatchOpen();
}

FString FTheatreBlockingBakeController::GetBadge(const UTheatreRouteTake& Take) const
{
	const FString& TakePath = Take.GetTakePath();
	const UTheatreGenAnimBaker* Baker = GetBaker();
	if (Baker && bOurBatch && Baker->IsRouteBatchOpen())
	{
		const FTheatreRouteBatchStatus& Status = Baker->GetRouteBatchStatus();
		for (int32 I = 0; I < Status.Items.Num(); ++I)
		{
			const FTheatreRouteBatchItem& Item = Status.Items[I];
			if (Item.TakePath != TakePath)
			{
				continue;
			}
			if (Item.State == ETheatreRouteBatchItemState::Queued)
			{
				return TEXT("Queued");
			}
			if (Item.State == ETheatreRouteBatchItemState::Running)
			{
				const float Fraction = Baker->GetActiveFraction();
				const FString Verb = Status.Mode == ETheatreRouteBatchMode::Play ? TEXT("Simulating") : TEXT("Recording");
				return Fraction >= 0.0f ? FString::Printf(TEXT("%s %d%%"), *Verb, FMath::RoundToInt(Fraction * 100.0f)) : Verb + TEXT("...");
			}
			break; // finished in this batch: the lines below say what it is now
		}
	}
	if (Baker && Baker->HasRoutePreview(TakePath))
	{
		return TEXT("Simulated, not recorded");
	}
	if (const FOutcome* Outcome = Outcomes.Find(TakePath))
	{
		if (Outcome->InputHash == Take.GetInputHash())
		{
			return Outcome->Text;
		}
	}
	return Take.GetBadgeText();
}

TArray<FTheatreTimelineBarRow> FTheatreBlockingBakeController::BuildRows() const
{
	// Review fix 13: once per frame (the badge text reads the baker / projection; the bar asks again for every paint and lambda).
	if (RowsCacheFrame != GFrameCounter)
	{
		RowsCache = BuildRowsUncached();
		RowsCacheFrame = GFrameCounter;
	}
	return RowsCache;
}

TArray<FTheatreTimelineBarRow> FTheatreBlockingBakeController::BuildRowsUncached() const
{
	TArray<FTheatreTimelineBarRow> Rows;
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode || Mode->GetCast().Num() == 0)
	{
		// With no Rows the bar would label its single row "Camera/No Take" (its Camera Console wording). Empty PrimPath = no take
		// lookup; the explicit null take keeps it that way.
		FTheatreTimelineBarRow Row;
		Row.Label = LOCTEXT("PlaceholderRowLabel", "Cast");
		Row.Take = TWeakObjectPtr<UTheatreTakeBase>();
		Rows.Add(MoveTemp(Row));
		return Rows;
	}
	UTheatreShots* Shot = GetCurrentShot();
	for (const FString& Prim : Mode->GetCast())
	{
		FTheatreTimelineBarRow Row;
		Row.PrimPath = Prim;
		Row.bSelected = Mode->GetState().SelectedTab == Prim;
		UTheatreRouteTake* Take = FindChosenTake(Shot, Prim);
		// Explicit, even when null: the bar's own lookup (GetActiveTakeForPrim) cannot see Route takes and would draw another take.
		Row.Take = TWeakObjectPtr<UTheatreTakeBase>(Take);
		const bool bCharacter = Prim.Contains(TEXT("/chr/"));
		const FString Badge = Take ? GetBadge(*Take) : (bCharacter ? FString(TEXT("no Route take")) : FString(TEXT("not a character take")));
		Row.Label = FText::FromString(FString::Printf(TEXT("%s \x00B7 %s"), *FTheatreBlockingMode::GetPrimDisplayName(Prim), *Badge));
		Rows.Add(MoveTemp(Row));
	}
	return Rows;
}

#undef LOCTEXT_NAMESPACE
