// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreWaypointTake.h"

#include <pxr/base/gf/rotation.h>

#include "USDIncludesStart.h"
#include <pxr/usd/usdGeom/xformable.h>
#include <pxr/usd/usdSkel/animation.h>
#include "USDIncludesEnd.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TheatreWaypointLog.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/SViewportStatusMessage.h"
#include "GameFramework/Actor.h"
#include "Containers/Ticker.h"

DEFINE_LOG_CATEGORY(LogTheatreWaypoint);

namespace
{
	/** Prim path every waypoint log line leads with - a shot runs several of these takes at once. */
	FString LogPrim(const UTheatreWaypointTake* Take)
	{
		const FString Prim = Take ? Take->GetParentPrimPath() : FString();
		return Prim.IsEmpty() ? FString(TEXT("<unbound prim>")) : Prim;
	}

	/** Frame rate authored seconds are converted against; falls back to the timeline's own default. */
	float GetTimelineFrameRate()
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const float Rate = Timeline ? Timeline->GetTargetFrameRate() : 0.f;
		return Rate > UE_KINDA_SMALL_NUMBER ? Rate : 24.f;
	}
}

UTheatreWaypointTake::UTheatreWaypointTake()
{
	TakeType = ETheatreTakeType::WaypointTake;
}

int32 UTheatreWaypointTake::GetNumSections()
{
	return Sections.Num();
}

int32 UTheatreWaypointTake::AddSection()
{
	if (!GetParentShot())
		return INDEX_NONE;

	GetParentShot()->Modify();

	const int32 Index = Sections.Add(TInstancedStruct<FTheatreWaypointSection>::Make());
	FTheatreWaypointSection& Section = *Sections[Index].GetMutablePtr();

	Section.SectionId = FGuid::NewGuid();
	Section.Name = TEXT("Waypoint");

	ApplyShotSpan(Section);

	SetCurrentSectionId(Index);
	GetParentShot()->SaveShot();

	// Select the new section, so creating one opens the waypoint panel instead of leaving the user
	// with a section they must find and click first.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnSectionSelected(GetSectionMutable(Index));
	}

	return Index;
}

int32 UTheatreWaypointTake::GetTakeLength()
{
	int32 Length = 0;
	for (const TInstancedStruct<FTheatreWaypointSection>& SectionInst : Sections)
	{
		const FTheatreWaypointSection& Section = SectionInst.Get();
		Length = FMath::Max(Length, (Section.EndFrame - Section.StartFrame).Value);
	}

	return Length;
}

bool UTheatreWaypointTake::IsTakeEmpty()
{
	for (const TInstancedStruct<FTheatreWaypointSection>& SectionInst : Sections)
	{
		if (SectionInst.Get().Waypoints.Num() > 0)
		{
			return false;
		}
	}

	return true;
}

void UTheatreWaypointTake::RemoveSection(int Index)
{
	if (!Sections.IsValidIndex(Index))
		return;

	CurveCache.Remove(Sections[Index].Get().SectionId);
	Sections.RemoveAt(Index);

	OnWaypointsChanged.Broadcast();
}

void UTheatreWaypointTake::BakeTake()
{
	// Nothing to bake ahead of time: the USD animation is produced while playback runs, from the
	// same curve Evaluate reads.
}

void UTheatreWaypointTake::SetCurrentSectionId(int32 NewSectionId)
{
	CurrentSectionId = NewSectionId;
}

void UTheatreWaypointTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	for (const TInstancedStruct<FTheatreWaypointSection>& S : Sections)
	{
		Fn(S.Get());
	}
}

int UTheatreWaypointTake::GetSectionIndex(FStructView Section) const
{
	for (int i=0; i < Sections.Num(); i++)
	{
		if (Sections[i].GetMemory() == Section.GetMemory())
		{
			return i;
		}
	}

	return INDEX_NONE;
}

int32 UTheatreWaypointTake::GetSectionIndexById(const FGuid& Id) const
{
	if (!Id.IsValid())
		return INDEX_NONE;

	for (int32 i = 0; i < Sections.Num(); i++)
	{
		if (Sections[i].Get().SectionId == Id)
		{
			return i;
		}
	}

	return INDEX_NONE;
}

FConstStructView UTheatreWaypointTake::GetSection(int32 Index) const
{
	if (Sections.IsValidIndex(Index))
	{
		return FConstStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMemory());
	}

	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

FStructView UTheatreWaypointTake::GetSectionMutable(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		return FStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMutableMemory());
	}

	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

// --- Waypoint authoring ---------------------------------------------------------------------

int32 UTheatreWaypointTake::AddWaypoint(int32 SectionIndex, const FVector& Location)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return INDEX_NONE;

	return InsertWaypoint(SectionIndex, Sections[SectionIndex].Get().Waypoints.Num(), Location);
}

