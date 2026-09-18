// Copyright Mihira Visual Labs Pvt Ltd.

#include "CameraFinderGeometry.h"

namespace CameraFinderGeometry
{
	float GetDeliveryAspectRatio(EDeliveryAspectPreset Preset)
	{
		switch (Preset)
		{
		case EDeliveryAspectPreset::Aspect_16x9:  return 16.f / 9.f;
		case EDeliveryAspectPreset::Aspect_239x1: return 2.39f;
		case EDeliveryAspectPreset::Aspect_185x1: return 1.85f;
		case EDeliveryAspectPreset::Aspect_17x9:  return 17.f / 9.f;
		case EDeliveryAspectPreset::Aspect_2x1:   return 2.f;
		case EDeliveryAspectPreset::Aspect_4x3:   return 4.f / 3.f;
		case EDeliveryAspectPreset::Aspect_1x1:   return 1.f;
		default: return 16.f / 9.f;
		}
	}

	FText GetDeliveryAspectLabel(EDeliveryAspectPreset Preset)
	{
		switch (Preset)
		{
		case EDeliveryAspectPreset::Aspect_16x9:  return NSLOCTEXT("CameraFinderGeometry", "Aspect16x9", "16:9");
		case EDeliveryAspectPreset::Aspect_239x1: return NSLOCTEXT("CameraFinderGeometry", "Aspect239x1", "2.39:1");
		case EDeliveryAspectPreset::Aspect_185x1: return NSLOCTEXT("CameraFinderGeometry", "Aspect185x1", "1.85:1");
		case EDeliveryAspectPreset::Aspect_17x9:  return NSLOCTEXT("CameraFinderGeometry", "Aspect17x9", "17:9");
		case EDeliveryAspectPreset::Aspect_2x1:   return NSLOCTEXT("CameraFinderGeometry", "Aspect2x1", "2:1");
		case EDeliveryAspectPreset::Aspect_4x3:   return NSLOCTEXT("CameraFinderGeometry", "Aspect4x3", "4:3");
		case EDeliveryAspectPreset::Aspect_1x1:   return NSLOCTEXT("CameraFinderGeometry", "Aspect1x1", "1:1");
		default: return FText::GetEmpty();
		}
	}

	FText GetDeliveryAspectUseCase(EDeliveryAspectPreset Preset)
	{
		switch (Preset)
		{
		case EDeliveryAspectPreset::Aspect_16x9:  return NSLOCTEXT("CameraFinderGeometry", "UseCase16x9", "TV / streaming");
		case EDeliveryAspectPreset::Aspect_239x1: return NSLOCTEXT("CameraFinderGeometry", "UseCase239x1", "Anamorphic scope");
		case EDeliveryAspectPreset::Aspect_185x1: return NSLOCTEXT("CameraFinderGeometry", "UseCase185x1", "Flat theatrical");
		case EDeliveryAspectPreset::Aspect_17x9:  return NSLOCTEXT("CameraFinderGeometry", "UseCase17x9", "DCI 4K");
		case EDeliveryAspectPreset::Aspect_2x1:   return NSLOCTEXT("CameraFinderGeometry", "UseCase2x1", "Univisium");
		case EDeliveryAspectPreset::Aspect_4x3:   return NSLOCTEXT("CameraFinderGeometry", "UseCase4x3", "Archive");
		case EDeliveryAspectPreset::Aspect_1x1:   return NSLOCTEXT("CameraFinderGeometry", "UseCase1x1", "Social square");
		default: return FText::GetEmpty();
		}
	}

	const TArray<EDeliveryAspectPreset>& GetAllDeliveryAspectPresets()
	{
		static const TArray<EDeliveryAspectPreset> All = {
			EDeliveryAspectPreset::Aspect_16x9,
			EDeliveryAspectPreset::Aspect_239x1,
			EDeliveryAspectPreset::Aspect_185x1,
			EDeliveryAspectPreset::Aspect_17x9,
			EDeliveryAspectPreset::Aspect_2x1,
			EDeliveryAspectPreset::Aspect_4x3,
			EDeliveryAspectPreset::Aspect_1x1
		};
		return All;
	}

