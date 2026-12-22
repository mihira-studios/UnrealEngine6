// Fill out your copyright notice in the Description page of Project Settings.


#include "Components/TheatrePathFollowingComponent.h"


UTheatrePathFollowingComponent::UTheatrePathFollowingComponent()
{
	// Same editor-tick gate as the Mover liaison — see the long note in
	// TheatreMoverLiaisonComponent.cpp. UPathFollowingComponent's own constructor
	// (PathFollowingComponent.cpp:129-133) sets bCanEverTick and bStartWithTickEnabled but not
	// bTickInEditor, and everything that advances a move — UpdatePathSegment, block detection,
	// FollowPathSegment — runs from TickComponent. In an editor world that tick is gated off by
	// default, so the whole component is inert here without this.
	//
	// bTickInEditor lives on UActorComponent (ActorComponent.h:294), not on PrimaryComponentTick.
	bTickInEditor = true;
}

bool UTheatrePathFollowingComponent::UpdateMovementComponent(bool bForce)
{
	// The lookup itself is a deliberate divergence and must stay: the engine resolves the interface off
	// Cast<APawn>(GetOwner()) (PathFollowingComponent.cpp), and ATheatreActor is an AActor, so the base
	// implementation finds nothing here. Resolving against the owning actor is the whole point of this
	// override. (Theatre also skips the engine's OnActorBump binding, which needs a Pawn.)
	//
	// The return value was NOT deliberate. The engine returns (NavMovementInterface != nullptr), and
	// that value is the caller's only cheap rejection path — RequestMove() rejects and logs when it is
	// false. Returning true unconditionally converted "no INavMovementInterface on the owner" from a
	// clean, logged refusal into: request accepted -> Status == Moving -> silent abort on the first
	// tick, i.e. a healthy-looking component that never moves anything. That is the single cheapest
	// early-failure signal in the whole drive chain; do not swallow it again.
	if (AActor* Actor = GetOwner())
	{
		SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>());
	}

	return NavMovementInterface.IsValid();
}

FAIRequestID UTheatrePathFollowingComponent::RequestMove(const FAIMoveRequest& RequestData, FNavPathSharedPtr InPath)
{
	// LEAD RULING A5, 2026-09-07: "unlike games it is important that actors reach the exact mark,
	// no matter what." Marks are the product for director-authored blocking (brief 37 D3).
	//
	// WHAT WAS ACTUALLY WRONG. The 2026-09-07 P1 run requested a 5cm acceptance radius and finished
	// Success with the agent's feet ~58cm (2D) from the path endpoint. UPathFollowingComponent's
	// live termination path is HasReachedDestination, which computes its radius as
	//     Max(RadiusThreshold, GoalRadius + AgentRadius * MinAgentRadiusPct)
	// with MinAgentRadiusPct = 1.1 (PathFollowingComponent.cpp:136, and the call at :1260-1262).
	// ATheatreActor's box collider yields an agent radius near 48cm, so 48 * 1.1 = ~53cm beat the
	// requested 5cm outright — the acceptance radius was a Max loser and did nothing at all.
	//
	// The two flags gate exactly those terms, so clearing both reduces the test to the requested
	// radius. GetFinalAcceptanceRadius returns AcceptanceRadius verbatim for a complete path
	// (:1390), so nothing downstream re-inflates it. (A PARTIAL path still floors at
	// MyDefaultAcceptanceRadius, :1387 — out of scope, but that is where to look if a partial-path
	// move ever lands loose.)
	//
	// WHY NOT EPathFollowingReachMode::ExactLocation. It reads like the right answer and it is not:
	// that enum only reaches the standalone HasReached() query helpers (:1174, :1214), which are
	// early-out convenience tests. The per-tick termination never consults it.
	//
	// WHY NOT THE CONSTRUCTOR. Both flags default true (:159-160) and RequestMove OVERWRITES them
	// from the incoming FAIMoveRequest every call (:435-436), so a subclass default is silently
	// discarded the moment anyone requests a move.
	//
	// WHY HERE AND NOT AT THE CALL SITES. "No matter what" is the ruling. Two call sites build an
	// FAIMoveRequest today (TheatreNavDrive, TheatreWaypointTake) and the third one to be written
	// will not remember this. Overriding the single funnel makes it structural instead of a
	// convention. The trade is deliberate and stated: a caller that genuinely wants a
	// radius-inclusive reach test cannot get one through this component.
	FAIMoveRequest ExactRequest = RequestData;
	ExactRequest.SetReachTestIncludesAgentRadius(false);
	ExactRequest.SetReachTestIncludesGoalRadius(false);

	return Super::RequestMove(ExactRequest, InPath);
}