int32 UTheatreWaypointTake::InsertWaypoint(int32 SectionIndex, int32 WaypointIndex, const FVector& Location)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return INDEX_NONE;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();

	FTheatreWaypoint Waypoint;
	Waypoint.Location = Location;

	const int32 Index = FMath::Clamp(WaypointIndex, 0, Section.Waypoints.Num());
	Section.Waypoints.Insert(Waypoint, Index);

	RefreshSectionTiming(SectionIndex);
	MarkWaypointsDirty();
	return Index;
}

void UTheatreWaypointTake::RemoveWaypoint(int32 SectionIndex, int32 WaypointIndex)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (!Section.Waypoints.IsValidIndex(WaypointIndex))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.Waypoints.RemoveAt(WaypointIndex);
	RefreshSectionTiming(SectionIndex);
	MarkWaypointsDirty();
}

void UTheatreWaypointTake::SetWaypointLocation(int32 SectionIndex, int32 WaypointIndex, const FVector& Location)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (!Section.Waypoints.IsValidIndex(WaypointIndex))
		return;

	if (Section.Waypoints[WaypointIndex].Location.Equals(Location))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.Waypoints[WaypointIndex].Location = Location;

	// Moving a waypoint reshapes the curve but changes no authored duration, so the section keeps
	// its length - the prim simply covers a different distance in the same time.
	RefreshSectionTiming(SectionIndex);
}

void UTheatreWaypointTake::SetWaypointTiming(int32 SectionIndex, int32 WaypointIndex, float TravelTimeToNext, float WaitTime)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (!Section.Waypoints.IsValidIndex(WaypointIndex))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	FTheatreWaypoint& Waypoint = Section.Waypoints[WaypointIndex];
	if (TravelTimeToNext >= 0.f)
	{
		Waypoint.TravelTimeToNext = TravelTimeToNext;
	}
	if (WaitTime >= 0.f)
	{
		Waypoint.WaitTime = WaitTime;
	}

	RefreshSectionTiming(SectionIndex);
	MarkWaypointsDirty();
}

void UTheatreWaypointTake::SetSectionAutoOrient(int32 SectionIndex, bool bAutoOrient)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (Section.bAutoOrient == bAutoOrient)
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.bAutoOrient = bAutoOrient;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Section %d auto-orient %s (offset P=%.1f Y=%.1f R=%.1f)"),
		*LogPrim(this), SectionIndex, bAutoOrient ? TEXT("ON") : TEXT("OFF"),
		Section.RotationOffset.Pitch, Section.RotationOffset.Yaw, Section.RotationOffset.Roll);

	// The path is unchanged, so no curve rebuild and no resize - only what reads the curve differs.
	MarkWaypointsDirty();
	OnWaypointsChanged.Broadcast();
}

void UTheatreWaypointTake::SetSectionRotationOffset(int32 SectionIndex, const FRotator& RotationOffset)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (Section.RotationOffset.Equals(RotationOffset))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.RotationOffset = RotationOffset;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Section %d rotation offset -> P=%.1f Y=%.1f R=%.1f"),
		*LogPrim(this), SectionIndex, RotationOffset.Pitch, RotationOffset.Yaw, RotationOffset.Roll);

	MarkWaypointsDirty();
	OnWaypointsChanged.Broadcast();
}

void UTheatreWaypointTake::MarkWaypointsDirty()
{
	// Every authored change funnels through here, so this is also where the bake becomes stale.
	const bool bWasClean = !bWaypointsDirtySinceBake;
	bWaypointsDirtySinceBake = true;

	// The transition is the interesting event; every edit after it is noise until the next bake.
	if (bWasClean)
	{
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] Path DIRTY - recapture window reopened, the next play will re-record"), *LogPrim(this));
	}
	else
	{
		UE_LOG(LogTheatreWaypoint, Verbose, TEXT("[%s] Path edited (already dirty)"), *LogPrim(this));
	}

	if (UTheatreShots* Shot = GetParentShot())
	{
		Shot->Modify();
		Shot->MarkPackageDirty();
	}
}

bool UTheatreWaypointTake::NeedsRecapture() const
{
	// An empty take path covers a take never baked and one whose bake was evicted; the flag covers
	// edits made since the last one.
	return bWaypointsDirtySinceBake || GetTakeFilePath().IsEmpty();
}

void UTheatreWaypointTake::RecordAuthoredTake(const FString& TakePath)
{
	SetTakeFilePath(TakePath);
	AuthoredTakePaths.AddUnique(TakePath);
}

