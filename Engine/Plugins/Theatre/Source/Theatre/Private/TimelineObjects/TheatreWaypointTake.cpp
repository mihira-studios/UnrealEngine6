// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreWaypointTake.h"

#include <pxr/base/gf/rotation.h>

#include "USDIncludesStart.h"
#include <pxr/usd/usdGeom/xformable.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/sdf/propertySpec.h>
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
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/SdfPath.h"
#include "USDMemory.h"
#include "USDPrimConversion.h"
#include "USDTypesConversion.h"
#include "Widgets/SViewportStatusMessage.h"
#include "GameFramework/Actor.h"
#include "Containers/Ticker.h"

DEFINE_LOG_CATEGORY(LogTheatreWaypoint);

namespace
{
	/** Label every waypoint log line leads with - a shot runs several of these takes at once. */
	FString LogPrim(const UTheatreWaypointTake* Take)
	{
		return Take ? Take->GetLogLabel() : FString(TEXT("<no take>"));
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

	if (RefuseEditWhileInactive(TEXT("Add section")))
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

	if (RefuseEditWhileInactive(TEXT("Remove section")))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	// A section with a path was part of the bake, so the bake no longer describes the take.
	const bool bHadPath = Sections[Index].Get().Waypoints.Num() > 0;

	CurveCache.Remove(Sections[Index].Get().SectionId);
	Sections.RemoveAt(Index);

	if (bHadPath)
	{
		MarkWaypointsDirty();
	}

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

	if (RefuseEditWhileInactive(TEXT("Add waypoint")))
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

int32 UTheatreWaypointTake::SplitLeg(int32 SectionIndex, int32 LegIndex, const FVector& Location, float LegAlpha)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return INDEX_NONE;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (!Section.Waypoints.IsValidIndex(LegIndex + 1))
		return INDEX_NONE;

	if (RefuseEditWhileInactive(TEXT("Insert waypoint")))
		return INDEX_NONE;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	const float Alpha = FMath::Clamp(LegAlpha, 0.f, 1.f);
	const float LegTime = Section.Waypoints[LegIndex].TravelTimeToNext;

	FTheatreWaypoint Waypoint;
	Waypoint.Location = Location;
	Waypoint.TravelTimeToNext = LegTime * (1.f - Alpha);

	Section.Waypoints[LegIndex].TravelTimeToNext = LegTime * Alpha;

	const int32 Index = LegIndex + 1;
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

	if (RefuseEditWhileInactive(TEXT("Remove waypoint")))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	// The bends stored around a Bridge Point keep the path the cut-away waypoints shaped; without it there is no
	// such path to keep, so its neighbours go back to their automatic bends.
	if (Section.Waypoints[WaypointIndex].bBridgePoint)
	{
		for (const int32 Neighbour : {WaypointIndex - 1, WaypointIndex + 1})
		{
			if (Section.Waypoints.IsValidIndex(Neighbour))
			{
				Section.Waypoints[Neighbour].ClearStoredTangents();
			}
		}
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

	if (RefuseEditWhileInactive(TEXT("Move waypoint")))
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

	if (RefuseEditWhileInactive(TEXT("Waypoint timing")))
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

void UTheatreWaypointTake::SetWaypointDirection(int32 SectionIndex, int32 WaypointIndex, const FRotator& Rotation)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (!Section.Waypoints.IsValidIndex(WaypointIndex))
		return;

	// Only the direction shapes the path, so roll is dropped rather than stored as a change.
	const FRotator Direction(Rotation.Pitch, Rotation.Yaw, 0.f);
	FTheatreWaypoint& Waypoint = Section.Waypoints[WaypointIndex];
	if (Waypoint.bCustomDirection && Waypoint.Direction.Equals(Direction))
		return;

	if (RefuseEditWhileInactive(TEXT("Waypoint direction")))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Waypoint.bCustomDirection = true;
	Waypoint.Direction = Direction;

	UE_LOG(LogTheatreWaypoint, Verbose, TEXT("[%s] Waypoint %d direction -> P=%.1f Y=%.1f"),
		*LogPrim(this), WaypointIndex, Direction.Pitch, Direction.Yaw);

	RefreshSectionTiming(SectionIndex);
	MarkWaypointsDirty();
}

void UTheatreWaypointTake::ClearWaypointDirection(int32 SectionIndex, int32 WaypointIndex)
{
	if (!HasCustomDirection(SectionIndex, WaypointIndex))
		return;

	if (RefuseEditWhileInactive(TEXT("Reset waypoint direction")))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Sections[SectionIndex].GetMutablePtr()->Waypoints[WaypointIndex].bCustomDirection = false;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Waypoint %d direction reset to automatic"),
		*LogPrim(this), WaypointIndex);

	RefreshSectionTiming(SectionIndex);
	MarkWaypointsDirty();
}

bool UTheatreWaypointTake::HasCustomDirection(int32 SectionIndex, int32 WaypointIndex) const
{
	const TArray<FTheatreWaypoint>* Waypoints = GetWaypoints(SectionIndex);
	return Waypoints && Waypoints->IsValidIndex(WaypointIndex) && (*Waypoints)[WaypointIndex].bCustomDirection;
}

void UTheatreWaypointTake::SetSectionAutoOrient(int32 SectionIndex, bool bAutoOrient)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (Section.bAutoOrient == bAutoOrient)
		return;

