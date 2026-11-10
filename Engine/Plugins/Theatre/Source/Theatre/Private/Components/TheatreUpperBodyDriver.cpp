// Copyright 2026 Mihira Visual Labs

#include "Components/TheatreUpperBodyDriver.h"

#include "Blocking/TheatreUpperBody.h"

UTheatreUpperBodyDriver::UTheatreUpperBodyDriver()
{
	// Written by its owner (the bake) between ticks; it never ticks itself.
	PrimaryComponentTick.bCanEverTick = false;
	bAutoActivate = true;
	FingerCurls.Init(0.0, TheatreUpperBody::GNumFingers);
}

void UTheatreUpperBodyDriver::SetTrack(TSharedPtr<const TheatreUpperBody::FTrack> InTrack)
{
	Track = MoveTemp(InTrack);
	ResetPose();
}

void UTheatreUpperBodyDriver::Evaluate(double Seconds, const TheatreUpperBody::FFrameInput& In, TheatreUpperBody::FPose& OutPose)
{
	if (!Track.IsValid())
	{
		OutPose = TheatreUpperBody::FPose();
		ResetPose();
		return;
	}
	OutPose = TheatreUpperBody::Evaluate(*Track, Seconds, In);
	ApplyPose(OutPose);
}

void UTheatreUpperBodyDriver::ApplyPose(const TheatreUpperBody::FPose& Pose)
{
	HandGoalL = Pose.HandGoal[0];
	HandGoalR = Pose.HandGoal[1];
	HandAlphaL = FMath::Clamp(Pose.HandAlpha[0], 0.0f, 1.0f);
	HandAlphaR = FMath::Clamp(Pose.HandAlpha[1], 0.0f, 1.0f);
	FingerCurls.Init(0.0, TheatreUpperBody::GNumFingers);
	for (int32 I = 0; I < TheatreUpperBody::GNumFingers && I < Pose.Curls.Num(); ++I)
	{
		FingerCurls[I] = FMath::Clamp(static_cast<double>(Pose.Curls[I]), 0.0, 1.0);
	}
	RifleAimYaw = Pose.AimYawDeg;
	RifleAimPitch = Pose.AimPitchDeg;
	RifleAimAlpha = FMath::Clamp(Pose.AimAlpha, 0.0f, 1.0f);
	AimOffsetIndex = Pose.AimOffsetIndex;
	UpperBodyLayerWeight = FMath::Clamp(Pose.LayerWeight, 0.0f, 1.0f);
}

void UTheatreUpperBodyDriver::ResetPose()
{
	ApplyPose(TheatreUpperBody::FPose());
	UpperBodyLayerWeight = 0.0f;
}
