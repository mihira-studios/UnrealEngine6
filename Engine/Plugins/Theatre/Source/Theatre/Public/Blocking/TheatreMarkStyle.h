// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

/**
 * The ONE place the viewport look of a route's marks and of the lines between them is defined.
 *
 * Extracted from the GenAnim path component (TheatreGenAnimEditor: TheatreGenAnimPathComponent.cpp /
 * TheatreGenAnimEditorSubsystem.cpp) so that the GenAnim display and choreoGRAPH (the Route editor and the ghost
 * proposal) share one set of constants and one drawing routine. Header-only on purpose: GenAnim draws through an
 * FPrimitiveDrawInterface, choreoGRAPH through a ULineBatchComponent, and the two have different DrawLine
 * signatures - each caller hands the routines a small "emit one line" callable instead.
 *
 * Emit callable shape: Emit(const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness).
 * Changing a number here changes both displays.
 */
namespace TheatreMarkStyle
{
	// ---- line thickness (screen units) ----
	inline constexpr float SolidLineThickness = 3.f;
	inline constexpr float TemplatedLineThickness = 2.f;
	inline constexpr float ProximityLineThickness = 2.5f;

	/** Dash / gap length in UE cm for the templated and ghost styles. */
	inline constexpr float DashLengthCm = 40.f;
	inline constexpr float GapLengthCm = 25.f;

	// ---- mark disc ----
	/** Radius of the flat ground ring drawn at each mark, UE cm. */
	inline constexpr float MarkDiscRadiusCm = 25.f;
	/** Segments used to approximate the ring. */
	inline constexpr int32 DiscSegments = 20;
	inline constexpr float MarkRingThickness = 2.f;
	/** A selected mark gets a second, larger ring in SelectedMarkOutline. */
	inline constexpr float SelectedOutlineScale = 1.25f;
	inline constexpr float SelectedOutlineThickness = 1.5f;

	// ---- ghost dimming ----
	/** The ghost entry's line colour is the solid colour at this opacity ... */
	inline constexpr float GhostEntryOpacity = 0.5f;
	/** ... and the ghost dashes are drawn at their colour's alpha times this. */
	inline constexpr float GhostDashOpacityScale = 0.55f;

	// ---- colours ----
	/** The fresh, carded / accepted trajectory: solid violet. */
	inline const FLinearColor SolidColour = FLinearColor(FColor::FromHex(TEXT("#8B5CF6")));
	/** Templated trajectory (grey, dashed). */
	inline const FLinearColor TemplatedColour = FLinearColor(FColor::FromHex(TEXT("#C9CDD6")));
	/** Alert red: proximity lines, an unrecognised mark kind. */
	inline const FLinearColor AlertColour = FLinearColor(FColor::FromHex(TEXT("#FF6B6B")));
	inline const FLinearColor ProximityColour = AlertColour;
	inline const FLinearColor SelectedMarkOutline = FLinearColor::White;

	/** Mark ring colour per kind. */
	inline const FLinearColor MarkStartColour = TemplatedColour;
	inline const FLinearColor MarkPassColour = FLinearColor(FColor::FromHex(TEXT("#B9A2FA")));
	inline const FLinearColor MarkStopGoalColour = SolidColour;
	inline const FLinearColor MarkUnknownColour = AlertColour;

	/**
	 * choreoGRAPH-only meaning that GenAnim has no colour for (GenAnim never shows a warning): a planned jump / drop that carries a
	 * warning. It sits in this file so the whole palette is in one place; GenAnim does not use it.
	 */
	inline const FLinearColor WarningColour = FLinearColor(1.00f, 0.70f, 0.15f, 1.f);

	/** The ghost entry's line colour (the carded take's solid colour, dimmed) - what a ghost trajectory is built from. */
	inline FLinearColor GhostEntryColour()
	{
		return SolidColour.CopyWithNewOpacity(GhostEntryOpacity);
	}

	/** The colour a ghost dash is actually drawn in, from the entry's line colour. */
	inline FLinearColor GhostDashColour(const FLinearColor& LineColour)
	{
		return LineColour.CopyWithNewOpacity(LineColour.A * GhostDashOpacityScale);
	}

	/** Solid polyline, one segment per pair of points. */
	template <typename TEmit>
	void EmitSolidPolyline(const TArray<FVector>& Polyline, const FLinearColor& Colour, TEmit&& Emit)
	{
		for (int32 i = 0; i + 1 < Polyline.Num(); ++i)
		{
			Emit(Polyline[i], Polyline[i + 1], Colour, SolidLineThickness);
		}
	}

	/**
	 * Dashed polyline. Manual dash/gap stipple: walk the polyline by arc length and alternate visible/blank runs, since neither
	 * FPrimitiveDrawInterface nor ULineBatchComponent has a native dashed-line primitive. Colour is the final colour of the dashes.
	 */
	template <typename TEmit>
	void EmitDashedPolyline(const TArray<FVector>& Polyline, const FLinearColor& Colour, TEmit&& Emit)
	{
		bool bDrawing = true;
		float Remaining = DashLengthCm;
		for (int32 i = 0; i + 1 < Polyline.Num(); ++i)
		{
			FVector Segment = Polyline[i + 1] - Polyline[i];
			float SegmentLength = Segment.Size();
			if (SegmentLength <= KINDA_SMALL_NUMBER)
			{
				continue;
			}
			const FVector Direction = Segment / SegmentLength;
			FVector Cursor = Polyline[i];

			while (SegmentLength > KINDA_SMALL_NUMBER)
			{
				const float Step = FMath::Min(Remaining, SegmentLength);
				const FVector Next = Cursor + Direction * Step;
				if (bDrawing)
				{
					Emit(Cursor, Next, Colour, TemplatedLineThickness);
				}
				Cursor = Next;
				SegmentLength -= Step;
				Remaining -= Step;
				if (Remaining <= KINDA_SMALL_NUMBER)
				{
					bDrawing = !bDrawing;
					Remaining = bDrawing ? DashLengthCm : GapLengthCm;
				}
			}
		}
	}

