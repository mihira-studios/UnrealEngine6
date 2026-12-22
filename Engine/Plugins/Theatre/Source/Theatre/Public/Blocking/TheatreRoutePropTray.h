// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreRoutePropTray - the PURE half of the prop tab's take-level controls in the choreoGRAPH tray:
//   - Follow ground (doc 100 slice G5): ONE toggle per prop take that writes `heightMode` on every mark (storage stays per mark,
//     so a hand-mixed take shows "mixed" and the preview's refusal sentence);
//   - Held by / Capture grip / Copy grip from (doc 99 slice H6): the words of the hold pill, the grip line, the character tab's
//     "Holds:" line and the copy sources.
// No widgets, no services, no Python: plain inputs in, decisions / sentences out (automation tests Theatre.Route.Edit.FollowGround,
// Theatre.Route.Edit.HoldText). The tray (STheatreBlockingActorTab) and the mark placement (UTheatreRouteEditService::PlaceMarkAt)
// both read it, so a toggle and a click agree.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRoutePropTray
{
	// ---- Follow ground (doc 100 G5) ----

	enum class EFollowGround : uint8
	{
		/** No mark follows the ground (every mark free / unauthored): the default (lead 2026-11-03, "opt-in, OFF by default"). */
		Off,
		/** Every mark is `ground`. */
		On,
		/** Some are, some are not: only from a hand edit or the atomic; the take will not record ("set both the same"). */
		Mixed,
	};

	/** The take's state from its marks' `heightMode` (empty = unauthored = free, the prop default). No marks = Off. */
	THEATRE_API EFollowGround FollowGroundState(const TArray<FString>& HeightModes);

	/** One set_route_mark the toggle sends: bGround true = height_mode 'ground'; false = clear it (back to the unauthored default,
	 *  free - never write 'free': one spelling per meaning, one input hash). */
	struct FHeightWrite
	{
		FString MarkName;
		bool bGround = false;
	};

	/**
	 * The writes that make every mark follow the ground (bOn) or none (off), in mark order, skipping marks already right: On sets
	 * every mark that is not 'ground'; Off clears every mark that is 'ground' (an explicit 'free' is left as it is). Empty = nothing to
	 * do. Marks = (name, heightMode) in take order. All of them go as ONE edit (one Ctrl+Z).
	 */
	THEATRE_API TArray<FHeightWrite> FollowGroundWrites(const TArray<TPair<FString, FString>>& Marks, bool bOn);

	/** A mark placed by click on this take follows the ground too: a PROP take whose marks are all 'ground' (at least one). A camera
	 *  never follows the ground (its take refuses it); a character's height mode is not the prop's. */
	THEATRE_API bool NewMarkFollowsGround(const FString& Body, const TArray<FString>& HeightModes);

	/** The pill: "Follow ground: on" / "Follow ground: off" / "Follow ground: mixed". */
	THEATRE_API FString FollowGroundLabel(EFollowGround State);

	// ---- Held by (doc 99 H6) ----

	/** A joint in plain words: hand_r "right hand", hand_l "left hand", spine_05 "back", anything else its own name. */
	THEATRE_API FString JointWords(const FString& Joint);

	/** "Held by hero_1 - right hand"; no holder = "Not held". */
	THEATRE_API FString HeldByLabel(const FString& HolderName, const FString& Joint);

	/** The Weapon pill (2026-11-10): "as: rifle" (the hold's choice), "as: rifle (the prop's)" (unset, the prop's tag), "as: not a
	 *  weapon" (explicitly none, or unset on an untagged prop). HoldWeapon = the hold's choice ("" = unset), FromProp = the prop's tag. */
	THEATRE_API FString WeaponPillLabel(const FString& HoldWeapon, const FString& FromProp);

	/** The character tab: "Holds: rifle_1 (right hand), radio_1 (back)" from (prop name, joint) pairs, in the order given; none = "". */
	THEATRE_API FString HoldsLine(const TArray<TPair<FString, FString>>& PropsAndJoints);

	/**
	 * The grip in the tray's words, display only (the bone basis: X forward, Y right, Z up): "grip 3.0, -2.0, 5.5 cm, turned yaw 90,
	 * pitch 0, roll 0". Forward / Up are where the prop's own +X / +Z point; the yaw / pitch / roll are of the rotation that takes the
	 * bone's axes there (UE rotator convention). No Location (the holder does not resolve) = "grip: unknown until the holder is
	 * found". Identity = "grip: on the joint (none set)".
	 */
	THEATRE_API FString GripLine(const TOptional<FVector>& Location, const FVector& Forward, const FVector& Up, bool bIdentity);

	/** One held prop whose grip can be copied. */
	struct FCopySource
	{
		FString TakePath;
		FString PropName;
		FString HolderName;
		FString Joint;
	};

	/** The menu row: "rifle_2 (hero_2 - right hand)". */
	THEATRE_API FString CopySourceLabel(const FCopySource& Source);

	/** Copy sources in the order given, without this take and without duplicates (by take path). */
	THEATRE_API TArray<FCopySource> CopySources(const TArray<FCopySource>& Candidates, const FString& OwnTakePath);

	// ---- Follows (doc 101 convoy on a prop tab, doc 102 follow camera on a camera tab) ----

	/** A NEW convoy follow's gap when none is given: 1200 cm behind the leader along its path (the lead's sc_05 convoys). */
	constexpr double GDefaultFollowSpacingCm = 1200.0;

	/** A number for the tray: at most one decimal, no trailing ".0", no "-0" (1200 -> "1200", 0.5 -> "0.5"). */
	THEATRE_API FString CompactNum(double V);

	/**
	 * The prop's Follows pill: "Follows p3_lead_1 - 1200 cm behind", "Follows p3_lead_1 - 0.5 s behind", "Follows p3_lead_1 - 1200 cm
	 * behind, 300 cm right" (lateral + = right, - = left; 0 not said). Mode "delay" reads DelaySeconds, anything else SpacingCm; an unset
	 * gap is left out. No leader = "Not following".
	 */
	THEATRE_API FString PropFollowLabel(const FString& LeaderName, const FString& Mode, TOptional<double> SpacingCm, TOptional<double> DelaySeconds,
		double LateralCm);

	/**
	 * The camera's Follows pill: "Follows p4_box - 800 cm behind, 250 cm up". Offset X = forward (- behind / + ahead), Y = right
	 * (+ right / - left), Z = up (+ up / - down), cm in the vehicle's frame; parts under 0.05 cm are not said, all of them = "on the
	 * vehicle". No vehicle = "Not following".
	 */
	THEATRE_API FString CameraFollowLabel(const FString& VehicleName, const FVector& Offset);

	/** Why Add Marks is off on a take that follows (empty = it does not follow): a follower is wherever its leader / vehicle puts it for
	 *  the whole shot, so its take has only the START mark (FOLLOW_WITH_MARKS / the follow camera's rule). Body "camera" or "prop". */
	THEATRE_API FString FollowBlocksMarksReason(const FString& Body, const FString& FollowedName);

	/** Why the prop's Follows pill is off on a HELD prop, and the Held by pill on a following one (a prop has one driver). */
	THEATRE_API FString HeldCannotFollowReason(const FString& HolderName);
	THEATRE_API FString FollowerCannotBeHeldReason(const FString& LeaderName);
}
