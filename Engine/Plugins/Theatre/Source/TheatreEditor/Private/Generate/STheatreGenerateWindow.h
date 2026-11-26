// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Interfaces/IHttpRequest.h"
#include "TheatreAssetGenerate.h"
#include "Widgets/SCompoundWidget.h"

class FTheatreAgentTurn;
class SMultiLineEditableTextBox;
class STheatreGeneratePreviewViewport;
class SVerticalBox;
class SWindow;
struct FTheatreAsset;
enum class ETheatreGeneratePreviewMode : uint8;

/**
 * The Generate It window (doc 135 s6; the lead-approved canvas's Main / Generating / Approve boards).
 *
 * Lives in TheatreEditor, not TheatreAssetLibrary: it POSTs the agent chat request with the shared NDJSON helpers
 * (TheatreAgentChatShared.h, private to this module) and hosts an editor viewport. The library reaches it through
 * FTheatreGenerateWindowHooks, which TheatreGenerateWindow::Startup fills (TheatreEditor -> TheatreAssetLibrary is the
 * only allowed direction).
 *
 * Flow (doc 135 s3-s4): generate_session_open on open; Generate = generate_version_begin, then the chat POST with
 * surface "generate"; the stream's `final ok` -> generate_version_finish(ready), `error` -> failed, Stop -> cancel +
 * stopped; Discard all -> generate_discard_all; Approve -> confirm, generate_approve, library refresh. Every failure is
 * shown in the window's banner (and logged), never only in the log.
 */
namespace TheatreGenerateWindow
{
	/** Fill / clear FTheatreGenerateWindowHooks. Called from FTheatreEditorModule's StartupModule / ShutdownModule. */
	void Startup();
	void Shutdown();

	/** Open the window for an asset, or bring the asset's existing window forward. */
	void Open(const FTheatreAsset& Asset);

	/** True while the window for Key (TheatreAssetGenerate::MakeKey) is building a version. */
	bool IsBuilding(const FString& Key);
}

class STheatreGenerateWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreGenerateWindow) {}
		/** The listing's Type, Category and DisplayName (= the asset code) and Name (the human label). */
		SLATE_ARGUMENT(FString, AssetType)
		SLATE_ARGUMENT(FString, Category)
		SLATE_ARGUMENT(FString, AssetCode)
		SLATE_ARGUMENT(FString, AssetName)
		/** MVL_PROJECT, for the conversation id and the title. */
		SLATE_ARGUMENT(FString, Proj)
		SLATE_ARGUMENT(TWeakPtr<SWindow>, ParentWindow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreGenerateWindow() override;

	bool IsBuilding() const { return bBuilding; }

	/** The window is closing: a running build is stopped (request cancelled, version marked stopped), the preview released. */
	void HandleWindowClosed();

private:
	// --- theatre_py ---
	bool LoadSession();
	void FinishStaleBuildingRows();
	bool CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson);
	TSharedRef<FJsonObject> CopyKwargs() const;
	void FinishVersion(int32 Version, ETheatreGenerateState State);

	// --- actions ---
	FReply OnGenerateClicked();
	FReply OnStopClicked();
	FReply OnDiscardClicked();
	FReply OnApproveClicked();
	FReply OnApproveConfirmed();
	FReply OnApproveBack();
	void SelectVersion(int32 Version, bool bForceReload);

	// --- the agent stream ---
	bool SendChatRequest(int32 Version, const FString& DraftLayer, const FString& Direction, FString& OutError);
	void HandleStreamEvent(const TSharedPtr<FJsonObject>& Event);
	/** The stream reached an outcome (the mapper's): finish the version, reload, show it. */
	void CompleteBuild();
	/** Stop listening: cancel the HTTP request (its callbacks become no-ops) and end the agent turn. */
	void ReleaseRequest(bool bCancelHttp);

	// --- view ---
	TSharedRef<SWidget> BuildViewportColumn();
	TSharedRef<SWidget> BuildPanel();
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

	FString AssetType;
	FString Category;
	FString AssetCode;
	FString AssetName;
	FString Proj;
	TWeakPtr<SWindow> ParentWindow;

	/** asset_type / category / asset_code / proj_root; null when the Root Path setting is empty (KwargsError says so). */
	TSharedPtr<FJsonObject> BaseKwargs;
	FString KwargsError;

	FTheatreGenerateSession Session;
	bool bHasSession = false;
	int32 ShownVersion = 0;

	FString BannerText;
	bool bBannerIsError = false;

	bool bBuilding = false;
	int32 BuildingVersion = 0;
	FString BuildingDirection;
	FTheatreGenerateStreamMapper Mapper;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveRequest;
	TSharedPtr<bool, ESPMode::ThreadSafe> ActiveCancelled;
	TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> ActiveTurn;
	uint32 RequestSerial = 0;

	bool bApproveConfirmOpen = false;
	bool bApproved = false;

	TSharedPtr<STheatreGeneratePreviewViewport> Viewport;
	TSharedPtr<SMultiLineEditableTextBox> DirectionBox;
	TSharedPtr<SVerticalBox> StepsBox;
	TSharedPtr<SVerticalBox> VersionsBox;
};