	/**
	 * One mark: a flat ring on the ground plane (Z held at the mark's own height), readable from any camera angle without a mesh.
	 * A selected mark gets a larger white outline ring around it.
	 */
	template <typename TEmit>
	void EmitMarkDisc(const FVector& Location, const FLinearColor& Colour, bool bSelected, float Radius, TEmit&& Emit)
	{
		FVector Prev = Location + FVector(Radius, 0.f, 0.f);
		for (int32 i = 1; i <= DiscSegments; ++i)
		{
			const float Angle = (2.f * PI) * (static_cast<float>(i) / DiscSegments);
			const FVector Next = Location + FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), 0.f);
			Emit(Prev, Next, Colour, MarkRingThickness);
			Prev = Next;
		}

		if (bSelected)
		{
			const float OutlineRadius = Radius * SelectedOutlineScale;
			FVector PrevOutline = Location + FVector(OutlineRadius, 0.f, 0.f);
			for (int32 i = 1; i <= DiscSegments; ++i)
			{
				const float Angle = (2.f * PI) * (static_cast<float>(i) / DiscSegments);
				const FVector NextOutline = Location + FVector(OutlineRadius * FMath::Cos(Angle), OutlineRadius * FMath::Sin(Angle), 0.f);
				Emit(PrevOutline, NextOutline, SelectedMarkOutline, SelectedOutlineThickness);
				PrevOutline = NextOutline;
			}
		}
	}

	/** Doc 100 G5: below this (UE cm) a ground mark's stored point and its ring on the terrain read as one place - no drop line. */
	inline constexpr float GroundDropMinCm = 2.f;

	/**
	 * Doc 100 G5 (Follow ground): where a prop mark's ring is drawn. A ground mark's stored Z is ignored by the bake, so with the
	 * preview's terrain height (GroundZ, the prop's origin there) the ring sits at (X, Y, GroundZ); without one (a free mark, or no
	 * preview yet) at the stored location, as before.
	 */
	inline FVector GroundRingLocation(const FVector& MarkLocation, const TOptional<double>& GroundZ)
	{
		return GroundZ.IsSet() ? FVector(MarkLocation.X, MarkLocation.Y, GroundZ.GetValue()) : MarkLocation;
	}

	/**
	 * Doc 100 G5: a thin dashed vertical line from a ground mark's stored point (where its handle is dragged) to its ring on the
	 * terrain, in Colour (templated thickness), so the handle and the ring read as one mark. Nothing when they are within
	 * GroundDropMinCm of each other.
	 */
	template <typename TEmit>
	void EmitGroundDropLine(const FVector& StoredLocation, const FVector& RingLocation, const FLinearColor& Colour, TEmit&& Emit)
	{
		if (FVector::Dist(StoredLocation, RingLocation) < GroundDropMinCm)
		{
			return;
		}
		EmitDashedPolyline(TArray<FVector>{ StoredLocation, RingLocation }, Colour, Emit);
	}

	/** Length of the camera glyph's frustum lines and its half-width at the far end, UE cm (doc 93 K7). */
	inline constexpr float CameraGlyphLengthCm = 60.f;
	inline constexpr float CameraGlyphHalfWidthCm = 22.f;

	/**
	 * A camera mark's aim (doc 93 K7; choreoGRAPH only): a small wire frustum from Location along Forward (UE, any length > 0) - four
	 * edges and the far rectangle - in Colour. Up is world +Z (a level camera, as the v1 camera bake has no roll); a Forward within
	 * 1 degree of vertical draws nothing (the v1 bake refuses such an aim anyway).
	 */
	template <typename TEmit>
	void EmitCameraGlyph(const FVector& Location, const FVector& Forward, const FLinearColor& Colour, TEmit&& Emit)
	{
		const FVector F = Forward.GetSafeNormal();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, F);
		if (F.IsNearlyZero() || Right.Size() < FMath::Sin(FMath::DegreesToRadians(1.f)))
		{
			return;
		}
		const FVector R = Right.GetSafeNormal() * CameraGlyphHalfWidthCm;
		const FVector U = FVector::CrossProduct(F, Right.GetSafeNormal()) * (CameraGlyphHalfWidthCm * 0.6f);
		const FVector Far = Location + F * CameraGlyphLengthCm;
		const FVector Corners[4] = { Far + R + U, Far - R + U, Far - R - U, Far + R - U };
		for (int32 i = 0; i < 4; ++i)
		{
			Emit(Location, Corners[i], Colour, MarkRingThickness);
			Emit(Corners[i], Corners[(i + 1) % 4], Colour, MarkRingThickness);
		}
		Emit(Far + U, Far + U * 1.8f, Colour, MarkRingThickness); // the "up" tick, so the glyph reads the right way round
	}
}