bool UTheatreWaypointTake::RetargetAuthoredTakePath(const FString& OldPath, const FString& NewPath)
{
	if (OldPath.IsEmpty() || NewPath.IsEmpty())
	{
		return false;
	}

	// Same comparison key the camera library uses for take files: full path, forward slashes, case-insensitive.
	auto SamePath = [](const FString& A, const FString& B)
	{
		FString NormA = FPaths::ConvertRelativePathToFull(A);
		FString NormB = FPaths::ConvertRelativePathToFull(B);
		FPaths::NormalizeFilename(NormA);
		FPaths::NormalizeFilename(NormB);
		return NormA.Equals(NormB, ESearchCase::IgnoreCase);
	};

	bool bChanged = false;
	bool bModified = false;
	auto MarkModified = [this, &bModified]()
	{
		if (!bModified)
		{
			Modify();
			bModified = true;
		}
	};

	for (FString& Path : AuthoredTakePaths)
	{
		if (SamePath(Path, OldPath))
		{
			MarkModified();
			Path = NewPath;
			bChanged = true;
		}
	}

	// A rewrite can leave NewPath twice (the trail already named it, or two spellings of OldPath).
	TArray<FString> Unique;
	for (const FString& Path : AuthoredTakePaths)
	{
		const bool bSeen = Unique.ContainsByPredicate([&](const FString& Kept) { return SamePath(Kept, Path); });
		if (!bSeen)
		{
			Unique.Add(Path);
		}
	}
	if (Unique.Num() != AuthoredTakePaths.Num())
	{
		MarkModified();
		AuthoredTakePaths = MoveTemp(Unique);
		bChanged = true;
	}

	if (SamePath(GetTakeFilePath(), OldPath))
	{
		MarkModified();
		SetTakeFilePath(NewPath);
		bChanged = true;
	}

	if (bChanged)
	{
		MarkPackageDirty();
		UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Retargeted take file %s -> %s"),
			*LogPrim(this), *FPaths::GetCleanFilename(OldPath), *FPaths::GetCleanFilename(NewPath));
	}
	return bChanged;
}

void UTheatreWaypointTake::MarkWaypointsBaked()
{
	bWaypointsDirtySinceBake = false;

	UE_LOG(LogTheatreWaypoint, Display,
		TEXT("[%s] Recapture window CLOSED - the prim now plays from the bake"), *LogPrim(this));
}

bool UTheatreWaypointTake::IsCaptureComplete(TFunctionRef<bool(FFrameNumber)> WasRecorded) const
{
	const float FrameRate = GetTimelineFrameRate();
	bool bFoundPath = false;

	for (int32 i = 0; i < Sections.Num(); ++i)
	{
		const FTheatreWaypointSection& Section = Sections[i].Get();
		if (Section.Waypoints.Num() == 0)
		{
			continue;
		}

		const FTheatreWaypointCurve* Curve = GetCurve(i);
		if (!Curve || !Curve->IsValid())
		{
			continue;
		}

		bFoundPath = true;

		// A section spans the whole shot, but only its authored duration carries motion - the curve
		// clamps past its end and USD holds the last sample, so reaching the final waypoint is a
		// complete recording even when playback stopped there rather than running out the shot.
		const FFrameNumber PathEnd = FMath::Min(
			Section.StartFrame + FFrameNumber(FMath::CeilToInt(Curve->GetDuration() * FrameRate)),
			Section.EndFrame);

		// UTheatreTimeline::Tick increments before it broadcasts, so a play starting at StartFrame
		// never emits that frame. It is not required, and requiring it would fail every pass.
		for (FFrameNumber Frame = Section.StartFrame + FFrameNumber(1); Frame <= PathEnd; ++Frame)
		{
			if (!WasRecorded(Frame))
			{
				// Names the first hole, which is the whole diagnosis: stopped early, resumed from
				// the middle, or skipped ahead all show up as a specific missing frame.
				UE_LOG(LogTheatreWaypoint, Display,
					TEXT("[%s] Capture INCOMPLETE - section %d needs frames %d..%d, no sample at %d; take stays dirty"),
					*LogPrim(this), i, (Section.StartFrame + FFrameNumber(1)).Value, PathEnd.Value, Frame.Value);
				return false;
			}
		}
	}

	// Nothing authored anywhere: there is no path to have finished recording.
	return bFoundPath;
}

void UTheatreWaypointTake::SaveWaypoints()
{
	if (GetParentShot())
	{
		GetParentShot()->SaveShot();
	}
}

const TArray<FTheatreWaypoint>* UTheatreWaypointTake::GetWaypoints(int32 SectionIndex) const
{
	return Sections.IsValidIndex(SectionIndex) ? &Sections[SectionIndex].Get().Waypoints : nullptr;
}