	if (RefuseEditWhileInactive(TEXT("Along Path")))
		return;

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.bAutoOrient = bAutoOrient;
	if (bAutoOrient)
	{
		Section.bKeepTangentRelative = false;
	}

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

	if (RefuseEditWhileInactive(TEXT("Rotation offset")))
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

bool UTheatreWaypointTake::SetSectionKeepTangentRelative(int32 SectionIndex, bool bKeepTangentRelative)
{
	if (!Sections.IsValidIndex(SectionIndex))
		return false;

	FTheatreWaypointSection& Section = *Sections[SectionIndex].GetMutablePtr();
	if (Section.bKeepTangentRelative == bKeepTangentRelative)
		return true;

	if (RefuseEditWhileInactive(TEXT("Maintain Offset")))
		return false;

	FQuat Relative = Section.TangentRelativeRotation;
	if (bKeepTangentRelative)
	{
		const AActor* Actor = ResolveTargetActor();
		const FTheatreWaypointCurve* Curve = GetCurve(SectionIndex);
		const FVector StartDirection = Curve ? Curve->GetStartDirection() : FVector::ZeroVector;
		if (!Actor || StartDirection.IsNearlyZero())
		{
			UE_LOG(LogTheatreWaypoint, Warning,
				TEXT("[%s] Section %d tangent-relative refused - %s"), *LogPrim(this), SectionIndex,
				Actor ? TEXT("the path has no tangent yet (needs 2 separated waypoints)") : TEXT("no target actor"));
			return false;
		}

		// Measured against the tangent the prim sits on at the playhead, not always the start one:
		// the rotation the user sees is the rotation at that point on the path. At the path start
		// the transport is identity and this is the start tangent exactly.
		float Seconds = 0.f;
		if (const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
		{
			Seconds = (Timeline->GetCurrentFrame() - Section.StartFrame).Value / GetTimelineFrameRate();
		}

		FQuat Transport = FQuat::Identity;
		Curve->EvaluateTangentTransport(Seconds, Transport);

		const FQuat TangentFrame = Transport * MakeStartTangentFrame(StartDirection);
		Relative = TangentFrame.Inverse() * Actor->GetActorQuat();
		Relative.Normalize();
	}

	if (GetParentShot())
	{
		GetParentShot()->Modify();
	}

	Section.bKeepTangentRelative = bKeepTangentRelative;
	Section.TangentRelativeRotation = Relative;
	if (bKeepTangentRelative)
	{
		Section.bAutoOrient = false;
	}

	const FRotator RelativeRotator = Relative.Rotator();
	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Section %d tangent-relative %s (locked P=%.1f Y=%.1f R=%.1f)"),
		*LogPrim(this), SectionIndex, bKeepTangentRelative ? TEXT("ON") : TEXT("OFF"),
		RelativeRotator.Pitch, RelativeRotator.Yaw, RelativeRotator.Roll);

	MarkWaypointsDirty();
	OnWaypointsChanged.Broadcast();
	return true;
}

bool UTheatreWaypointTake::IsSectionKeepingTangentRelative(int32 SectionIndex) const
{
	return Sections.IsValidIndex(SectionIndex) && Sections[SectionIndex].Get().bKeepTangentRelative;
}

FQuat UTheatreWaypointTake::MakeStartTangentFrame(const FVector& StartDirection)
{
	return FRotationMatrix::MakeFromX(StartDirection).ToQuat();
}

bool UTheatreWaypointTake::ReadStaticRotation(FQuat& OutRotation) const
{
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());

