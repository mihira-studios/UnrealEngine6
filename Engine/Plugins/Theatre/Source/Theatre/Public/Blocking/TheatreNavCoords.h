// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

/**
 * Unreal <-> raycast coord conversion and the winding corrections which go with it
 * Public, not file-static. Reason: round-trip test can't reach a static, and OBJ dump
 * needs Recast->Unreal. No Recast/Detour includes here.
 * 
 * Epic's euqivalents: Unreal2RecastPoint/Recast2UnrealPoint in
 * NavigationSystem/Public/NavMesh/RecastHelpers.h
 */
namespace TheatreNav
{
	/** Unreal (x, y, z) -> Recast (-x, z, -y) */
	[[nodiscard]] FORCEINLINE FVector UnrealToRecast(const FVector& InUnreal)
	{
		return  FVector(-InUnreal.X, InUnreal.Z, -InUnreal.Y);
	}
	
	/**
	 * Recast (x, y, z) -> Unreal (-x, -z, y)
	 * Not UnrealToRecast reused; and NOT UnrealToRecast applied twice. 
	 */
	[[nodiscard]] FORCEINLINE FVector RecastToUnreal(const FVector& InRecast)
	{
		return FVector(-InRecast.X, -InRecast.Z, InRecast.Y);
	}
	
	/**
	 * min/max cannot be mapped component-wise. Two axes are negated, so the min corner on those
	 * axes to become max. A {min->min, max->max} mapping yields an inverted box, which rasterizes
	 * zero tris and then reports a clean succesfuly rebuild of an empty heightfield.
	 */
	[[nodiscard]] FORCEINLINE FBox UnrealToRecastBox(const FBox& InUnreal)
	{
		const FVector Corners[2] = {UnrealToRecast(InUnreal.Min), UnrealToRecast(InUnreal.Max)};
		return FBox(Corners, 2);
	}
	
	/** Recast AABB -> Unreal AABB. */
	[[nodiscard]] FORCEINLINE FBox RecastToUnrealBox(const FBox& InRecast)
	{
		const FVector Corners[2] = {RecastToUnreal(InRecast.Min), RecastToUnreal(InRecast.Max)};
		return FBox(Corners, 2);
	}
	
	/**
	 * Writes a recast space position into a flat 3-double buffer - the shape every Recast 
	 * entry point consumes. (const rcReal* verts).
	 */
	FORCEINLINE void UnrealToRecastFlat(const FVector& InUnreal, double* OutRecastXYZ)
	{
		checkSlow(OutRecastXYZ != nullptr);
		const FVector R = UnrealToRecast(InUnreal);
		OutRecastXYZ[0] = R.X;
		OutRecastXYZ[1] = R.Y;
		OutRecastXYZ[2] = R.Z;
	}
	
	/** Reads a flat 3-double Recast position back into Unreal space. */
	[[nodiscard]] FORCEINLINE FVector RecastFlatToUnreal(const double* InRecastXYZ)
	{
		checkSlow(InRecastXYZ != nullptr);
		return RecastToUnreal(FVector(InRecastXYZ[0], InRecastXYZ[1], InRecastXYZ[2]));
	}

	/**
	 * Reverse one triangle's winding, in place: (I0, I1, I2) -> (I2, I1, I0).
	 *
	 * flip source 1 of 3. Unreal->Recast basis has a determinant of -1, so every triangle's
	 * winding and normal reverses under conversion. Apply exactly once, uniformly, at the conversion point.
	 *
	 * Any single transposition reverses orientation, so (0,2,1) and (1,0,2) would work equally well
	 * geometrically. (2,1,0) is chosen to match Epic's own emission order exactly
	 * (RecastNavMeshGenerator.cpp:1096-1098, and the flip pass at :3002-3007), so that diffing this
	 * against engine code shows identity rather than "equivalent but different". The permutation is
	 * stated in the summary line above and pinned by Theatre.Blocking.NavCoords.WindingHelpers —
	 * change one without the other and that test fails, which is the intent.
	 */
	FORCEINLINE void FlipTriangleWinding(int32& InOutI0, int32& InOutI1, int32& InOutI2)
	{
		Swap(InOutI0, InOutI2);
	}
	
	/**
	 * True when a component transform mirrors, reversing winding independently of the basis change.
	 */
	[[nodiscard]] FORCEINLINE bool TransformMirrors(const FTransform& InTransform)
	{
		return InTransform.GetDeterminant() < 0.0f;
	}
	
	/**
	 * Resolves the gather time winding flips into one answer
	 */
	[[nodiscard]] FORCEINLINE bool NeedsGatherTimeWindingFlip(const FTransform& InTransform, bool bInMeshFlipNormals)
	{
		return TransformMirrors(InTransform) != bInMeshFlipNormals;
	}

}