const FTheatreWaypointCurve* UTheatreWaypointTake::GetCurve(int32 SectionIndex) const
{
	if (!Sections.IsValidIndex(SectionIndex))
		return nullptr;

	const FTheatreWaypointSection& Section = Sections[SectionIndex].Get();

	TSharedPtr<FTheatreWaypointCurve>& Cached = CurveCache.FindOrAdd(Section.SectionId);
	if (!Cached.IsValid())
	{
		Cached = MakeShared<FTheatreWaypointCurve>();
		Cached->Build(Section.Waypoints);
	}

	return Cached.Get();
}

FVector UTheatreWaypointTake::SampleCurveAtFrame(int32 SectionIndex, FFrameNumber Frame) const
{
	if (!Sections.IsValidIndex(SectionIndex))
		return FVector::ZeroVector;

	const FTheatreWaypointCurve* Curve = GetCurve(SectionIndex);
	if (!Curve || !Curve->IsValid())
		return FVector::ZeroVector;

	const FTheatreWaypointSection& Section = Sections[SectionIndex].Get();
	const float Seconds = (Frame - Section.StartFrame).Value / GetTimelineFrameRate();

	return Curve->Evaluate(Seconds);
}

bool UTheatreWaypointTake::GetSectionOrientation(int32 SectionIndex, bool& bOutAutoOrient, FRotator& OutRotationOffset) const
{
	if (!Sections.IsValidIndex(SectionIndex))
		return false;

	const FTheatreWaypointSection& Section = Sections[SectionIndex].Get();
	bOutAutoOrient = Section.bAutoOrient;
	OutRotationOffset = Section.RotationOffset;
	return true;
}

bool UTheatreWaypointTake::ComposePathRotation(int32 SectionIndex, float Seconds, FRotator& OutRotation) const
{
	if (!Sections.IsValidIndex(SectionIndex))
		return false;

	const FTheatreWaypointSection& Section = Sections[SectionIndex].Get();
	if (!Section.bAutoOrient)
		return false;

	const FTheatreWaypointCurve* Curve = GetCurve(SectionIndex);
	if (!Curve || !Curve->IsValid())
		return false;

	// Zero on a path with nothing to face along - a lone waypoint, or two in the same place. Holding
	// the prim's current orientation is the only honest answer there.
	const FVector Direction = Curve->EvaluateDirection(Seconds);
	if (Direction.IsNearlyZero())
		return false;

	// Composed in the prim's OWN axes (path * offset), not added component-wise to the path rotator.
	// The offset describes how the asset is modelled relative to +X forward / +Z up, so it has to
	// turn with the prim; adding to Yaw would apply a world-space spin that goes wrong the moment
	// the path pitches.
	OutRotation = FRotator(Direction.Rotation().Quaternion() * Section.RotationOffset.Quaternion());
	return true;
}

bool UTheatreWaypointTake::SampleRotationAtFrame(int32 SectionIndex, FFrameNumber Frame, FRotator& OutRotation) const
{
	if (!Sections.IsValidIndex(SectionIndex))
		return false;

	const FTheatreWaypointSection& Section = Sections[SectionIndex].Get();
	const float Seconds = (Frame - Section.StartFrame).Value / GetTimelineFrameRate();

	return ComposePathRotation(SectionIndex, Seconds, OutRotation);
}

bool UTheatreWaypointTake::SampleRotationAtWaypoint(int32 SectionIndex, int32 WaypointIndex, FRotator& OutRotation) const
{
	const FTheatreWaypointCurve* Curve = GetCurve(SectionIndex);
	if (!Curve || !Curve->IsValid())
		return false;

	return ComposePathRotation(SectionIndex, Curve->GetWaypointTime(WaypointIndex), OutRotation);
}

void UTheatreWaypointTake::ApplyShotSpan(FTheatreWaypointSection& Section) const
{
	const UTheatreShots* Shot = GetParentShot();
	if (!Shot)
	{
		return;
	}

	// Every waypoint section spans its whole shot, regardless of how long the authored path is.
	// The curve clamps outside its own duration, so the prim simply holds at the last waypoint for
	// the remainder instead of the section shrinking and stopping short.
	Section.StartFrame = Shot->ShotStartFrame;
	Section.SectionLength = Shot->ShotDuration;
	Section.EndFrame = Section.StartFrame + FMath::RoundToInt(Shot->ShotDuration * GetTimelineFrameRate());
}

void UTheatreWaypointTake::InvalidateCurve(int32 SectionIndex)
{
	if (Sections.IsValidIndex(SectionIndex))
	{
		CurveCache.Remove(Sections[SectionIndex].Get().SectionId);
	}
}

void UTheatreWaypointTake::RefreshSectionTiming(int32 SectionIndex)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	InvalidateCurve(SectionIndex);

	// The curve is rebuilt, but the section keeps the shot's full span rather than resizing to the
	// authored duration - see ApplyShotSpan.
	GetCurve(SectionIndex);
	ApplyShotSpan(*Sections[SectionIndex].GetMutablePtr());

	OnWaypointsChanged.Broadcast();
}