	UE::FUsdStage Stage = UsdStageActor.GetUsdStage();
	if (!Stage)
		return false;

	UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*GetParentPrimPath()));
	if (!Prim)
		return false;

	FTransform Local = FTransform::Identity;
	{
		FScopedUsdAllocs Allocs;

		pxr::UsdPrim UsdPrim{Prim};
		pxr::UsdGeomXformable Xformable(UsdPrim);
		if (!Xformable)
			return false;

		// The composed op order cannot be trusted on its own. A baked take overrides xformOpOrder
		// (uniform, so its opinion wins outright) with ops it authors only as time samples; at the
		// default time those ops have no value, and a prim placed with a matrix op - every camera -
		// would read as identity for as long as an old bake is composed. So walk the order's
		// opinions strongest to weakest and take the first whose every op has a static value: that
		// skips the take layers and lands on the placement.
		const pxr::UsdTimeCode Default = pxr::UsdTimeCode::Default();
		const pxr::SdfPropertySpecHandleVector OrderStack = Xformable.GetXformOpOrderAttr().GetPropertyStack(Default);

		bool bFound = OrderStack.empty();
		pxr::GfMatrix4d Matrix(1.0);
		for (const pxr::SdfPropertySpecHandle& Spec : OrderStack)
		{
			if (!Spec || !Spec->HasDefaultValue())
				continue;

			const pxr::VtValue OrderValue = Spec->GetDefaultValue();
			if (!OrderValue.IsHolding<pxr::VtTokenArray>())
				continue;

			std::vector<pxr::UsdGeomXformOp> Ops;
			bool bAllStatic = true;
			for (const pxr::TfToken& OpName : OrderValue.UncheckedGet<pxr::VtTokenArray>())
			{
				if (OpName == pxr::UsdGeomXformOpTypes->resetXformStack)
					continue;

				pxr::UsdGeomXformOp Op(UsdPrim.GetAttribute(OpName));
				pxr::VtValue OpValue;
				if (!Op || !Op.GetAttr().Get(&OpValue, Default))
				{
					bAllStatic = false;
					break;
				}
				Ops.push_back(Op);
			}

			if (bAllStatic && pxr::UsdGeomXformable::GetLocalTransformation(&Matrix, Ops, Default))
			{
				bFound = true;
				break;
			}
		}

		if (!bFound)
			return false;

		pxr::UsdStageRefPtr UsdStage = UsdPrim.GetStage();
		Local = UsdToUnreal::ConvertMatrix(FUsdStageInfo(UsdStage), Matrix);

		// The same facing correction UsdToUnreal::ConvertXformable applies, so this matches the
		// rotation the stage actor gives a camera or light component from the same opinions.
		if (UsdPrim.IsA<pxr::UsdGeomCamera>() || UsdPrim.HasAPI<pxr::UsdLuxLightAPI>())
		{
			const bool bYUp = FUsdStageInfo(UsdStage).UpAxis == EUsdUpAxis::YAxis;
			Local = FTransform(bYUp ? FRotator(0.0f, -90.f, 0.0f) : FRotator(-90.0f, -90.f, 0.0f)) * Local;
		}
	}

	// Local to world through whatever the generated component hangs from.
	const USceneComponent* Component = UsdStageActor.GetGeneratedComponent(GetParentPrimPath());
	const USceneComponent* Parent = Component ? Component->GetAttachParent() : nullptr;
	OutRotation = Parent ? Parent->GetComponentQuat() * Local.GetRotation() : Local.GetRotation();
	OutRotation.Normalize();
	return true;
}

