// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteClearanceService.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreRouteClearance.h"
#include "Blocking/TheatreRouteEdit.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Misc/ITransaction.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreGenAnimSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRouteClearance, Log, All);

void UTheatreRouteClearanceService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UTheatreRouteClearanceService::Deinitialize()
{
	if (UTheatreShots* Shot = BoundShot.Get())
	{
		Shot->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	Super::Deinitialize();
}

UTheatreRouteClearanceService* UTheatreRouteClearanceService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreRouteClearanceService>() : nullptr;
}

FString UTheatreRouteClearanceService::DisplayName(const FString& PrimPath)
{
	int32 Slash = INDEX_NONE;
	return PrimPath.FindLastChar(TEXT('/'), Slash) ? PrimPath.Mid(Slash + 1) : PrimPath;
}

void UTheatreRouteClearanceService::SetCast(const TArray<FString>& CastPrims)
{
	Cast = CastPrims;
	QueueRefresh();
}

void UTheatreRouteClearanceService::RequestRefresh()
{
	QueueRefresh();
}

void UTheatreRouteClearanceService::RefreshImmediately()
{
	FString WhyLocked;
	if (GUndo != nullptr || GIsTransacting || TheatreGenAnim::Edit::IsLocked(&WhyLocked))
	{
		QueueRefresh();
		return;
	}
	RefreshNow();
}

void UTheatreRouteClearanceService::Clear()
{
	Cast.Reset();
	RecordedTracks.Reset();
	if (UTheatreShots* Shot = BoundShot.Get())
	{
		Shot->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	BoundShot.Reset();
	const bool bHad = Alerts.Num() > 0;
	Alerts.Reset();
	Signature.Reset();
	if (bHad)
	{
		OnChanged.Broadcast();
	}
}

void UTheatreRouteClearanceService::QueueRefresh()
{
	if (bRefreshQueued)
	{
		return;
	}
	bRefreshQueued = true;
	// Always the NEXT tick (never inside the broadcast that asked: a projection refresh is mid-Python when it announces itself), and then
	// through the open-transaction gate like every Python read in this feature.
	const TWeakObjectPtr<UTheatreRouteClearanceService> Weak(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
	{
		if (UTheatreRouteClearanceService* Self = Weak.Get())
		{
			Self->bRefreshQueued = false;
			TheatreGenAnim::Edit::RunOutsideTransaction([Weak](bool /*bWasDeferred*/)
			{
				if (UTheatreRouteClearanceService* Inner = Weak.Get())
				{
					Inner->RefreshNow();
				}
			});
		}
		return false;
	}), 0.f);
}