AActor* UTheatreWaypointTake::ResolveTargetActor() const
{
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());

	USceneComponent* SceneComp = UsdStageActor.GetGeneratedComponent(GetParentPrimPath());
	return SceneComp ? SceneComp->GetOwner() : nullptr;
}

void UTheatreWaypointTake::Evaluate(FFrameNumber CurrentFrame) const
{
	// Outside the recapture window the baked take drives the prim, exactly like every other take
	// type. Driving it from the curve here as well would put two authorities on one prim, and which
	// one you saw would come down to whether the frame arrived from playback or from a scrub - the
	// two dispatch the stage and the takes in opposite orders.
	if (!NeedsRecapture())
		return;

	AActor* Actor = ResolveTargetActor();
	if (!Actor)
		return;

	const float FrameRate = GetTimelineFrameRate();

	for (int32 i = 0; i < Sections.Num(); ++i)
	{
		const FTheatreWaypointSection& Section = Sections[i].Get();
		if (Section.Waypoints.Num() == 0)
		{
			continue;
		}
		if (CurrentFrame < Section.StartFrame || CurrentFrame > Section.EndFrame)
		{
			continue;
		}

		const FTheatreWaypointCurve* Curve = GetCurve(i);
		if (!Curve || !Curve->IsValid())
		{
			continue;
		}

		const float Seconds = (CurrentFrame - Section.StartFrame).Value / FrameRate;

		Actor->SetActorLocation(Curve->Evaluate(Seconds));

		// Rotation is driven only where the section opts in. Everywhere else it is still left to
		// whatever composed it, which is what every shot authored before auto-orient existed relies on.
		FRotator PathRotation;
		if (SampleRotationAtFrame(i, CurrentFrame, PathRotation))
		{
			Actor->SetActorRotation(PathRotation);
		}
	}
}

/*
 * Records the prim's motion while the timeline plays, then writes it out as a USD take.
 *
 * Samples the CURVE rather than reading the actor back: UTheatreTimeline::Tick broadcasts
 * OnTheatreTimeChanged before it calls DispatchEvaluations, so an actor read here would return the
 * previous frame's position. Rotation comes from the curve too on an auto-orienting section, and
 * from the actor as-is on one that is not.
 */
class FWaypointCaptureWorker
{
public:
	explicit FWaypointCaptureWorker(UTheatreWaypointTake* InTake);
	~FWaypointCaptureWorker();

	bool IsValid() const { return bValid; }

private:
	void TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame);

	/** Push the recorded samples onto their sections and author the USD take. */
	void WriteOut();

	UTheatreWaypointTake* Take = nullptr;
	TMap<FFrameNumber, FTransformInfo> RecordedData;
	FDelegateHandle TimeChangedHandle;
	bool bValid = false;
};

TSharedPtr<FWaypointCaptureWorker> WaypointCaptureWorker;

FWaypointCaptureWorker::FWaypointCaptureWorker(UTheatreWaypointTake* InTake)
	: Take(InTake)
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Take || !Timeline || !Take->GetParentShot())
	{
		return;
	}

	TimeChangedHandle = Timeline->OnTheatreTimeChanged.AddRaw(this, &FWaypointCaptureWorker::TimelineTick);
	SViewportStatusMessage::CreateStatusMessageWidget(this, FText::FromString("Recording waypoint motion"));
	bValid = true;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Capture STARTED"), *LogPrim(Take));
}

FWaypointCaptureWorker::~FWaypointCaptureWorker()
{
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnTheatreTimeChanged.Remove(TimeChangedHandle);
	}

	SViewportStatusMessage::RemoveStatusMessageWidget(this);

	if (bValid && RecordedData.Num() > 0)
	{
		WriteOut();
	}
	else if (bValid)
	{
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] Capture STOPPED with no samples - nothing written, the take stays dirty"), *LogPrim(Take));
	}
}

void FWaypointCaptureWorker::TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame)
{
	if (!Take)
	{
		return;
	}

	const int32 SectionIndex = Take->FindSectionForFrame(CurrentFrame);
	if (SectionIndex == INDEX_NONE)
	{
		return;
	}

	FTransformInfo Info;
	Info.Location = Take->SampleCurveAtFrame(SectionIndex, CurrentFrame);

	// Path rotation comes from the curve for the same reason Location does: the recording must not
	// depend on whether Evaluate happened to run first this frame. Falls back to the prim's own
	// orientation on a section that does not auto-orient.
	if (!Take->SampleRotationAtFrame(SectionIndex, CurrentFrame, Info.Rotation))
	{
		if (const AActor* Actor = Take->ResolveTargetActor())
		{
			Info.Rotation = Actor->GetActorRotation();
		}
	}

	RecordedData.Add(CurrentFrame, Info);
}