	FBox2D FitAspectBoxInside(const FBox2D& OuterBox, float AspectW, float AspectH)
	{
		if (AspectH <= 0.f)
		{
			return OuterBox;
		}

		const FVector2D OuterSize = OuterBox.GetSize();
		if (OuterSize.X <= 0.f || OuterSize.Y <= 0.f)
		{
			return OuterBox;
		}

		const float TargetRatio = AspectW / AspectH;
		const float OuterRatio = OuterSize.X / OuterSize.Y;

		FVector2D FittedSize;
		if (TargetRatio >= OuterRatio)
		{
			// Target is wider (relative to its height) than the outer box -- fits to full width.
			FittedSize = FVector2D(OuterSize.X, OuterSize.X / TargetRatio);
		}
		else
		{
			// Target is taller/narrower -- fits to full height.
			FittedSize = FVector2D(OuterSize.Y * TargetRatio, OuterSize.Y);
		}

		const FVector2D Center = OuterBox.GetCenter();
		const FVector2D HalfSize = FittedSize * 0.5f;
		return FBox2D(Center - HalfSize, Center + HalfSize);
	}

	FBox2D ComputeInsetBox(const FBox2D& OuterBox, float InsetFraction)
	{
		const FVector2D Size = OuterBox.GetSize();
		const FVector2D Inset(Size.X * InsetFraction, Size.Y * InsetFraction);
		return FBox2D(OuterBox.Min + Inset, OuterBox.Max - Inset);
	}

	void AppendCornerTickLines(const FBox2D& Box, float TickLength, TArray<TPair<FVector2D, FVector2D>>& OutSegments)
	{
		const FVector2D& Min = Box.Min;
		const FVector2D& Max = Box.Max;

		// Top-left
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Min.X, Min.Y), FVector2D(Min.X + TickLength, Min.Y)));
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Min.X, Min.Y), FVector2D(Min.X, Min.Y + TickLength)));
		// Top-right
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Max.X, Min.Y), FVector2D(Max.X - TickLength, Min.Y)));
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Max.X, Min.Y), FVector2D(Max.X, Min.Y + TickLength)));
		// Bottom-left
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Min.X, Max.Y), FVector2D(Min.X + TickLength, Max.Y)));
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Min.X, Max.Y), FVector2D(Min.X, Max.Y - TickLength)));
		// Bottom-right
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Max.X, Max.Y), FVector2D(Max.X - TickLength, Max.Y)));
		OutSegments.Add(TPair<FVector2D, FVector2D>(FVector2D(Max.X, Max.Y), FVector2D(Max.X, Max.Y - TickLength)));
	}

	float ComputeHFOVDegrees(float SensorWidthMm, float FocalLengthMm)
	{
		if (SensorWidthMm <= 0.f || FocalLengthMm <= 0.f)
		{
			return 0.f;
		}
		return FMath::RadiansToDegrees(2.f * FMath::Atan(SensorWidthMm / (2.f * FocalLengthMm)));
	}

	void ComputeDepthOfFieldRange(float FocalLengthMm, float ApertureFStop, float SensorWidthMm,
		float FocusDistance, float& OutNear, float& OutFar, bool& OutFarIsInfinite)
	{
		OutNear = 0.f;
		OutFar = 0.f;
		OutFarIsInfinite = false;

		if (FocalLengthMm <= 0.f || ApertureFStop <= 0.f || SensorWidthMm <= 0.f || FocusDistance <= 0.f)
		{
			return;
		}

		// FocusDistance arrives in whatever unit the caller uses (this codebase: cm) -- CoC/FocalLength
		// are in mm, so convert FocalLength into FocusDistance's unit up front rather than converting
		// FocusDistance into mm, since callers want the result back in their own unit too.
		const float CoC = SensorWidthMm / 1500.f;
		const float Hyperfocal = (FocalLengthMm * FocalLengthMm) / (ApertureFStop * CoC) + FocalLengthMm; // mm

		// Convert mm -> cm (this module's FocusDistance unit) so every term matches FocusDistance's unit.
		const float HyperfocalCm = Hyperfocal / 10.f;
		const float FocalLengthCm = FocalLengthMm / 10.f;

		OutNear = (HyperfocalCm * FocusDistance) / (HyperfocalCm + (FocusDistance - FocalLengthCm));

		if (FocusDistance >= HyperfocalCm)
		{
			OutFarIsInfinite = true;
		}
		else
		{
			OutFar = (HyperfocalCm * FocusDistance) / (HyperfocalCm - (FocusDistance - FocalLengthCm));
		}
	}
}