FString UTheatreWaypointTake::GetLogLabel() const
{
	const FString Prim = GetParentPrimPath().IsEmpty() ? FString(TEXT("<unbound prim>")) : GetParentPrimPath();
	const FName TakeName = GetTakeName();
	return FString::Printf(TEXT("%s : %s"), *Prim, TakeName.IsNone() ? *GetName() : *TakeName.ToString());
}

bool UTheatreWaypointTake::IsPreviewed() const
{
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return Timeline && Timeline->GetPreviewTake() == this;
}

bool UTheatreWaypointTake::RefuseEditWhileInactive(const TCHAR* What) const
{
	if (IsEditable())
		return false;

	UE_LOG(LogTheatreWaypoint, Warning, TEXT("[%s] %s refused - the take is inactive; activate it to edit"),
		*LogPrim(this), What);
	return true;
}

void UTheatreWaypointTake::RestoreComposedPose() const
{
	const AActor* Actor = ResolveTargetActor();
	USceneComponent* Root = Actor ? Actor->GetRootComponent() : nullptr;
	if (!Root)
		return;

	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());

	UE::FUsdStage Stage = UsdStageActor.GetUsdStage();
	if (!Stage)
		return;

	// The prim that generated the moved component, which is not this take's prim when
	// GetGeneratedComponent resolved to a collapsed parent.
	const FString SourcePrimPath = UsdStageActor.GetSourcePrimPath(Root);
	UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*SourcePrimPath));
	if (!Prim)
		return;

	FScopedUsdAllocs Allocs;

	pxr::UsdPrim UsdPrim{Prim};
	pxr::UsdGeomXformable Xformable(UsdPrim);
	if (!Xformable)
		return;

	UsdToUnreal::ConvertXformable(UsdPrim.GetStage(), Xformable, *Root, UsdStageActor.GetTime());
}

void UTheatreWaypointTake::RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap)
{
	Super::RetargetFilePaths(Remap);
	for (FString& Path : AuthoredTakePaths)
	{
		Path = Remap(Path);
	}
}

void UTheatreWaypointTake::ShiftFrames(int32 Delta)
{
	for (TInstancedStruct<FTheatreWaypointSection>& Instanced : Sections)
	{
		FTheatreWaypointSection& Section = *Instanced.GetMutablePtr();

		TMap<FFrameNumber, FTransformInfo> ShiftedTransforms;
		ShiftedTransforms.Reserve(Section.Transforms.Num());
		for (const TPair<FFrameNumber, FTransformInfo>& Key : Section.Transforms)
		{
			ShiftedTransforms.Add(Key.Key + Delta, Key.Value);
		}
		Section.Transforms = MoveTemp(ShiftedTransforms);

		TMap<FFrameNumber, FBoneTransformMap> ShiftedBones;
		ShiftedBones.Reserve(Section.BoneTransforms.Num());
		for (const TPair<FFrameNumber, FBoneTransformMap>& Key : Section.BoneTransforms)
		{
			ShiftedBones.Add(Key.Key + Delta, Key.Value);
		}
		Section.BoneTransforms = MoveTemp(ShiftedBones);
	}
}