void FWaypointCaptureWorker::WriteOut()
{
	UTheatreShots* Shot = Take->GetParentShot();
	if (!Shot)
	{
		return;
	}

	TArray<FFrameNumber> Keys;
	RecordedData.GetKeys(Keys);
	Keys.Sort();

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Capture STOPPED - %d frame(s) recorded, %d..%d"),
		*LogPrim(Take), Keys.Num(),
		Keys.Num() > 0 ? Keys[0].Value : 0,
		Keys.Num() > 0 ? Keys.Last().Value : 0);

	// Mirror each sample onto the section that owns its frame, so the take carries its own record
	// of what was played independently of what USD ends up holding.
	for (const FFrameNumber& Key : Keys)
	{
		const int32 SectionIndex = Take->FindSectionForFrame(Key);
		if (SectionIndex == INDEX_NONE)
		{
			continue;
		}

		FStructView SectionView = Take->GetSectionMutable(SectionIndex);
		if (FTheatreWaypointSection* Section = SectionView.GetPtr<FTheatreWaypointSection>())
		{
			Section->Transforms.Add(Key, RecordedData[Key]);
		}
	}

	Shot->SaveShot();

	// Evict whatever this recording supersedes BEFORE writing the new one. Every save authors a
	// fresh versioned take and sublayers it at index 0 without removing its predecessor, so without
	// this they stack: re-recording a shorter path leaves the longer previous take underneath, still
	// supplying values past the new path's last frame.
	Take->RemoveAnimationPayload();

	// On an auto-orienting section the rotation track varies and is authored; otherwise it is the
	// prim's own constant orientation, which Python drops so master's value keeps composing through.
	// save_animation picks the rotation convention itself from the prim type.
	TMap<int32, FVector> LocationKeys;
	TMap<int32, FQuat> RotationKeys;
	for (const FFrameNumber& Key : Keys)
	{
		LocationKeys.Add(Key.Value, RecordedData[Key].Location);
		RotationKeys.Add(Key.Value, RecordedData[Key].Rotation.Quaternion());
	}

	AUsdStageActor* StageActor = Shot->GetUsdStageActor();
	if (!StageActor)
	{
		return;
	}

	UE::FUsdStage Stage = StageActor->GetUsdStage();
	if (!Stage)
	{
		return;
	}

	// FocusKeys and IntrinsicKeys are camera-only, so both are left empty for an xform prim.
	const FString TakePath = UTheatreStatics::SaveAnimationForPrim(
		Stage.GetRootLayer().GetRealPath(), Shot->GetShotLayoutLayerPath(), Take->GetParentPrimPath(),
		LocationKeys, RotationKeys, TMap<int32, float>(), FString("waypoint"));

	if (!TakePath.IsEmpty())
	{
		Take->RecordAuthoredTake(TakePath);

		// An interrupted pass still writes what it captured - a partial bake beats none - but it
		// leaves the take dirty, so the next play records again instead of leaving the rest of the
		// path unbaked forever. Closing the window before SaveShot puts the cleared flag in the
		// same save.
		UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Bake WRITTEN -> %s"), *LogPrim(Take), *TakePath);

		if (Take->IsCaptureComplete([this](FFrameNumber Frame) { return RecordedData.Contains(Frame); }))
		{
			Take->MarkWaypointsBaked();
		}

		Shot->SaveShot();
	}
	else
	{
		UE_LOG(LogTheatreWaypoint, Warning,
			TEXT("[%s] save_animation returned no take path - nothing reached USD, take stays dirty"), *LogPrim(Take));
	}

	Shot->OnTakesMapUpdated.Broadcast();
}

int32 UTheatreWaypointTake::FindSectionForFrame(FFrameNumber Frame) const
{
	for (int32 i = 0; i < Sections.Num(); ++i)
	{
		const FTheatreWaypointSection& Section = Sections[i].Get();
		if (Section.Waypoints.Num() > 0 && Frame >= Section.StartFrame && Frame <= Section.EndFrame)
		{
			return i;
		}
	}

	return INDEX_NONE;
}

void UTheatreWaypointTake::SetTakeActiveState(bool bNewActive)
{
	Super::SetTakeActiveState(bNewActive);

	// Activation, not timeline selection, is what decides whether this take is consulted at all.
	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Take %s"), *LogPrim(this),
		bNewActive
			? TEXT("ACTIVATED - drives this prim on play, records while dirty")
			: TEXT("DEACTIVATED - prim plays from USD only; no evaluation, no recording"));

	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Timeline)
	{
		return;
	}

	if (bNewActive)
	{
		if (!PlaybackStateHandle.IsValid())
		{
			PlaybackStateHandle = Timeline->OnTheatrePlaybackStateChanged.AddUObject(
				this, &UTheatreWaypointTake::HandlePlaybackStateChanged);
		}
	}
	else
	{
		Timeline->OnTheatrePlaybackStateChanged.Remove(PlaybackStateHandle);
		PlaybackStateHandle.Reset();
	}
}

