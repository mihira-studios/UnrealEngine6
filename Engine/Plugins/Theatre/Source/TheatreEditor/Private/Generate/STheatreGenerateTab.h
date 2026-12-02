// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Generate/TheatreGenerateBuildModel.h"
#include "TheatreAssetGenerate.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SMultiLineEditableTextBox;
class STheatreGeneratePreviewViewport;
class SVerticalBox;
class SWrapBox;
struct FSlateBrush;
enum class ETheatreGeneratePreviewMode : uint8;

/**
 * One asset's Generate It tab (doc 135 s6 layout; doc 140 s3: the old STheatreGenerateWindow's content, in a document tab
 * of the Generate It host).
 *
 * The tab does NOT own a build (doc 140 s2): UTheatreGenerateBuildService does. "Generate version vN" queues a build;
 * while the service builds this key the tab shows the job's steps and Stop cancels it; closing the tab leaves the build
 * running. The preview viewport is the host's ONE shared viewport, held while this tab is in the foreground.
 *
 * Flow otherwise as doc 135 s3-s4: generate_session_open on open; Discard all -> generate_discard_all; Approve -> confirm,
 * generate_approve, library refresh, then (doc 140 s4) the blockout tag sweep of the open sequence's stand-ins. Every
 * failure is shown in the tab's banner (and logged), never only in the log.
 */
class STheatreGenerateTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreGenerateTab) {}
		SLATE_ARGUMENT(FTheatreGenerateTarget, Target)
		/** MVL_PROJECT, for the conversation id. */
		SLATE_ARGUMENT(FString, Proj)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreGenerateTab() override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	const FTheatreGenerateTarget& GetTarget() const { return Target; }
	/** The tab label: the asset's human name. */
	FText GetLabel() const;

private:
	// --- theatre_py ---
	/** generate_session_open. bDescribe = also read the catalog description from the warehouse (network, game thread):
	 *  only once per tab, the first time it is on screen (Tick); every other read keeps the description it has. */
	bool LoadSession(bool bDescribe = false);
	void FinishStaleBuildingRows();
	bool CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson);
	TSharedRef<FJsonObject> CopyKwargs() const;
	void FinishVersion(int32 Version, ETheatreGenerateState State);

	// --- the build service ---
	bool IsBuilding() const;
	bool IsQueued() const;
	int32 GetBuildingVersion() const;
	FString GetBuildingDirection() const;
	void HandleBuildStateChanged(const FString& Key);
	void HandleJobStepsChanged(const FString& Key);

	// --- actions ---
	FReply OnGenerateClicked();
	FReply OnStopClicked();
	FReply OnDiscardClicked();
	FReply OnApproveClicked();
	FReply OnApproveConfirmed();
	FReply OnApproveBack();
	void SelectVersion(int32 Version, bool bForceReload);
	/** Show the selected version in the shared viewport (only when this tab holds it). */
	void ShowSelectedVersion(bool bForceReload);
	TSharedPtr<STheatreGeneratePreviewViewport> Viewport() const;

	// --- reference strip (doc 140 s6) ---
	FReply OnAddReferenceFiles();
	FReply OnAddReferencePaths();
	void AddReferences(const TArray<FString>& Paths);
	void RemoveReference(const FString& Path);
	void RebuildReferences();
	const FSlateBrush* GetThumbnail(const FString& Path);

	// --- view ---
	TSharedRef<SWidget> BuildViewportColumn();
	TSharedRef<SWidget> BuildPanel();
	TSharedRef<SWidget> BuildReferenceStrip();
	TSharedRef<SWidget> BuildApproveOverlay();
	void RebuildVersions();
	void RebuildSteps();
	void SetBanner(const FString& Text, bool bError);
	void SetMode(ETheatreGeneratePreviewMode Mode);

	const FTheatreGenerateVersion* GetShownRow() const;
	bool CanGenerate() const;
	bool CanApprove() const;
	bool CanDiscard() const;
	FText GetBadgeText() const;
	FText GetShownText() const;
	FText GetSizeText() const;
	FText GetPublishLineText() const;
	FText GetBuildingStatusText() const;

	FTheatreGenerateTarget Target;
	FString Key;
	FString Proj;

	/** asset_type / category / asset_code / proj_root; null when the Root Path setting is empty (KwargsError says so). */
	TSharedPtr<FJsonObject> BaseKwargs;
	FString KwargsError;

	FTheatreGenerateSession Session;
	bool bHasSession = false;
	int32 ShownVersion = 0;

	FString BannerText;
	bool bBannerIsError = false;

	/** What the tab last saw of the service, to act on transitions (started / finished). */
	bool bWasBuilding = false;
	int32 SeenBuildingVersion = 0;

	bool bDescribed = false;

	bool bApproveConfirmOpen = false;
	bool bApproved = false;

	TSharedPtr<SBox> ViewportSlot;
	TSharedPtr<SMultiLineEditableTextBox> DirectionBox;
	TSharedPtr<SMultiLineEditableTextBox> ReferencePathBox;
	TSharedPtr<SVerticalBox> StepsBox;
	TSharedPtr<SVerticalBox> VersionsBox;
	TSharedPtr<SWrapBox> ReferencesBox;

	/** Reference thumbnails, loaded once per path while the tab lives. */
	struct FThumbnail;
	TMap<FString, TSharedPtr<FThumbnail>> Thumbnails;

	FDelegateHandle StateChangedHandle;
	FDelegateHandle StepsChangedHandle;
};
