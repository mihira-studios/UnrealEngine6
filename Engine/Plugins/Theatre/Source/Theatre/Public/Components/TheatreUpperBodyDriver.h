// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreUpperBodyDriver - the upper-body pose a character's anim graph reads (doc 108 stream C).
//
// The Route bake adds it to the sim proxy at spawn (only for a take with upper-body items or a perform beat) and, every step, writes
// the pose TheatreUpperBody::Evaluate computes for the next tick's sim second - a PURE function of (the take's items, the second, the
// character's root and bones, the held weapon). This component carries no other state: what it shows is always that function's value.
//
// THE ANIM GRAPH CONTRACT (doc 108 section 2, pins FROZEN by stream B's CR_Theatre_UpperBody; bind them with Property Access to the
// getters below - all BlueprintThreadSafe, reading plain members):
//     HandGoalL / HandGoalR   Transform, the SIM SkeletalMeshComponent's space, cm - the hand_l / hand_r BONE target
//     HandAlphaL / HandAlphaR float 0..1 (clamped here)
//     FingerCurls             double array (matches the rig), EXACTLY 10: [L thumb .. L pinky, R thumb .. R pinky], 0 = input pose .. 1 = max curl
//     RifleAimYaw / Pitch     degrees for the weapon aim offset; RifleAimAlpha its weight
//     AimOffsetIndex          0 none (GASP's own), 1 rifle hip, 2 rifle ADS, 3 rifle crouch, 4 pistol ADS (a Blend Poses by Int)
//     GaspAimOffsetScale      1 - RifleAimAlpha: multiply the ABP's own aim offset alpha by it, so the weapon AO REPLACES it, never
//                             stacks (doc 108 s5 (a))
//     UpperBodyLayerWeight    the layered blend's (and the UpperBody slot section's) weight: 0 across a traversal clip (doc 108 s2)
// A character with NO driver (every GenAnim / plain Route take) leaves every pin at its default - set the pin defaults to alpha 0, curls
// 0, aim alpha 0, index 0, GaspAimOffsetScale 1, layer weight 0, and the section is a no-op (doc 108b, the lead's ABP recipe).
//
// FINDING IT FROM THE ABP. The bake adds the component AFTER the anim instance initialised, so the ABP finds it lazily: Event Blueprint
// Update Animation -> if the variable UpperBodyDriver is not valid: Get Owning Actor -> Get Component by Class (TheatreUpperBodyDriver)
// -> set it. Property Access then reads UpperBodyDriver.<getter>.
//
// It does NOT implement IIKGoalCreatorInterface (doc 108 s2 revision: the Control Rig reads pins, not IK Rig goals).
// =====================================================================================

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "TheatreUpperBodyDriver.generated.h"

namespace TheatreUpperBody
{
	struct FTrack;
	struct FFrameInput;
	struct FPose;
}

UCLASS(ClassGroup = (Theatre), meta = (BlueprintSpawnableComponent))
class THEATRE_API UTheatreUpperBodyDriver : public UActorComponent
{
	GENERATED_BODY()

public:
	UTheatreUpperBodyDriver();

	// ---- the anim graph's reads (doc 108 section 2, frozen pin order) ------------------------------------------------------------

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	FTransform GetHandGoalL() const { return HandGoalL; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	FTransform GetHandGoalR() const { return HandGoalR; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetHandAlphaL() const { return HandAlphaL; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetHandAlphaR() const { return HandAlphaR; }

	/** Always exactly 10 entries. DOUBLE, matching the rig variable (the Control Rig editor makes float variables double): a
	 *  float -> double ARRAY conversion in a Property Access binding asserts in UBlueprintTypeConversions::execConvertArrayType when
	 *  the source is a function return (no source property) - the lead's editor crashed on it 2026-11-10. Same type = no conversion. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	TArray<double> GetFingerCurls() const { return FingerCurls; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetRifleAimYaw() const { return RifleAimYaw; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetRifleAimPitch() const { return RifleAimPitch; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetRifleAimAlpha() const { return RifleAimAlpha; }

	/** 0 none, 1 rifle hip, 2 rifle ADS, 3 rifle crouch, 4 pistol ADS (TheatreUpperBody::EAimOffset). */
	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	int32 GetAimOffsetIndex() const { return AimOffsetIndex; }

	/** 1 - GetRifleAimAlpha(): the ABP's own aim offset is scaled by it, so the weapon aim offset replaces it while a stance aims. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetGaspAimOffsetScale() const { return 1.0f - RifleAimAlpha; }

	UFUNCTION(BlueprintPure, Category = "Theatre|Upper Body", meta = (BlueprintThreadSafe))
	float GetUpperBodyLayerWeight() const { return UpperBodyLayerWeight; }

	// ---- the same values as properties (Property Access can bind either) -----------------------------------------------------------

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	FTransform HandGoalL = FTransform::Identity;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	FTransform HandGoalR = FTransform::Identity;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float HandAlphaL = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float HandAlphaR = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	TArray<double> FingerCurls;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float RifleAimYaw = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float RifleAimPitch = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float RifleAimAlpha = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	int32 AimOffsetIndex = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "Theatre|Upper Body")
	float UpperBodyLayerWeight = 0.0f;

	// ---- C++ (the bake; later the live posing of stream F) -------------------------------------------------------------------------

	/** The take's resolved track (shared, read-only; the bake keeps one per take for both runs). Null = no track: Evaluate writes the
	 *  rest pose (every weight 0). */
	void SetTrack(TSharedPtr<const TheatreUpperBody::FTrack> InTrack);
	bool HasTrack() const { return Track.IsValid(); }

	/** TheatreUpperBody::Evaluate(track, Seconds, In) -> the members above. OutPose = the full result (clamp notes for the warnings). */
	void Evaluate(double Seconds, const TheatreUpperBody::FFrameInput& In, TheatreUpperBody::FPose& OutPose);

	/** Writes a pose (alphas / curls clamped to 0..1, exactly 10 curls). */
	void ApplyPose(const TheatreUpperBody::FPose& Pose);

	/** Every weight 0, curls 0, goals identity. */
	void ResetPose();

private:
	TSharedPtr<const TheatreUpperBody::FTrack> Track;
};
