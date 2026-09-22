// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// ATheatreNavMark — a placeable start/goal marker for the nav solve.
//
// WHY THIS EXISTS. Theatre.NavProbe and Theatre.NavGroupAdd take typed world coordinates,
// which is fine for a scripted repro and miserable for iterating on a shot: every change
// of mind is six numbers read out of a USD file by hand. Drop these in the viewport
// instead, drag them where the characters should start and finish, and let
// Theatre.NavGroupFromWorld assemble the roster.
//
// IT CANNOT BECOME AN OBSTACLE, and that is by construction rather than by care.
// TheatreNavGeometry's gather gates on PROVENANCE: a component with no USD prim path is
// not part of the shot and is excluded before any geometry is read from it. A mark actor
// is spawned into the editor world and has no prim path, so it is skipped for the same
// reason the editor's own helper actors are. Do NOT give this actor a static mesh with
// collision on the assumption that "it is only a marker" — that assumption is what the
// provenance gate is protecting, not something it would forgive.
//
// PAIRING IS BY CharacterIndex, NOT BY PROXIMITY. Two marks belong to the same character
// when their indices match, and a character needs exactly one Start and one Goal. That is
// deliberately explicit: inferring pairs from "nearest other mark" reads correctly in the
// easy case and silently pairs the wrong two the moment three characters start abreast,
// which is the ONLY case this was built for.
// =====================================================================================

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "Blocking/TheatreNavAction.h"

#include "TheatreNavMark.generated.h"

class UBillboardComponent;
class UArrowComponent;

/** Which end of one character's move this mark is. */
UENUM(BlueprintType)
enum class ETheatreNavMarkRole : uint8
{
	/** Where the character stands before the move. */
	Start UMETA(DisplayName = "Start"),

	/** Where the character must finish. A mark is a mark — the solve reports it as infeasible
	 *  rather than relocating it (ADR 33 A6), so place it on walkable ground. */
	Goal UMETA(DisplayName = "Goal"),

	/** An intermediate mark the route must pass THROUGH, in SequenceIndex order.
	 *
	 *  A via mark is a routing constraint, not an annotation. The solve runs leg by leg — start to
	 *  via 0, via 0 to via 1, ... to goal — and concatenates. It deliberately does not attach the
	 *  director's instruction to whichever waypoint the solver happened to invent nearest the mark:
	 *  that reads correctly on a straight run and puts the turn metres away from where it was placed
	 *  the moment the corridor bends, which is the only case a via mark is placed in. */
	Via UMETA(DisplayName = "Via")
};


UCLASS(Blueprintable, ClassGroup = (Theatre), meta = (DisplayName = "Theatre Nav Mark"))
class THEATRE_API ATheatreNavMark : public AActor
{
	GENERATED_BODY()

public:
	ATheatreNavMark();

	/** Which character this mark belongs to. Marks pair up by matching index; the roster is built
	 *  in ascending index order, so this is also the character number in every report. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav",
		meta = (ClampMin = "0", UIMin = "0"))
	int32 CharacterIndex = 0;

	/** Start, Goal or Via. Exactly one Start and one Goal are required per CharacterIndex; Via marks
	 *  are optional and may repeat. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav")
	ETheatreNavMarkRole MarkRole = ETheatreNavMarkRole::Start;

	/** Order among the Via marks of one character. Ignored for Start and Goal.
	 *
	 *  EXPLICIT, for the same reason CharacterIndex is: ordering via marks by distance along the
	 *  start-to-goal line reads correctly on a straight corridor and orders them backwards on a route
	 *  that doubles back — which is the route this feature was asked for. Ties are an error and are
	 *  reported rather than broken arbitrarily. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav",
		meta = (ClampMin = "0", UIMin = "0", EditCondition = "MarkRole == ETheatreNavMarkRole::Via"))
	int32 SequenceIndex = 0;

	/** What the character does on arrival here — hold, turn, or both. Default is a no-op, so a mark
	 *  behaves exactly as it did before this existed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav", meta = (ShowOnlyInnerProperties))
	FTheatreNavAction Action;

	/** Unticked marks are ignored by Theatre.NavGroupFromWorld.
	 *
	 *  Present so a character can be dropped from a run without deleting its marks and losing the
	 *  placement — re-placing a mark by eye is not reproducible, and a formation measurement whose
	 *  marks moved between runs is comparing two different questions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav")
	bool bEnabled = true;

#if WITH_EDITORONLY_DATA
	/** Viewport icon. Editor-only and non-colliding; see the provenance note at the top of the file. */
	UPROPERTY()
	TObjectPtr<UBillboardComponent> Billboard;

	/** Shows the actor's facing. Not consumed by the solve today — the nav path is position-only
	 *  (ADR 32 D4's polyline contract carries no orientation) — but it is what a director reads to
	 *  mean "face this way", and it costs nothing to have authored before the formation work needs it. */
	UPROPERTY()
	TObjectPtr<UArrowComponent> Arrow;
#endif
};