void UTheatreRouteClearanceService::BindShot(UTheatreShots* Shot)
{
	if (Shot == BoundShot.Get())
	{
		return;
	}
	if (UTheatreShots* Old = BoundShot.Get())
	{
		Old->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	RecordedTracks.Reset(); // tracks belong to one shot's stage
	BoundShot = Shot;
	if (Shot)
	{
		RouteTakesChangedHandle = Shot->OnRouteTakesChanged.AddUObject(this, &UTheatreRouteClearanceService::QueueRefresh);
	}
}

const UTheatreRouteClearanceService::FTrackEntry* UTheatreRouteClearanceService::GetRecordedTrack(UTheatreShots* Shot, const FString& TakePath, const FString& ArtifactPath)
{
	if (const FTrackEntry* Cached = RecordedTracks.Find(ArtifactPath))
	{
		return Cached;
	}
	FTrackEntry Entry; // invalid until read; stored either way so a failure is logged once, not on every refresh

	FString StagePath, ShotId, ContextError;
	if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, ContextError))
	{
		UE_LOG(LogTheatreRouteClearance, Warning, TEXT("clearance: %s not checked - no shot context: %s"), *TakePath, *ContextError);
		return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot"), ShotId);
	Kwargs->SetStringField(TEXT("take_path"), TakePath);
	Kwargs->SetNumberField(TEXT("frame_step"), 1);

	TSharedPtr<FJsonValue> Result;
	FString PyError;
	if (!TheatreGenAnim::CallPython(TEXT("querylib.get_route_trajectory"), Kwargs, Result, PyError) || !Result.IsValid())
	{
		UE_LOG(LogTheatreRouteClearance, Warning, TEXT("clearance: %s not checked - get_route_trajectory failed: %s"), *TakePath, *PyError);
		return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
	}
	const TSharedPtr<FJsonObject>* RootField = nullptr;
	if (!Result->TryGetObject(RootField) || !RootField || !RootField->IsValid())
	{
		UE_LOG(LogTheatreRouteClearance, Warning, TEXT("clearance: %s not checked - get_route_trajectory returned no object"), *TakePath);
		return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
	}
	const TSharedPtr<FJsonObject>& Root = *RootField;
	bool bAvailable = false;
	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Locations = nullptr;
	if (!Root->TryGetBoolField(TEXT("available"), bAvailable) || !bAvailable || !Root->TryGetArrayField(TEXT("frames"), Frames)
		|| !Root->TryGetArrayField(TEXT("locations"), Locations) || !Frames || !Locations || Frames->Num() == 0 || Frames->Num() != Locations->Num())
	{
		FString Reason;
		Root->TryGetStringField(TEXT("reason"), Reason);
		UE_LOG(LogTheatreRouteClearance, Log, TEXT("clearance: %s has no readable baked trajectory (%s)"), *TakePath, Reason.IsEmpty() ? TEXT("no reason given") : *Reason);
		return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
	}
	Entry.FirstFrame = static_cast<int32>((*Frames)[0]->AsNumber());
	Entry.Locations.Reserve(Locations->Num());
	for (int32 I = 0; I < Frames->Num(); ++I)
	{
		const TArray<TSharedPtr<FJsonValue>>* Triple = nullptr;
		if (static_cast<int32>((*Frames)[I]->AsNumber()) != Entry.FirstFrame + I || !(*Locations)[I]->TryGetArray(Triple) || !Triple || Triple->Num() != 3)
		{
			// frame_step 1 was asked for: a gap or a malformed point means the read is not what the rule needs.
			UE_LOG(LogTheatreRouteClearance, Warning, TEXT("clearance: %s not checked - trajectory sample %d is not frame %d or not a point"), *TakePath, I, Entry.FirstFrame + I);
			Entry.Locations.Reset();
			return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
		}
		Entry.Locations.Add(FVector((*Triple)[0]->AsNumber(), (*Triple)[1]->AsNumber(), (*Triple)[2]->AsNumber()));
	}
	Entry.bValid = true;
	return &RecordedTracks.Add(ArtifactPath, MoveTemp(Entry));
}

