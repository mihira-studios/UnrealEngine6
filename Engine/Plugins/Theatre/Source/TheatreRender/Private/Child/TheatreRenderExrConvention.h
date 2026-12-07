// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace TheatreRender::Child
{
	/**
	 * Rewrite one MRQ multi-part EXR in place to the Theatre conventions (lead, 2026-10-01: "5. yes and yes"; ADR 59):
	 *  - part "FinalImage" -> part "beauty", channels "beauty.R/G/B/A";
	 *  - part "depth" (RGBA float32 from the post-process pass) -> ONE float32 channel "depth.Z" (from depth.R);
	 *  - a "Deferred_" renderer prefix on part and channel names (added by MRQ when the branch also has the Object ID
 *    node) is stripped first, so "Deferred_depth" / "Deferred_normal" become "depth" / "normal";
 *  - every other part (normal, the Cryptomatte parts "beauty_ObjectID00..02") is copied unchanged, header metadata included.
	 * Compression, windows and all other header attributes are preserved. Writes a sibling temp file, then replaces the
	 * original, so a failure never leaves a half-written frame. The replace is covered by ADR 59's carve-out (files this run
	 * created, in its own v###, before render_result.json).
	 *
	 * Why a post-step (main agent's decision): MRQ has no setting for either convention. The only LayerNameOverride setter is
	 * the burn-in widget node (MovieGraphWidgetRendererBaseNode.cpp:266), and the EXR writer writes every channel a pass
	 * provides (MoviePipelineEXROutput.cpp:507-517).
	 */
	/** Depth at or beyond this (cm) is the sky / far plane (Unreal writes ~1e13 there), not geometry. */
	inline constexpr float DepthSkyCm = 1.0e10f;

	/** The nearest and farthest geometry depth (cm) of one or more frames; sky excluded. Empty until one pixel is added. */
	struct FDepthRange
	{
		float Near = TNumericLimits<float>::Max();
		float Far = TNumericLimits<float>::Lowest();

		bool IsEmpty() const { return Near > Far; }
		void Add(const FDepthRange& Other) { Near = FMath::Min(Near, Other.Near); Far = FMath::Max(Far, Other.Far); }
	};

	/**
	 * The viewable depth used by the EXR "depth_preview" layer and the depth PNG: linear in INVERSE depth over the shot's
	 * range, 1 = InRange.Near (white) .. 0 = InRange.Far, and 0 for the sky. Inverse, not linear: a shot spans metres to
	 * kilometres (sq01: 5.6 m .. 2.2 km), and linear over that leaves everything nearer than ~100 m almost white.
	 * Real depth back from a value v > 0: 1 / (1/Far + v * (1/Near - 1/Far)).
	 */
	inline float DepthPreview01(float InDepthCm, const FDepthRange& InRange)
	{
		if (InRange.IsEmpty() || !(InDepthCm < DepthSkyCm))
		{
			return 0.f;
		}
		const float InverseNear = 1.f / FMath::Max(InRange.Near, UE_KINDA_SMALL_NUMBER);
		const float InverseFar = 1.f / FMath::Max(InRange.Far, UE_KINDA_SMALL_NUMBER);
		const float Span = InverseNear - InverseFar;
		return Span > 0.f ? FMath::Clamp((1.f / FMath::Max(InDepthCm, InRange.Near) - InverseFar) / Span, 0.f, 1.f) : 1.f;
	}

	/** Reads only the depth part of one MRQ or Theatre-convention EXR and adds its geometry depth to InOutRange. */
	bool ScanExrDepthRange(const FString& InPath, FDepthRange& InOutRange, FString& OutError);

	/**
	 * InTags (may be null): also adds one RGBA matte layer per tag colour and the `theatre/tags` header (ADR 65),
	 * and always removes the Cryptomatte parts from the delivered file. If the matte layers
	 * could not be built, the frame is still rewritten and OutTagColourSkipped (if given) says why.
	 * InShotDepth (may be null or empty): the shot's depth range (ScanExrDepthRange over every frame); adds the part
	 * "depth_preview" (HALF R=G=B = DepthPreview01) after "depth", which keeps the real distance in cm for comp.
	 * InKeepPasses (may be null = keep all): preset.passes; the parts of any other pass are dropped from the written file.
	 */
	bool RewriteExrToTheatreConvention(const FString& InPath, const struct FShotTags* InTags, FString& OutError, FString* OutTagColourSkipped = nullptr,
		const FDepthRange* InShotDepth = nullptr, const TSet<FString>* InKeepPasses = nullptr);

	/**
	 * The preset.passes token a Theatre-convention EXR part belongs to: "beauty", "depth" (depth and depth_preview),
	 * "normal", and "mattes" for every other part (the tag-colour matte layers).
	 */
	FString GetPassForPart(const FString& InPartName);
}