void UTheatreWaypointTake::OnShotSplit(int32 CutOffset, bool bSecondPart, const FString& ShotFolder)
{
	if (bSecondPart)
	{
		ShiftFrames(-CutOffset);
	}

	// Path time 0 is the section start, the shot's first frame, so the cut is CutOffset frames into the path.
	const float CutSeconds = CutOffset / GetTimelineFrameRate();
	for (int32 i = 0; i < Sections.Num(); ++i)
	{
		FTheatreWaypointSection& Section = *Sections[i].GetMutablePtr();
		const FTheatreWaypointCurve* Curve = GetCurve(i);
		if (Section.Waypoints.Num() == 0 || !Curve || !Curve->IsValid())
		{
			continue;
		}

		TArray<FTheatreWaypoint> First;
		TArray<FTheatreWaypoint> Second;
		Curve->SplitAt(CutSeconds, First, Second);

		if (bSecondPart && Section.bKeepTangentRelative && Second.Num() > 1)
		{
			// The locked rotation is relative to the frame carried from the path's start tangent. Re-express it
			// against the second part's start (the tangent at the cut) so the rotation there is unchanged:
			// Frame(cut)^-1 * Transport(cut) * Frame(start) * R.
			FTheatreWaypointCurve SecondCurve;
			SecondCurve.Build(Second);
			FQuat Transport = FQuat::Identity;
			const FVector OldStart = Curve->GetStartDirection();
			const FVector NewStart = SecondCurve.GetStartDirection();
			if (!OldStart.IsNearlyZero() && !NewStart.IsNearlyZero() && Curve->EvaluateTangentTransport(CutSeconds, Transport))
			{
				FQuat Relative = MakeStartTangentFrame(NewStart).Inverse() * Transport * MakeStartTangentFrame(OldStart)
					* Section.TangentRelativeRotation;
				Relative.Normalize();
				Section.TangentRelativeRotation = Relative;
			}
		}

		UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Section %d split at %.3f s (%s part): %d -> %d waypoints"),
			*LogPrim(this), i, CutSeconds, bSecondPart ? TEXT("second") : TEXT("first"), Section.Waypoints.Num(),
			bSecondPart ? Second.Num() : First.Num());

		Section.Waypoints = bSecondPart ? MoveTemp(Second) : MoveTemp(First);
		InvalidateCurve(i);
	}
}

void UTheatreWaypointTake::MarkWaypointsDirty()
{
	if (RefuseEditWhileInactive(TEXT("Mark dirty")))
		return;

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
	if (!Section.bAutoOrient && !Section.bKeepTangentRelative)
	{
		// No path-driven mode: the offset applies to the prim's static rotation. A zero offset leaves
		// rotation undriven, exactly as before the offset applied here.
		if (Section.RotationOffset.IsNearlyZero())
			return false;

		FQuat StaticRotation;
		if (!ReadStaticRotation(StaticRotation))
			return false;

		OutRotation = FRotator(StaticRotation * Section.RotationOffset.Quaternion());
		return true;
	}

	const FTheatreWaypointCurve* Curve = GetCurve(SectionIndex);
	if (!Curve || !Curve->IsValid())
		return false;

	if (!Section.bAutoOrient)
	{
		// The locked rotation, re-expressed in the tangent frame at this time. The frame is the
		// start frame carried by parallel transport, so only the tangent's own turning moves the
		// prim; whatever the tangent does not define - the spin about it - stays as it was locked.
		FQuat Transport;
		const FVector StartDirection = Curve->GetStartDirection();
		if (StartDirection.IsNearlyZero() || !Curve->EvaluateTangentTransport(Seconds, Transport))
			return false;

		// Offset last, in the prim's own axes, exactly as on the path-facing branch below.
		OutRotation = FRotator(Transport * MakeStartTangentFrame(StartDirection) * Section.TangentRelativeRotation
			* Section.RotationOffset.Quaternion());
		return true;
	}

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

	// A shot length of zero or less is corrupt shot data, not a span to follow: taking it would put
	// the section's end before its start, and nothing inside it would ever evaluate or record.
	if (Shot->ShotDuration <= 0.f)
	{
		UE_LOG(LogTheatreWaypoint, Warning,
			TEXT("[%s] Section left at %d..%d - the shot's length is %.3f s, not a length to span"),
			*LogPrim(this), Section.StartFrame.Value, Section.EndFrame.Value, Shot->ShotDuration);
		return;
	}

	// Every waypoint section spans its whole shot, regardless of how long the authored path is.
	// The curve clamps outside its own duration, so the prim simply holds at the last waypoint for
	// the remainder instead of the section shrinking and stopping short.
	Section.StartFrame = Shot->ShotStartFrame;
	Section.SectionLength = Shot->ShotDuration;
	Section.EndFrame = Section.StartFrame + Shot->GetFrameCount() - 1;
}

