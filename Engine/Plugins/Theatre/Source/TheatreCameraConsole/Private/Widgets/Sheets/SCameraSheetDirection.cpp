// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetDirection.h"

#include "FTheatreAppStyle.h"
#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraScrubStrip.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraSheetDirection"

namespace
{
	constexpr float PanRangeDeg = 180.f;
	constexpr float TiltRangeDeg = 90.f;
	constexpr float RollRangeDeg = 45.f;
	constexpr float DollyRangeM = 40.f;
	constexpr float TruckRangeM = 40.f;
	constexpr float PedestalRangeM = 8.f;

	// Design units are metres for position; UE world units are centimetres.
	constexpr float MetresToCm = 100.f;
}

void SCameraSheetDirection::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	if (const AActor* Actor = State->CameraActor.Get())
	{
		InitialRotation = Actor->GetActorRotation();
	}

	auto MakeRotRow = [this](int32 Axis, ELogicalParam Param, const FText& Label, const FText& AxisTag, float Range)
	{
		TSharedRef<SWidget> Strip = SNew(SCameraScrubStrip)
			.Label(Label)
			.AxisTag(AxisTag)
			.Suffix(LOCTEXT("DegSuffix", "°"))
			.MinValue_Lambda([this, Param, Range]() { return GetAxisLimitMin(Param, Range); })
			.MaxValue_Lambda([this, Param, Range]() { return GetAxisLimitMax(Param, Range); })
			.StepSize(1.f)
			.Value_Lambda([this, Axis]() { return GetRotationComponent(Axis); })
			.OnValueChanged_Lambda([this, Axis](float V) { OnRotationChanged(V, Axis); });
		return MakeRow(Strip, Axis, /*bIsRotation*/ true);
	};
	auto MakeLocRow = [this](int32 Axis, ELogicalParam Param, const FText& Label, const FText& AxisTag, float Range)
	{
		TSharedRef<SWidget> Strip = SNew(SCameraScrubStrip)
			.Label(Label)
			.AxisTag(AxisTag)
			.Suffix(LOCTEXT("MetreSuffix", " m"))
			.MinValue_Lambda([this, Param, Range]() { return GetAxisLimitMin(Param, Range); })
			.MaxValue_Lambda([this, Param, Range]() { return GetAxisLimitMax(Param, Range); })
			.StepSize(0.1f)
			.Value_Lambda([this, Axis]() { return GetLocationComponent(Axis); })
			.OnValueChanged_Lambda([this, Axis](float V) { OnLocationChanged(V, Axis); });
		return MakeRow(Strip, Axis, /*bIsRotation*/ false);
	};

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeRotRow(0, ELogicalParam::Pan, LOCTEXT("Pan", "Pan"), LOCTEXT("PanAxis", "Rot Z"), PanRangeDeg) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeRotRow(1, ELogicalParam::Tilt, LOCTEXT("Tilt", "Tilt"), LOCTEXT("TiltAxis", "Rot X"), TiltRangeDeg) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeRotRow(2, ELogicalParam::Roll, LOCTEXT("Roll", "Roll"), LOCTEXT("RollAxis", "Rot Y"), RollRangeDeg) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeLocRow(0, ELogicalParam::Dolly, LOCTEXT("Dolly", "Dolly"), LOCTEXT("DollyAxis", "Y"), DollyRangeM) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeLocRow(1, ELogicalParam::Truck, LOCTEXT("Truck", "Truck"), LOCTEXT("TruckAxis", "X"), TruckRangeM) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ MakeLocRow(2, ELogicalParam::Pedestal, LOCTEXT("Pedestal", "Pedestal"), LOCTEXT("PedestalAxis", "Z"), PedestalRangeM) ]
	];
}

float SCameraSheetDirection::GetAxisLimitMin(ELogicalParam Param, float DefaultRange) const
{
	if (State.IsValid())
	{
		if (const FConsoleAxisLimit* Limit = State->AxisLimits.Find(Param))
		{
			if (Limit->bEnabled)
			{
				return Limit->Min;
			}
		}
	}
	return -DefaultRange;
}

float SCameraSheetDirection::GetAxisLimitMax(ELogicalParam Param, float DefaultRange) const
{
	if (State.IsValid())
	{
		if (const FConsoleAxisLimit* Limit = State->AxisLimits.Find(Param))
		{
			if (Limit->bEnabled)
			{
				return Limit->Max;
			}
		}
	}
	return DefaultRange;
}

