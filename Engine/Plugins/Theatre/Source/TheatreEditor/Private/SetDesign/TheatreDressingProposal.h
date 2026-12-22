// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// Set dressing proposal, editor side (brief 138 "SetDesg dresses the scene", lane A2). Clone of choreoGRAPH's
// UTheatreBlockingProposalService pattern (Theatre/Public/Blocking/TheatreBlockingProposal.h): the proposal itself is
// Python memory (theatre_py, keyed by SEQUENCE); this service is a PROJECTION of it:
//   - reads querylib.get_dressing_proposal on a notify (UTheatreDressingProposalLibrary, next tick), after each of its
//     own calls, and on a slow poll (the agent's propose path may not notify);
//   - draws one ghost per PROPOSED entry, one component per part, the kit item's real mesh fitted to the part box
//     (assetlib.get_kit_item_mesh, once per kit item per session; engine basic shapes as the per-item fallback);
//     NOTHING is loaded into the USD stage before Accept (a session-layer edit costs a ~20-30 s resync);
//   - Seed / Accept / Reject / Retry; Accept = ONE FScopedTransaction around the single Python accept call (one Ctrl+Z
//     through the USD stage actor's transactor, the AddAssetToStage pattern). A Python exception -> the transaction is
//     closed and UNDONE AT ONCE without a redo entry (RunAcceptTransaction), so master is unchanged;
//   - background catalog registration after a successful Accept: register_dressing_begin + a 0.25 s poll ticker.
// Nothing here saves a layer.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SetDesign/TheatreDressingView.h"

#include "TheatreDressingProposal.generated.h"

class AActor;
class AUsdStageActor;
class SWidget;
class UPrimitiveComponent;

/**
 * Python entry point (theatre_py may call it after any write to the dressing store):
 *   unreal.TheatreDressingProposalLibrary.notify_dressing_proposal_changed(stage_path, proposal_id, revision, state)
 * The refresh happens on the NEXT tick - Python is never re-entered from inside the notify.
 */
UCLASS()
class UTheatreDressingProposalLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Theatre|SetDressing", meta = (CallInEditor = "true"))
	static void NotifyDressingProposalChanged(const FString& StagePath, const FString& ProposalId, int32 Revision, const FString& State);

	/** Unattended runs: the service's state as JSON (view summary, ghost world bounds per entry, hover, busy). */
	UFUNCTION(BlueprintCallable, Category = "Theatre|SetDressing")
	static FString DescribeDressing();

	/** Unattended runs: undo-buffer length and the title of the newest transaction, as JSON. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|SetDressing")
	static FString DescribeUndoBuffer();
};

/** What RunAcceptTransaction did. */
struct FTheatreDressingTransactionOutcome
{
	/** Work returned true. */
	bool bWorkOk = false;
	/** Work failed and its transaction was undone and dropped (no redo entry). */
	bool bReverted = false;
	/** A transaction could be opened at all (false = Work never ran). */
	bool bOpened = false;
	FString Error;
};

namespace UE::Geometry { class FDynamicMesh3; }

namespace TheatreDressing
{
	/**
	 * Kit mesh (assetlib.get_kit_item_mesh) -> GeometryCore mesh with outward faces and 30-degree hard-edge normals.
	 * OutNote gathers anything worth logging (inward winding found, non-manifold triangles split). False = no triangles.
	 */
	bool BuildKitDynamicMesh(const FTheatreKitMeshData& Data, UE::Geometry::FDynamicMesh3& OutMesh, FString& OutNote);

	/**
	 * Runs Work inside ONE FScopedTransaction titled Title (StageActor->Modify() first, when given). If Work returns false,
	 * the transaction is closed normally (so the USD stage actor drains its accumulated notices and its transactor holds
	 * the field edits) and then undone at once with UndoTransaction(bCanRedo = false): the USD transactor applies the
	 * edits in reverse and the transaction leaves the buffer - no Ctrl+Y can re-apply a half-done batch.
	 * FScopedTransaction::Cancel is NOT used: it neither reverts the USD transactor's edits nor drains the stage actor's
	 * accumulated notices (UTransBuffer::Cancel / AUsdStageActor::HandleTransactionStateChanged, UE 5.8).
	 * Must be called with no transaction open (GUndo == nullptr, !GIsTransacting); refuses otherwise.
	 */
	FTheatreDressingTransactionOutcome RunAcceptTransaction(const FText& Title, AUsdStageActor* StageActor, TFunctionRef<bool(FString& OutError)> Work);
}