void UTheatreWaypointTake::SyncSectionsToShot()
{
	UTheatreShots* Shot = GetParentShot();
	if (!Shot || Shot->ShotDuration <= 0.f)
	{
		return;
	}

	const float FrameRate = GetTimelineFrameRate();
	const FFrameNumber ShotStart = Shot->ShotStartFrame;
	const FFrameNumber ShotEnd = ShotStart + Shot->GetFrameCount() - 1;

	bool bResized = false;
	bool bNeedsRecord = false;
	for (int32 i = 0; i < Sections.Num(); ++i)
	{
		FTheatreWaypointSection& Section = *Sections[i].GetMutablePtr();
		if (Section.StartFrame == ShotStart && Section.EndFrame == ShotEnd)
		{
			continue;
		}

		const FFrameNumber OldStart = Section.StartFrame;
		const FFrameNumber OldEnd = Section.EndFrame;

		Shot->Modify();
		ApplyShotSpan(Section);
		bResized = true;

		UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Section %d resized to the shot: %d..%d -> %d..%d"),
			*LogPrim(this), i, OldStart.Value, OldEnd.Value, Section.StartFrame.Value, Section.EndFrame.Value);

		const FTheatreWaypointCurve* Curve = GetCurve(i);
		if (Section.Waypoints.Num() == 0 || !Curve || !Curve->IsValid())
		{
			continue;
		}

		// The last bake was cut off at the old end - or aligned to the old start - so any path it did
		// not reach is still unrecorded. A path that finished inside the old span only gains frames
		// of the prim holding still, which the bake's last sample already gives.
		const FFrameNumber PathEnd = Section.StartFrame + FFrameNumber(FMath::CeilToInt(Curve->GetDuration() * FrameRate));
		if (Section.StartFrame != OldStart || (Section.EndFrame > OldEnd && PathEnd > OldEnd))
		{
			bNeedsRecord = true;
		}
	}

	if (bNeedsRecord)
	{
		MarkWaypointsDirty();
	}
	else if (bResized)
	{
		Shot->MarkPackageDirty();
	}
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
	// The active take drives from the curve only inside the recapture window; outside it the bake
	// drives the prim, exactly like every other take type. An inactive take reaches here only as the
	// timeline's preview take, with no bake of its own composed, so its waypoints are all it can show.
	if (IsTakeActive() ? !NeedsRecapture() : !IsPreviewed())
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
 * Samples the CURVE rather than reading the actor back, so the recorded path is the authored one
 * regardless of what else posed the actor this frame. Rotation comes from the curve too on a
 * section that drives it, and from the actor as-is on one that does not.
 */
class FWaypointCaptureWorker
{
public:
	explicit FWaypointCaptureWorker(UTheatreWaypointTake* InTake);
	~FWaypointCaptureWorker();

	bool IsValid() const { return bValid; }

	/** Destroy without writing anything. */
	void Discard() { bDiscarded = true; }

private:
	void TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame);
	void PlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState);

	/** Push the recorded samples onto their sections and author the USD take. */
	void WriteOut(UTheatreWaypointTake* Take);

	/** The pose the recording holds for Frame, from the curve. False outside every section. */
	static bool SampleFrame(UTheatreWaypointTake* Take, FFrameNumber Frame, FTransformInfo& OutInfo);

	/** Weak: the take owns this worker, and a take being destroyed must not be written to. */
	TWeakObjectPtr<UTheatreWaypointTake> WeakTake;
	TMap<FFrameNumber, FTransformInfo> RecordedData;
	FDelegateHandle TimeChangedHandle;
	FDelegateHandle PlaybackStateHandle;
	bool bValid = false;
	bool bDiscarded = false;
};

FWaypointCaptureWorker::FWaypointCaptureWorker(UTheatreWaypointTake* InTake)
	: WeakTake(InTake)
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!InTake || !Timeline || !InTake->GetParentShot())
	{
		return;
	}

	TimeChangedHandle = Timeline->OnTheatreTimeChanged.AddRaw(this, &FWaypointCaptureWorker::TimelineTick);
	PlaybackStateHandle = Timeline->OnTheatrePlaybackStateChanged.AddRaw(this, &FWaypointCaptureWorker::PlaybackStateChanged);
	Timeline->AddFrameExactHold();	// samples every OnTheatreTimeChanged: playback must not drop frames while recording
	SViewportStatusMessage::CreateStatusMessageWidget(this, FText::FromString("Recording waypoint motion"));
	bValid = true;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Capture STARTED"), *LogPrim(InTake));
}

