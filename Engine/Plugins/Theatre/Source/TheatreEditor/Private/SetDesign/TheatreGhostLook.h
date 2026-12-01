// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

/**
 * Ghost LOOK for proposal stand-ins (brief 138; lead ruling 2026-11-30 "look B"). Product home of what the ghost-look
 * spike (2026-11-30, .crew/scripts/ghost_look_spike) measured.
 *
 * Mechanism: a UE-side override on GROUPS of primitive components (one group = one proposed entry): override materials,
 * custom depth + a per-group stencil, ONE post-process outline material pushed into every view by a scene view
 * extension, and ONE world-space text label shown only for the HOVERED group (Theatre.exe's viewport never runs the
 * debug-canvas draw, so labels are world text). Materials are built in code in the transient package - no asset, no
 * USD authored, nothing dirty.
 *
 *   Theatre.Ghost.Look 0|1|2|3   debug switch: 0 = normal shading, 1 = (A) translucent tint, 2 = (B) opaque tint +
 *                                outline (DEFAULT, the lead's pick), 3 = (C) normal shading + outline.
 *   Theatre.Ghost.OutlineWidth   outline half-width in pixels.
 *
 * Hover: the hovered group gets stencil 254 (ghost band 128..254, disjoint from Matte View) - the outline pass draws its edge brighter and tints its visible interior -
 * and the label (its display name) sits above it. Game thread only.
 */

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreGhostLook.generated.h"

class FEditorViewportClient;
class UPrimitiveComponent;

namespace TheatreGhostLook
{
	/** Adds or replaces the group Key (its components get the current look at once). Label = the hover label's text. */
	void SetGroup(const FString& Key, const FString& Label, const TArray<UPrimitiveComponent*>& Components);
	/** Restores the group's components (if still alive) and forgets it. */
	void RemoveGroup(const FString& Key);
	/** Every group, restored and forgotten; the label is destroyed. */
	void ClearAll();
	bool HasGroup(const FString& Key);
	int32 NumGroups();

	/** "" = nothing hovered. Cheap when unchanged. */
	void SetHovered(const FString& Key);
	FString GetHovered();
	/** The label text currently shown ("" when none) - for tests and the dump. */
	FString GetVisibleLabel();

	/** The look applied right now (0..3). */
	int32 GetAppliedLook();
	/** Builds the materials if needed; true once they compiled. */
	bool EnsureMaterials();

	/** World bounds of a group's live components (invalid box when unknown). */
	FBox GetGroupBounds(const FString& Key);

	/** Stencil a group's components carry right now (254 = hovered), -1 when unknown. */
	int32 GetGroupStencil(const FString& Key);

	/**
	 * The viewport the artist looks at: Theatre.exe's FTheatreViewportClient is an FEditorViewportClient but not a level
	 * editor client, so every editor viewport client is searched (perspective, editor world, visible; the active one
	 * first, else the largest).
	 */
	FEditorViewportClient* FindViewportClient();
}

/**
 * Test / unattended-run support (Python): drive the artist's viewport camera and read back its frame. Kept from the spike
 * because the end-to-end run screenshots ghosts with them; nothing in the product calls these.
 */
UCLASS()
class UTheatreGhostLookLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Moves the artist's perspective viewport camera and holds the viewport realtime until ReleaseViewportCamera. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Ghost")
	static bool SetViewportCamera(const FVector& Location, const FRotator& Rotation);

	/** Drops the realtime hold SetViewportCamera added. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Ghost")
	static void ReleaseViewportCamera();

	/** Reads the viewport's last rendered frame and writes a PNG. Returns "OK ..." or "FAIL <why>". */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Ghost")
	static FString CaptureViewport(const FString& PngPath);

	/** True once the ghost materials exist and finished compiling (builds them on first call). */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Ghost")
	static bool EnsureGhostMaterials();
};