void UTheatreRouteClearanceService::RefreshNow()
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	BindShot(Shot);

	TArray<FTheatreRouteClearanceAlert> NewAlerts;
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	if (Shot && Edit && Cast.Num() > 0)
	{
		TArray<TheatreRouteClearance::FTrack> Tracks;
		double Fps = 24.0;
		for (const FString& Prim : Cast)
		{
			const FString TakePath = Edit->GetChosenTakeForPrim(Shot, Prim);
			const UTheatreRouteTake* Take = TakePath.IsEmpty() ? nullptr : TheatreRoute::FindTakeByPath(Shot, TakePath);
			if (!Take || Take->GetBody() != ETheatreRouteBody::Character)
			{
				continue; // characters only
			}
			Fps = Take->GetTakeFps();
			TheatreRouteClearance::FTrack Track;
			Track.CharacterPath = Prim;
			Track.TakePath = TakePath;
			if (Baker && Baker->HasRoutePreview(TakePath))
			{
				// What Play shows right now: the kept simulation, in memory.
				if (!Baker->GetRoutePreviewRootTrack(TakePath, Track.FirstFrame, Track.Locations))
				{
					continue;
				}
			}
			else if (Take->IsActiveDerived() && Take->HasBakeRange() && !Take->GetBakeArtifactPath().IsEmpty())
			{
				// The recording that plays: read once per artifact path.
				const FTrackEntry* Entry = GetRecordedTrack(Shot, TakePath, Take->GetBakeArtifactPath());
				if (!Entry || !Entry->bValid)
				{
					continue;
				}
				Track.FirstFrame = Entry->FirstFrame;
				Track.Locations = Entry->Locations;
			}
			else
			{
				continue; // plays nothing of its own (never baked and not simulated, or not the active take)
			}
			Tracks.Add(MoveTemp(Track));
		}

		TheatreRouteClearance::FSettings Settings;
		Settings.ThresholdCm = UTheatreGenAnimSettings::Get().RouteClearanceWarnCm;
		Settings.ShotStartFrame = Shot->ShotStartFrame.Value;
		Settings.ShotEndFrame = Shot->GetEndFrame().Value;
		Settings.Fps = Fps;
		for (const TheatreRouteClearance::FEpisode& Episode : TheatreRouteClearance::ComputeEpisodes(Tracks, Settings))
		{
			FTheatreRouteClearanceAlert Alert;
			Alert.PrimA = Episode.PrimA;
			Alert.PrimB = Episode.PrimB;
			Alert.ClosestCm = Episode.ClosestCm;
			Alert.TimeSeconds = Episode.TimeSeconds;
			Alert.LocationA = Episode.LocationA;
			Alert.LocationB = Episode.LocationB;
			NewAlerts.Add(MoveTemp(Alert));
		}
	}

	FString NewSignature;
	for (const FTheatreRouteClearanceAlert& A : NewAlerts)
	{
		NewSignature += FString::Printf(TEXT("%s|%s|%.1f|%.3f|%s|%s;"), *A.PrimA, *A.PrimB, A.ClosestCm, A.TimeSeconds, *A.LocationA.ToCompactString(), *A.LocationB.ToCompactString());
	}
	if (NewSignature == Signature)
	{
		return;
	}
	Signature = NewSignature;
	Alerts = MoveTemp(NewAlerts);
	UE_LOG(LogTheatreRouteClearance, Log, TEXT("clearance: %d close stretch(es) in the shot"), Alerts.Num());
	OnChanged.Broadcast();
}

TArray<FTheatreRouteClearanceRow> UTheatreRouteClearanceService::BuildRows(const FString& PrimPath, const FTheatreRouteTakeView* View) const
{
	TArray<FTheatreRouteClearanceRow> Rows;
	TArray<TheatreRouteClearance::FMarkTime> Marks;
	if (View && View->bValid && View->PrimPath == PrimPath)
	{
		for (const FTheatreRouteMarkView& M : View->Marks)
		{
			TheatreRouteClearance::FMarkTime Time;
			Time.Name = M.Name;
			Time.ArriveSeconds = M.ArriveSeconds;
			Time.LeaveSeconds = M.LeaveSeconds;
			Marks.Add(MoveTemp(Time));
		}
	}
	for (const FTheatreRouteClearanceAlert& A : Alerts)
	{
		if (A.PrimA != PrimPath && A.PrimB != PrimPath)
		{
			continue;
		}
		const FString& Other = A.PrimA == PrimPath ? A.PrimB : A.PrimA;
		TheatreRouteClearance::FEpisode Episode;
		Episode.ClosestCm = A.ClosestCm;
		Episode.TimeSeconds = A.TimeSeconds;
		const TheatreRouteClearance::FMarkSpan Span = TheatreRouteClearance::ResolveMarkSpan(Marks, A.TimeSeconds);
		FTheatreRouteClearanceRow Row;
		Row.Text = TheatreRouteClearance::DescribeForCharacter(Episode, DisplayName(Other), Span, Marks);
		Row.MarkName = Span.IsKnown() && Marks.IsValidIndex(Span.To) ? Marks[Span.To].Name : FString();
		Row.OtherPrimPath = Other;
		Row.ClosestCm = A.ClosestCm;
		Row.TimeSeconds = A.TimeSeconds;
		Rows.Add(MoveTemp(Row));
	}
	return Rows;
}

TArray<FString> UTheatreRouteClearanceService::BuildSummaryLines() const
{
	TArray<FString> Lines;
	for (const FTheatreRouteClearanceAlert& A : Alerts)
	{
		TheatreRouteClearance::FEpisode Episode;
		Episode.ClosestCm = A.ClosestCm;
		Episode.TimeSeconds = A.TimeSeconds;
		Lines.Add(TheatreRouteClearance::DescribePair(Episode, DisplayName(A.PrimA), DisplayName(A.PrimB)));
	}
	return Lines;
}