FWaypointCaptureWorker::~FWaypointCaptureWorker()
{
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnTheatreTimeChanged.Remove(TimeChangedHandle);
		Timeline->OnTheatrePlaybackStateChanged.Remove(PlaybackStateHandle);
		if (bValid)
		{
			Timeline->RemoveFrameExactHold();
		}
	}

	SViewportStatusMessage::RemoveStatusMessageWidget(this);

	UTheatreWaypointTake* Take = WeakTake.Get();
	if (!bValid || !Take)
	{
		return;
	}

	// Only an active take's bake may be composed, so a take deactivated mid-pass writes nothing.
	if (bDiscarded || !Take->IsTakeActive())
	{
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] Capture DISCARDED - the take was deactivated or removed mid-pass; nothing written, the take stays dirty"),
			*LogPrim(Take));
	}
	else if (RecordedData.Num() > 0)
	{
		WriteOut(Take);
	}
	else
	{
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] Capture STOPPED with no samples - nothing written, the take stays dirty"), *LogPrim(Take));
	}
}

void FWaypointCaptureWorker::PlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState)
{
	if (NewState != ETheatrePlaybackState::Stopped)
	{
		return;
	}

	if (UTheatreWaypointTake* Take = WeakTake.Get())
	{
		Take->HandleCaptureStopped();
	}
}

void FWaypointCaptureWorker::TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame)
{
	UTheatreWaypointTake* Take = WeakTake.Get();
	if (!Take)
	{
		return;
	}

	FTransformInfo Info;
	if (SampleFrame(Take, CurrentFrame, Info))
	{
		RecordedData.Add(CurrentFrame, Info);
	}
}

bool FWaypointCaptureWorker::SampleFrame(UTheatreWaypointTake* Take, FFrameNumber Frame, FTransformInfo& OutInfo)
{
	const int32 SectionIndex = Take->FindSectionForFrame(Frame);
	if (SectionIndex == INDEX_NONE)
	{
		return false;
	}

	OutInfo.Location = Take->SampleCurveAtFrame(SectionIndex, Frame);

	// Path rotation comes from the curve for the same reason Location does: the recording must not
	// depend on whether Evaluate happened to run first this frame. Falls back to the prim's own
	// orientation on a section that does not drive rotation.
	if (!Take->SampleRotationAtFrame(SectionIndex, Frame, OutInfo.Rotation))
	{
		if (const AActor* Actor = Take->ResolveTargetActor())
		{
			OutInfo.Rotation = Actor->GetActorRotation();
		}
	}
	return true;
}

void FWaypointCaptureWorker::WriteOut(UTheatreWaypointTake* Take)
{
	UTheatreShots* Shot = Take->GetParentShot();
	if (!Shot)
	{
		return;
	}

	// A play from a section's start never broadcasts that frame (UTheatreTimeline::Tick increments before it
	// broadcasts), so the recording begins one frame in and USD would hold that pose over the start frame too: a
	// frozen first frame. The curve gives the start frame exactly, as it gives every recorded one.
	for (int32 i = 0; i < Take->GetNumSections(); ++i)
	{
		const FTheatreWaypointSection* Section = Take->GetSection(i).GetPtr<FTheatreWaypointSection>();
		if (!Section || RecordedData.Contains(Section->StartFrame) || !RecordedData.Contains(Section->StartFrame + 1))
		{
			continue;
		}
		FTransformInfo Info;
		if (SampleFrame(Take, Section->StartFrame, Info))
		{
			RecordedData.Add(Section->StartFrame, Info);
		}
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

	// The rotation track is authored either way: the section's driven rotation where it drives one,
	// otherwise the prim's own orientation as played. save_animation picks the rotation convention
	// itself from the prim type.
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

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Take %s"), *LogPrim(this),
		bNewActive
			? TEXT("ACTIVATED - its bake is composed; drives this prim on play, records while dirty")
			: TEXT("DEACTIVATED - its bake is evicted; no evaluation, no recording, no edits"));

	if (!bNewActive)
	{
		DiscardCapture();
	}

	if (UTheatreShots* Shot = GetParentShot())
	{
		if (bNewActive)
		{
			// A take never baked has nothing to compose; the curve drives it while it is dirty.
			const FString CurrentTake = GetTakeFilePath();
			if (!CurrentTake.IsEmpty())
			{
				UTheatreStatics::ActivateTake(Shot->GetShotLayoutLayerPath(), CurrentTake);
				AuthoredTakePaths.AddUnique(CurrentTake);
			}
		}
		else
		{
			// Every file this take has authored, so no trail of it outlives the deactivation. The
			// current take path is kept, which is what the next activation composes again.
			RemoveAnimationPayload();
		}
	}

	OnActiveStateChanged.Broadcast();
}