TSharedRef<SWidget> SCameraSheetDirection::MakeRow(TSharedRef<SWidget> ScrubStrip, int32 Axis, bool bIsRotation)
{
	// Per explicit user request: Pan/Tilt/Roll (bIsRotation -- MakeRotRow's 3 callers, never
	// MakeLocRow's Dolly/Truck/Pedestal) disable and show "These are now overridden by tracking."
	// while Look Lock is on -- the native LookatTrackingSettings tick recomputes these same 3 axes
	// every frame regardless of anything dialled in here, so manual edits would be silently
	// overwritten a frame later (see FCameraLiveOperationContext::ApplyMovementAndRotation's own
	// analogous fix for the gamepad side of this). Driven by bLookLocked alone, live via _Lambda.
	const bool bCanBeOverridden = bIsRotation;

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			.IsEnabled_Lambda([this, bCanBeOverridden]() { return !bCanBeOverridden || !State->bLookLocked; })
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				ScrubStrip
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.Width(24.f)
				.Height(24.f)
				.CornerRadius(8.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Undo"))
				.OnClicked_Lambda([this, Axis, bIsRotation]()
				{
					return bIsRotation ? OnRevertRotation(Axis) : OnRevertLocation(Axis);
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Visibility_Lambda([this, bCanBeOverridden]()
			{
				return (bCanBeOverridden && State.IsValid() && State->bLookLocked) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text(LOCTEXT("DirectionOverrideNote", "These are now overridden by tracking."))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		];
}

float SCameraSheetDirection::GetRotationComponent(int32 Axis) const
{
	const AActor* Actor = State.IsValid() ? State->CameraActor.Get() : nullptr;
	if (!Actor)
	{
		return 0.f;
	}
	const FRotator Rot = Actor->GetActorRotation();
	return Axis == 0 ? Rot.Yaw : (Axis == 1 ? Rot.Pitch : Rot.Roll);
}

void SCameraSheetDirection::OnRotationChanged(float NewValue, int32 Axis)
{
	AActor* Actor = State.IsValid() ? State->CameraActor.Get() : nullptr;
	if (!Actor)
	{
		return;
	}
	FRotator Rot = Actor->GetActorRotation();
	if (Axis == 0) Rot.Yaw = NewValue;
	else if (Axis == 1) Rot.Pitch = NewValue;
	else Rot.Roll = NewValue;
	Actor->SetActorRotation(Rot);
	FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(Actor);
}

float SCameraSheetDirection::GetLocationComponent(int32 Axis) const
{
	return LocationOffset[Axis];
}

void SCameraSheetDirection::OnLocationChanged(float NewValue, int32 Axis)
{
	AActor* Actor = State.IsValid() ? State->CameraActor.Get() : nullptr;
	if (!Actor)
	{
		return;
	}

	const float DeltaMetres = NewValue - LocationOffset[Axis];
	LocationOffset[Axis] = NewValue;

	// Yaw-only basis for Dolly/Truck, same reasoning as the disabled panel's own Pose section: Pitch
	// and Roll are deliberately dropped so nudging stays on the horizontal plane regardless of tilt/
	// dutch angle. Pedestal is always world +Z.
	FVector Direction;
	if (Axis == 2)
	{
		Direction = FVector::UpVector;
	}
	else
	{
		const FQuat YawOnly = FRotator(0.f, Actor->GetActorRotation().Yaw, 0.f).Quaternion();
		Direction = (Axis == 0) ? YawOnly.GetForwardVector() : YawOnly.GetRightVector();
	}

	const FVector WorldDelta = Direction * (DeltaMetres * MetresToCm);

	// Per explicit user report ("Dolly/Truck/Pedestal in direction floating sheet doesn't work when
	// following is enabled"): while Follow is on, FCameraLiveOperationContext::ApplyMovementAndRotation
	// (or FCameraTakeRecordingContext::ApplyMotion during a take) recomputes the actor's location
	// EVERY tick from State->FollowOffset -- a plain SetActorLocation here, with no knowledge of that
	// offset, would just get silently overwritten the very next tick. Folding this same delta into
	// State->FollowOffset (the shared anchor both that per-tick recompute AND this sheet write into --
	// see CameraConsoleState.h's own comment) makes the edit stick instead.
	if (State.IsValid() && State->bFollowEnabled && State->TrackingTargetActor.IsValid())
	{
		State->FollowOffset += WorldDelta;
	}

	Actor->SetActorLocation(Actor->GetActorLocation() + WorldDelta);
	FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(Actor);
}

FReply SCameraSheetDirection::OnRevertRotation(int32 Axis)
{
	const float InitialValue = Axis == 0 ? InitialRotation.Yaw : (Axis == 1 ? InitialRotation.Pitch : InitialRotation.Roll);
	OnRotationChanged(InitialValue, Axis);
	return FReply::Handled();
}

FReply SCameraSheetDirection::OnRevertLocation(int32 Axis)
{
	// 0 IS "as this sheet found it" for Dolly/Truck/Pedestal -- see LocationOffset's comment.
	OnLocationChanged(0.f, Axis);
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