void UTheatreWaypointTake::OnRemovedFromShot()
{
	Super::OnRemovedFromShot();

	UE_LOG(LogTheatreWaypoint, Display,
		TEXT("[%s] Take REMOVED from shot - deactivated, no longer records, editing torn down"),
		*LogPrim(this));

	OnTakeRemoved.Broadcast();
}

void UTheatreWaypointTake::HandlePlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState)
{
	if (NewState == ETheatrePlaybackState::Playing)
	{
		// A take belongs to one shot, but this broadcast is global - it arrives wherever the user
		// is. Recording from another shot would resolve the layout layer from whatever is composed
		// right now (GetShotLayoutLayerPath reads the live stage), writing this take's animation
		// into a shot that does not even list the prim. Only the Playing branch is gated: a stop
		// must always be allowed through so a worker started in the right shot still finalizes.
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!Timeline || Timeline->GetCurrentShot() != GetParentShot())
		{
			UE_LOG(LogTheatreWaypoint, Verbose,
				TEXT("[%s] PLAY ignored - this take's shot is not the one loaded"), *LogPrim(this));
			return;
		}

		const bool bEmpty = IsTakeEmpty();
		const bool bRecapture = NeedsRecapture();
		const FString BakedTake = GetTakeFilePath();

		int32 WaypointCount = 0;
		int32 AutoOrientSections = 0;
		for (int32 i = 0; i < Sections.Num(); ++i)
		{
			const FTheatreWaypointSection& Section = Sections[i].Get();
			WaypointCount += Section.Waypoints.Num();
			AutoOrientSections += Section.bAutoOrient ? 1 : 0;
		}

		const TCHAR* Mode = bEmpty
			? TEXT("IDLE - nothing authored, the prim is left alone")
			: (bRecapture
				? TEXT("RECORDING - the curve drives the prim and is captured to USD")
				: TEXT("BAKE - USD drives the prim, Evaluate stands down"));

		// The one line that answers "what is about to happen and why", printed per take per play.
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] PLAY -> %s | dirtySinceBake=%s bakedTake=%s => needsRecapture=%s | %d waypoint(s) over %d section(s), %d auto-orienting"),
			*LogPrim(this), Mode,
			bWaypointsDirtySinceBake ? TEXT("yes") : TEXT("no"),
			BakedTake.IsEmpty() ? TEXT("<none>") : *FPaths::GetCleanFilename(BakedTake),
			bRecapture ? TEXT("yes") : TEXT("no"),
			WaypointCount, Sections.Num(), AutoOrientSections);

		// Recording only where there is something new to record. A path already baked and untouched
		// since would otherwise re-record and re-author an identical take on every play.
		if (!bEmpty && bRecapture && !WaypointCaptureWorker.IsValid())
		{
			WaypointCaptureWorker = MakeShared<FWaypointCaptureWorker>(this);
		}
		return;
	}

	if (!WaypointCaptureWorker.IsValid())
	{
		return;
	}

	// Destruction is what finalizes the recording and writes the take out - and that write resyncs
	// the USD stage, rebuilds generated assets and saves packages. This broadcast arrives from
	// inside UTheatreTimeline::Tick's fixed-step loop (Pause() is called from it), so doing all of
	// that here tears down and rebuilds timeline widgets while the tick owning them is still
	// running. Hand it to the next tick instead.
	//
	// The identity check covers playback restarting before the deferred reset lands: without it,
	// this would finalize whatever worker happens to be current rather than the one it was queued
	// for. Pending is compared, never dereferenced.
	const FWaypointCaptureWorker* Pending = WaypointCaptureWorker.Get();
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Pending](float) -> bool
	{
		if (WaypointCaptureWorker.Get() == Pending)
		{
			WaypointCaptureWorker.Reset();
		}
		return false;
	}));
}

void UTheatreWaypointTake::RemoveAnimationPayload()
{
	UTheatreShots* Shot = GetParentShot();
	if (!Shot)
	{
		return;
	}

	// Every file this take has authored, not just the last one. One missed eviction otherwise
	// strands a take file in the layout layer permanently, still supplying values with no take
	// claiming it - which is how a deleted take's animation survives its take.
	TArray<FString> ToEvict = AuthoredTakePaths;
	ToEvict.AddUnique(GetTakeFilePath());

	for (const FString& TakeToEvict : ToEvict)
	{
		if (TakeToEvict.IsEmpty())
		{
			continue;
		}

		EvictTakeSublayer(Shot, TakeToEvict);
	}

	AuthoredTakePaths.Reset();
}