void UTheatreWaypointTake::OnRemovedFromShot()
{
	Super::OnRemovedFromShot();

	UE_LOG(LogTheatreWaypoint, Display,
		TEXT("[%s] Take REMOVED from shot - deactivated, no longer records, editing torn down"),
		*LogPrim(this));

	OnTakeRemoved.Broadcast();
}

void UTheatreWaypointTake::OnAddedToShot()
{
	Super::OnAddedToShot();

	if (Sections.Num() == 0)
	{
		AddSection();
	}
}

void UTheatreWaypointTake::OnPlaybackStarted()
{
	// Before anything reads the sections: a shot lengthened since the last edit would otherwise
	// stop the recording at the old section end, and decide completeness against it.
	SyncSectionsToShot();

	const bool bEmpty = IsTakeEmpty();
	const bool bRecapture = NeedsRecapture();
	const FString BakedTake = GetTakeFilePath();

	// Another take of this prim is on screen as a preview. Recording this one would capture motion
	// the user cannot see, so the prim sits this pass out.
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const UTheatreTakeBase* Preview = Timeline ? Timeline->GetPreviewTake() : nullptr;
	const bool bPreviewingOther = Preview && Preview != this
		&& Preview->GetParentShot() == GetParentShot()
		&& Preview->GetParentPrimPath() == GetParentPrimPath();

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
		: (bPreviewingOther
			? TEXT("SUPPRESSED - an inactive take of this prim is being previewed; nothing recorded")
			: (bRecapture
				? TEXT("RECORDING - the curve drives the prim and is captured to USD")
				: TEXT("BAKE - USD drives the prim, Evaluate stands down")));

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
	if (!bEmpty && !bPreviewingOther && bRecapture && !CaptureWorker.IsValid())
	{
		CaptureWorker = MakeShared<FWaypointCaptureWorker>(this);
	}
}

void UTheatreWaypointTake::HandleCaptureStopped()
{
	if (!CaptureWorker.IsValid())
	{
		return;
	}

	// Destruction is what finalizes the recording and writes the take out - and that write resyncs
	// the USD stage, rebuilds generated assets and saves packages. This arrives from inside
	// UTheatreTimeline::Tick's fixed-step loop (Pause() is called from it), so doing all of that
	// here tears down and rebuilds timeline widgets while the tick owning them is still running.
	// Hand it to the next tick instead.
	//
	// The identity check covers playback restarting before the deferred reset lands: without it,
	// this would finalize whatever worker happens to be current rather than the one it was queued
	// for. Pending is compared, never dereferenced.
	const FWaypointCaptureWorker* Pending = CaptureWorker.Get();
	TWeakObjectPtr<UTheatreWaypointTake> WeakThis(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Pending](float) -> bool
	{
		UTheatreWaypointTake* Take = WeakThis.Get();
		if (Take && Take->CaptureWorker.Get() == Pending)
		{
			Take->CaptureWorker.Reset();
		}
		return false;
	}));
}

void UTheatreWaypointTake::DiscardCapture()
{
	if (CaptureWorker.IsValid())
	{
		CaptureWorker->Discard();
		CaptureWorker.Reset();
	}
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

void UTheatreWaypointTake::RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate)
{
	Sections.Reset();
	CurveCache.Reset();
	for (const FTheatreSceneDataSection& In : Record.Sections)
	{
		FTheatreWaypointSection Section;
		FillSceneDataSection(Section, In, FrameRate);
		Sections.Add(TInstancedStruct<FTheatreWaypointSection>::Make(Section));
	}
	AuthoredTakePaths = Record.AuthoredFiles;
	SceneDataWaypointPayload = Record.WaypointPayload;
	SceneDataWaypointPayloadVersion = Record.WaypointPayloadVersion;
}
