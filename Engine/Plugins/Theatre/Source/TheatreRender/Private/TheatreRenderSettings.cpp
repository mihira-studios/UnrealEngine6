// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRenderSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TheatreRenderSettings)

namespace
{
	const TCHAR* ModeName(ETheatreRenderResolutionMode Mode)
	{
		switch (Mode)
		{
		case ETheatreRenderResolutionMode::FitWidth:  return TEXT("FitWidth");
		case ETheatreRenderResolutionMode::FitHeight: return TEXT("FitHeight");
		case ETheatreRenderResolutionMode::Explicit:  return TEXT("Explicit");
		}
		return TEXT("?");
	}

	int32 RoundDimension(double Value, bool bRoundToEven)
	{
		return bRoundToEven ? FMath::RoundToInt(Value / 2.0) * 2 : FMath::RoundToInt(Value);
	}
}

bool TheatreRender::ResolveOutputResolution(const FTheatreRenderResolutionPolicy& Policy,
	double SensorWidth, double SensorHeight, FIntPoint& OutResolution, FString& OutError)
{
	if (Policy.Mode == ETheatreRenderResolutionMode::Explicit)
	{
		const FIntPoint Size = Policy.Explicit;
		if (Size.X <= 0 || Size.Y <= 0)
		{
			OutError = FString::Printf(TEXT("Explicit resolution %d x %d is not positive."), Size.X, Size.Y);
			return false;
		}
		if (Policy.bRoundToEven && (Size.X % 2 != 0 || Size.Y % 2 != 0))
		{
			OutError = FString::Printf(TEXT("Explicit resolution %d x %d is odd while RoundToEven is on; set an even size or turn RoundToEven off."), Size.X, Size.Y);
			return false;
		}
		OutResolution = Size;
		return true;
	}

	if (Policy.Anchor < 2)
	{
		OutError = FString::Printf(TEXT("%s anchor %d is below 2."), ModeName(Policy.Mode), Policy.Anchor);
		return false;
	}
	if (!FMath::IsFinite(SensorWidth) || !FMath::IsFinite(SensorHeight) || SensorWidth <= 0.0 || SensorHeight <= 0.0)
	{
		OutError = FString::Printf(TEXT("%s needs a positive camera filmback; got %f x %f mm."), ModeName(Policy.Mode), SensorWidth, SensorHeight);
		return false;
	}

	const bool bFitWidth = Policy.Mode == ETheatreRenderResolutionMode::FitWidth;
	const double Derived = bFitWidth
		? Policy.Anchor * SensorHeight / SensorWidth
		: Policy.Anchor * SensorWidth / SensorHeight;
	const int32 DerivedPixels = RoundDimension(Derived, Policy.bRoundToEven);
	if (DerivedPixels < 2)
	{
		OutError = FString::Printf(TEXT("%s anchor %d with filmback %f x %f mm derives %d px."), ModeName(Policy.Mode), Policy.Anchor, SensorWidth, SensorHeight, DerivedPixels);
		return false;
	}

	OutResolution = bFitWidth ? FIntPoint(Policy.Anchor, DerivedPixels) : FIntPoint(DerivedPixels, Policy.Anchor);
	return true;
}

FTheatreRenderResolutionPolicy UTheatreRenderSettings::GetResolutionPolicy() const
{
	FTheatreRenderResolutionPolicy Policy;
	Policy.Mode = ResolutionMode;
	Policy.Anchor = ResolutionAnchor;
	Policy.Explicit = ExplicitResolution;
	Policy.bRoundToEven = bRoundToEven;
	return Policy;
}

FString UTheatreRenderSettings::GetRenderLevelPackageName() const
{
	return RenderLevel.IsNull()
		? FString(TEXT("/Engine/Maps/Templates/Template_Default"))
		: RenderLevel.GetLongPackageName();
}
