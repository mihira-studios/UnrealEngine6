// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "TheatreMocapJob.h"

class STheatreMocapVideoView;
class STheatreMocapPreviewViewport;
class UTheatreAnimTake;
class UTheatreShots;

/** One character slot a performer can go on (list_mocap_targets). */
struct FTheatreMocapTarget
{
	FString Path;
	FString Name;
	bool bCompatible = false;
	FString Reason;
	FString AssetPath;        // the character's asset (its slot payload): the preview Manny uses the first Manny's
	FString AssetPrim;
	FString SkelRootSuffix;
};

/**
 * Canvas A5, "Mocap v001 is ready": footage (each performer's own painted-out video when there is one) in step with
 * Theatre's timeline, the target character for each performer, Apply (a normal Animation take on that character,
 * swapped in at once), Export (a renamed USD copy to a folder you pick, never into publish) and Discard.
 *
 * Layout as the canvas: the footage and a live Theatre view side by side, one transport for both ("All views play
 * together"), the target per performer, Discard; on the right The take and Export. The preview is shown ON the
 * character picked in each performer's dropdown (a session-layer override of its animation source,
 * animlib.set_mocap_preview); picking another character or Not applied moves it at once. It goes away on Apply (the
 * real take replaces it), Export (which also closes Review) or Discard; the character's own takes are never touched by the preview. Targets are Manny-skeleton characters ONLY (user rule 2026-11-05): anything else is listed
 * disabled and Apply refuses it in code as well.
 */
class STheatreMocapReview : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapReview) {}
		SLATE_ARGUMENT(FTheatreMocapResult, Result)
		SLATE_ARGUMENT(FTheatreMocapJobSpec, Spec)
		SLATE_ARGUMENT(TWeakObjectPtr<UTheatreShots>, Shot)
		/** Seconds the solve took (subtitle); < 0 = unknown (reopened later). */
		SLATE_ARGUMENT(double, SolveSeconds)
		SLATE_EVENT(FSimpleDelegate, OnCloseRequested)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreMocapReview() override;

	// Console twins (Theatre.Mocap.Review.*), for unattended runs: exactly what the buttons / dropdown do.
	void TwinPlay();
	/** TargetName = a character name ("manny_2") or "none". False if there is no such Manny. */
	bool TwinSetTarget(const FString& Performer, const FString& TargetName);
	void TwinApply() { OnApply(); }
	void TwinOrbit(float Degrees);
	void TwinSetExportName(const FString& Name) { ExportName = Name; }
	void TwinExport() { OnExport(); }
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TArray<FString> Performers() const;
	void LoadTargets();
	void ShowPerformer(const FString& Performer);
	FString FootageFor(const FString& Performer, double& OutOffset) const;
	void SyncTimeline(double FootageSeconds);
	void ShowPreview();
	void ClearPreview();
	FString StagePath() const;
	FString Scope() const;

	TSharedRef<SWidget> MakeLeftColumn();
	TSharedRef<SWidget> MakeRightColumn();
	TSharedRef<SWidget> MakeTargetRow(const FString& Performer);
	TSharedRef<SWidget> MakeCameraPicker();
	TSharedRef<SWidget> MakeHeader(const FString& Subtitle);
	void RequestClose();

	FReply OnApply();
	FReply OnExport();
	FReply OnDiscard();
	void DoDiscard();
	bool WriteExport(const FString& Folder);
	bool ApplyOne(UTheatreShots& InShot, const FString& Performer, const FString& TargetPath, FString& OutError);
	void RemoveApplied(UTheatreShots& InShot, const FString& Performer);
	FString ExportFileName(const FString& Performer) const;
	FString SanitizedExportName() const;

	FTheatreMocapResult Result;
	FTheatreMocapJobSpec Spec;
	TWeakObjectPtr<UTheatreShots> Shot;
	FSimpleDelegate OnCloseRequested;
	double SolveSeconds = -1.0;

	TSharedPtr<STheatreMocapVideoView> Video;
	TSharedPtr<STheatreMocapPreviewViewport> TheatreView;
	bool bPreviewShown = false;
	/** Play was pressed and not paused since: the footage loops the solved part (WMF stops at the file's end). */
	bool bWantPlay = false;
	FVector PreviewFocus = FVector::ZeroVector;   // UE cm: where the previewed character(s) stand
	FString ShownPerformer;
	double FootageOffset = 0.0;    // footage seconds at the take's first frame
	double PartLength = 0.0;       // seconds of the solved part
	bool bFootageSeeked = false;
	int32 LastSyncedFrame = INDEX_NONE;

	TArray<FTheatreMocapTarget> Targets;
	FString TargetsError;
	TMap<FString, FString> ChosenTarget;                       // performer -> slot path ("" = not applied)
	TMap<FString, TWeakObjectPtr<UTheatreAnimTake>> Applied;   // performer -> the take this Review made
	TMap<FString, FString> AppliedTo;                          // performer -> slot path it is on
	FString ApplyMessage;

	FString ExportFolder;
	FString ExportName;
};