DECLARE_MULTICAST_DELEGATE(FTheatreDressingViewChanged);

UCLASS()
class UTheatreDressingProposalService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreDressingProposalService* Get();

	FTheatreDressingViewChanged OnViewChanged;

	const FTheatreDressingView& GetView() const { return View; }
	bool IsBusy() const { return bBusy; }
	bool IsRegistering() const { return bRegistering; }
	/** Panel / ghosts are relevant: an open proposal, or an accepted one whose registration is still shown. */
	bool HasSomethingToShow() const;

	// ---- the panel's buttons and the console twins ----
	/** Origin = staging row origin (UE world cm); unset = Python's default spot. */
	void Seed(const FString& ResearchPath, TOptional<FVector> OriginCm, double RowYawDeg);
	void Accept();
	void Reject();
	void RetryRegistration();
	void RequestRefresh();
	/** An ACCEPTED proposal whose registration is no longer running: its card may be closed. */
	bool CanDismiss() const;
	/** Hide the card of the current (accepted) proposal. A different proposal, or this one re-opened, shows it again. */
	void Dismiss();

	// ---- hover ----
	void SetConsoleHover(const FString& EntryIdOrNone);
	void SetRowHover(const FString& EntryId);
	void ClearRowHover(const FString& EntryId);
	FString GetHoveredEntry() const { return HoveredApplied; }

	void HandleNotify(const FString& StagePath, const FString& ProposalId, int32 Revision, const FString& State);

	/** JSON for the dump / unattended runs. */
	FString Describe() const;
	/** Last status line (the panel's footer; refusals land here too). */
	const FString& GetStatusLine() const { return StatusLine; }

	/**
	 * The agent chat request's context.surface: "dressing" while Set Design is the mode and the OPEN stage's dressing
	 * proposal is OPEN (TheatreDressing::ChatSurfaceFor); empty otherwise. Read by the docked and viewport chats on send.
	 */
	static FString CurrentChatSurface();

	/** The scene root of the open stage (.../{seq}_scene.usda), empty when none. */
	static FString ResolveStagePath(AUsdStageActor** OutStage = nullptr);

private:
	struct FGhostEntry
	{
		TWeakObjectPtr<AActor> Actor;
		/** Fingerprint of what the ghost was built from (parts + name): a rebuild only when it changed. */
		FString BuiltFrom;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Components;
	};

	struct FKitMesh;

	bool CallPythonString(const FString& Cmd, const TSharedRef<class FJsonObject>& Kwargs, FString& OutValue, FString& OutError);
	void DoRefresh();
	void ApplyView(FTheatreDressingView&& NewView);
	bool TickWork(float DeltaTime);
	void UpdateViewportHover();
	void ApplyHover();

	void SyncGhosts();
	void DestroyGhosts();
	void SetGhostsVisible(bool bVisible);
	TSharedPtr<FKitMesh> GetKitMesh(const FString& KitItem, const FString& KitItemType);

	void BeginRegistration(const FString& ProposalId, bool bRetry);
	bool PollRegistration(float DeltaTime);
	void ReportRegistration(const FTheatreDressingRegistration& Registration);

	void SetStatus(const FString& Line);
	void MountPanel();
	bool TickMountPanel(float DeltaTime);

	FTheatreDressingView View;
	FString ViewStagePath;
	bool bBusy = false;
	bool bRefreshQueued = false;
	bool bNotifyTickQueued = false;
	/** A read raised (e.g. an older theatre_py without the handler): no more POLLING until a notify or an explicit action. */
	bool bReadFailed = false;
	bool bRegistering = false;
	FString RegisteringProposalId;
	/** The accepted proposal whose card the user closed (Dismiss); empty = nothing closed. */
	FString DismissedProposalId;
	FString StatusLine;

	TMap<FString, FGhostEntry> Ghosts;
	bool bGhostsVisible = true;
	TMap<FString, TSharedPtr<FKitMesh>> KitMeshes;

	FTheatreDressingHover Hover;
	FString HoveredApplied;

	FTSTicker::FDelegateHandle TickHandle;
	FTSTicker::FDelegateHandle RegistrationTicker;
	FTSTicker::FDelegateHandle MountTicker;
	double NextPollTime = 0.0;
	int32 MountAttempts = 0;
	TSharedPtr<SWidget> PanelOverlay;
};