void UTheatreWaypointTake::EvictTakeSublayer(UTheatreShots* Shot, const FString& TakeToEvict)
{
	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Evicting take sublayer %s from %s"),
		*LogPrim(this), *FPaths::GetCleanFilename(TakeToEvict),
		*FPaths::GetCleanFilename(Shot->GetShotLayoutLayerPath()));

	// NOT UTheatreStatics::UnloadAnimationFromLayer: for a non-camera prim that branch dispatches
	// unload_skel_anim_from_layer, which removes a skel payload and does nothing at all to an xform
	// prop's sublayer. remove_camera_take_sublayer is camera-NAMED but generic - it evicts one exact
	// sublayer path from the layout layer, re-saves it and re-flattens the clip, which is precisely
	// what a waypoint take leaves behind.
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(Shot->GetShotLayoutLayerPath()));
	Args.Add(FPythonArg::From(TakeToEvict));

	UTheatreStatics::TheatreExecutePythonCmd(
		TEXT("remove_camera_take_sublayer"), Args, TMap<FString, FPythonArg>());
}

const FSlateBrush* UTheatreWaypointTake::GetIcon() const
{
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.WaypointTake");
}

FSlateColor UTheatreWaypointTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"));
}

void UTheatreWaypointTake::WriteToUsd(pxr::UsdPrim& Prim) const
{
	//We only handle xform prims so try casting to a xform prim
	pxr::UsdGeomXformable XFormPrim(Prim);
	if (XFormPrim)
	{
		XFormPrim.ClearXformOpOrder();
	
		//Create translate and rotate ops
		pxr::UsdGeomXformOp TranslateOp = XFormPrim.AddTranslateOp();
		pxr::UsdGeomXformOp RotationOp = XFormPrim.AddRotateXYZOp();
	
		for (const TInstancedStruct<FTheatreWaypointSection>& SectionInst : Sections)
		{
			//Write transforms
			for (const TPair<FFrameNumber, FTransformInfo>& Keyframe : SectionInst.Get().Transforms)
			{
				//TODO:: Verify axes
				TranslateOp.Set(pxr::GfVec3d(Keyframe.Value.Location.X, Keyframe.Value.Location.Y, Keyframe.Value.Location.Z), Keyframe.Key.Value);
				RotationOp.Set(pxr::GfVec3f(Keyframe.Value.Rotation.Pitch, Keyframe.Value.Rotation.Roll, Keyframe.Value.Rotation.Yaw), Keyframe.Key.Value);
			}
			
			//Record animations
			bool bJointsSet = false;
			for (const TPair<FFrameNumber, FBoneTransformMap>& Transform : SectionInst.Get().BoneTransforms)
			{
				pxr::UsdSkelAnimation anim =
						pxr::UsdSkelAnimation::Define(
							Prim.GetStage(),
							pxr::SdfPath(Prim.GetPath().AppendChild(pxr::TfToken("Animation")))
						);
				
				int frame = Transform.Key.Value;
				
				if (!bJointsSet)
				{
					TArray<FName> BoneNames;
					Transform.Value.BoneTransforms.GetKeys(BoneNames);
							
					pxr::VtArray<pxr::TfToken> Joints;
					for (FName BoneName : BoneNames)
					{
						Joints.push_back( pxr::TfToken(TCHAR_TO_UTF8(*BoneName.ToString())));
					}
					
					anim.CreateJointsAttr().Set(Joints);
					
					bJointsSet = true;
				}
				
				pxr::VtArray<pxr::GfVec3f> translations;
				pxr::VtArray<pxr::GfQuatf> rotations;
				pxr::VtArray<pxr::GfVec3h> scales;

				for (const TPair<FName, FTransform>& FrameTransform : Transform.Value.BoneTransforms)
				{
					translations.push_back(pxr::GfVec3f(FrameTransform.Value.GetLocation().X, FrameTransform.Value.GetLocation().Y, FrameTransform.Value.GetLocation().Z));
					rotations.push_back(pxr::GfQuatf(FrameTransform.Value.GetRotation().X, FrameTransform.Value.GetRotation().Y, FrameTransform.Value.GetRotation().Z, FrameTransform.Value.GetRotation().W));
					scales.push_back(pxr::GfVec3h(FrameTransform.Value.GetScale3D().X, FrameTransform.Value.GetScale3D().Y, FrameTransform.Value.GetScale3D().Z));
				}

				anim.GetTranslationsAttr().Set(translations, frame);
				anim.GetRotationsAttr().Set(rotations, frame);
				anim.GetScalesAttr().Set(scales, frame);
			}
		}
	}
}
