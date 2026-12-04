// Copyright Mihira Visual Labs Pvt Ltd.

#include "SetDesign/TheatreDressingProposal.h"

#include "SetDesign/STheatreDressingPanel.h"
#include "Generate/TheatreGenerateBuildService.h"
#include "SetDesign/TheatreGhostLook.h"

#include "Actors/TheatreGhostActor.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "ITheatreViewportService.h"
#include "TheatreSky.h"
#include "TheatreStageSettings.h"
#include "TheatreStatics.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ITransaction.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "SceneView.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Slate/SceneViewport.h"
#include "UObject/StrongObjectPtr.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SViewport.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreDressing, Log, All);

#define LOCTEXT_NAMESPACE "TheatreDressingProposal"

namespace TheatreDressingService
{
	float GPollSeconds = 1.0f;
	FAutoConsoleVariableRef CVarPollSeconds(
		TEXT("Theatre.Dressing.PollSeconds"), GPollSeconds,
		TEXT("Seconds between reads of the set dressing proposal while one is open (5x that while none is known). 0 = notify only."));

	int32 GDebugFailAfterAccept = 0;
	FAutoConsoleVariableRef CVarDebugFailAfterAccept(
		TEXT("Theatre.Dressing.Debug.FailAfterAccept"), GDebugFailAfterAccept,
		TEXT("TEST ONLY, one-shot: treat the next SUCCESSFUL accept_dressing_proposal as a mid-batch failure, so the C++ undo of ")
		TEXT("the Accept transaction runs on real placements. Python's own store still records the accept (it is not told)."));

	constexpr float RegistrationPollSeconds = 0.25f;

	void PostNotification(const FText& Message, bool bFailure, float DurationSeconds = 6.f)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = DurationSeconds;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bFailure ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
		}
	}

	TSharedPtr<FJsonObject> ReadObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
		return (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid()) ? Root : nullptr;
	}

	FString WriteJson(const TSharedRef<FJsonObject>& Obj)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Obj, Writer);
		return Out;
	}

	TArray<TSharedPtr<FJsonValue>> VecJson(const FVector& V)
	{
		return {MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)};
	}

	TSharedRef<FJsonObject> BoxJson(const FBox& Box)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetBoolField(TEXT("valid"), Box.IsValid != 0);
		if (Box.IsValid)
		{
			O->SetArrayField(TEXT("min"), VecJson(Box.Min));
			O->SetArrayField(TEXT("max"), VecJson(Box.Max));
		}
		return O;
	}

	/** Engine basic shape for a kit item when its real mesh cannot be had (per-item fallback). */
	const TCHAR* FallbackShapePath(const FString& KitItem)
	{
		if (KitItem == TEXT("cylinder") || KitItem == TEXT("tube") || KitItem == TEXT("torus"))
		{
			return TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
		}
		if (KitItem == TEXT("sphere") || KitItem == TEXT("hemisphere"))
		{
			return TEXT("/Engine/BasicShapes/Sphere.Sphere");
		}
		if (KitItem == TEXT("cone"))
		{
			return TEXT("/Engine/BasicShapes/Cone.Cone");
		}
		if (KitItem == TEXT("plane"))
		{
			return TEXT("/Engine/BasicShapes/Plane.Plane");
		}
		return TEXT("/Engine/BasicShapes/Cube.Cube");
	}

	FString PartsFingerprint(const FTheatreDressingEntry& Entry)
	{
		FString Out = Entry.Name;
		for (const FTheatreDressingPart& P : Entry.Parts)
		{
			Out += FString::Printf(TEXT("|%s/%s %.3f %.3f %.3f %.3f %.3f %.3f %.5f %.5f %.5f %.5f"), *P.KitItemType, *P.KitItem,
				P.CenterCm.X, P.CenterCm.Y, P.CenterCm.Z, P.SizeCm.X, P.SizeCm.Y, P.SizeCm.Z, P.Rotation.X, P.Rotation.Y, P.Rotation.Z, P.Rotation.W);
		}
		return Out;
	}

	FString ViewSignature(const FTheatreDressingView& V)
	{
		FString Out = FString::Printf(TEXT("%d|%s|%d|%s|%d|%s|%s|%d"), V.bValid ? 1 : 0, *V.ProposalId, V.Revision, *V.State, V.Entries.Num(),
			*V.Registration.State, *V.Registration.Message, V.Registration.Items.Num());
		for (const FTheatreDressingEntry& E : V.Entries)
		{
			Out += TEXT("|") + E.EntryId + TEXT(":") + E.Status;
		}
		return Out;
	}

	/** The blockout kit's directory, passed to Python explicitly (theatre_py never locates the plugin itself). */
	FString KitRoot()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
		return Plugin.IsValid() ? FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetContentDir(), TEXT("BlockoutKit"))) : FString();
	}

	void AddKitRoot(const TSharedRef<FJsonObject>& Kwargs)
	{
		const FString Root = KitRoot();
		if (!Root.IsEmpty())
		{
			Kwargs->SetStringField(TEXT("kit_root"), Root);
		}
	}

	bool IsShotDesign()
	{
		return UTheatreStatics::IsShotDesignMode();
	}
}

// Python's winding: (v1-v0)x(v2-v0) points OUTWARD in UE; GeometryCore's outward normal is (v2-v0)x(v1-v0)
// (VectorUtil::Normal, left-handed), so each triangle is appended as (i0, i2, i1). The contract is CHECKED on the data
// (signed volume about the centre); a mesh that disagrees is appended as sent, with a note.
bool TheatreDressing::BuildKitDynamicMesh(const FTheatreKitMeshData& Data, UE::Geometry::FDynamicMesh3& OutMesh, FString& OutNote)
{
	{
		using namespace UE::Geometry;
		OutMesh = FDynamicMesh3();
		OutMesh.EnableAttributes();
		const FVector Centre = Data.LocalBounds.IsValid ? Data.LocalBounds.GetCenter() : FBox(Data.Vertices).GetCenter();
		double Outwardness = 0.0;
		for (int32 T = 0; T + 2 < Data.Triangles.Num(); T += 3)
		{
			const FVector& A = Data.Vertices[Data.Triangles[T]];
			const FVector& B = Data.Vertices[Data.Triangles[T + 1]];
			const FVector& C = Data.Vertices[Data.Triangles[T + 2]];
			Outwardness += FVector::DotProduct(FVector::CrossProduct(B - A, C - A), (A + B + C) / 3.0 - Centre);
		}
		const bool bContractHolds = Outwardness >= 0.0;
		if (!bContractHolds)
		{
			OutNote += TEXT("winding is inward-facing by the contract's rule; appended as sent. ");
		}
		TArray<int32> Map;
		Map.Reserve(Data.Vertices.Num());
		for (const FVector& V : Data.Vertices)
		{
			Map.Add(OutMesh.AppendVertex(FVector3d(V)));
		}
		int32 Split = 0;
		for (int32 T = 0; T + 2 < Data.Triangles.Num(); T += 3)
		{
			int32 I0 = Map[Data.Triangles[T]];
			int32 I1 = Map[Data.Triangles[T + 1]];
			int32 I2 = Map[Data.Triangles[T + 2]];
			if (bContractHolds)
			{
				Swap(I1, I2);
			}
			if (I0 == I1 || I1 == I2 || I0 == I2)
			{
				continue; // degenerate
			}
			if (OutMesh.AppendTriangle(I0, I1, I2) < 0)
			{
				// Non-manifold edge: give this triangle its own vertices (a ghost only has to render).
				const int32 N0 = OutMesh.AppendVertex(OutMesh.GetVertex(I0));
				const int32 N1 = OutMesh.AppendVertex(OutMesh.GetVertex(I1));
				const int32 N2 = OutMesh.AppendVertex(OutMesh.GetVertex(I2));
				if (OutMesh.AppendTriangle(N0, N1, N2) >= 0)
				{
					++Split;
				}
			}
		}
		if (Split > 0)
		{
			OutNote += FString::Printf(TEXT("%d non-manifold triangle(s) split. "), Split);
		}
		if (OutMesh.TriangleCount() == 0)
		{
			OutNote += TEXT("no triangles. ");
			return false;
		}
		FDynamicMeshNormalOverlay* Normals = OutMesh.Attributes()->PrimaryNormals();
		FMeshNormals::InitializeOverlayTopologyFromOpeningAngle(&OutMesh, Normals, 30.0);
		FMeshNormals::QuickRecomputeOverlayNormals(OutMesh);
		return true;
	}
}

// =========================================================================================================
// Kit mesh cache
// =========================================================================================================

struct UTheatreDressingProposalService::FKitMesh
{
	bool bDynamic = false;
	UE::Geometry::FDynamicMesh3 Mesh;
	TStrongObjectPtr<UStaticMesh> Fallback;
	FBox LocalBounds = FBox(ForceInit);
	/** "python" | "fallback:<asset>" */
	FString Source;
	FString Note;
};

// =========================================================================================================
// Transaction helper
// =========================================================================================================

FTheatreDressingTransactionOutcome TheatreDressing::RunAcceptTransaction(const FText& Title, AUsdStageActor* StageActor, TFunctionRef<bool(FString& OutError)> Work)
{
	FTheatreDressingTransactionOutcome Out;
	if (!GEditor || !GEditor->Trans)
	{
		Out.Error = TEXT("no editor transaction buffer");
		return Out;
	}
	if (GUndo != nullptr || GIsTransacting)
	{
		Out.Error = TEXT("another transaction is open");
		return Out;
	}

	FGuid TransactionId;
	{
		FScopedTransaction Transaction(Title);
		if (!GUndo)
		{
			Out.Error = TEXT("the transaction could not be opened");
			return Out;
		}
		Out.bOpened = true;
		TransactionId = GUndo->GetContext().TransactionId;
		if (StageActor)
		{
			StageActor->Modify();
		}
		Out.bWorkOk = Work(Out.Error);
	}	// closes here: PreTransactionFinalized -> the stage actor drains its notices; the transactor holds the edits

	if (Out.bWorkOk)
	{
		return Out;
	}

	// Undo exactly OUR transaction, now, and drop it (no redo entry). Refuse if anything else is newest.
	UTransactor* Trans = GEditor->Trans;
	const int32 Num = Trans->GetQueueLength();
	const FTransaction* Newest = Num > 0 ? Trans->GetTransaction(Num - 1) : nullptr;
	if (!Newest || Newest->GetContext().TransactionId != TransactionId || Trans->GetUndoCount() != 0)
	{
		Out.Error += TEXT(" | the failed Accept could NOT be undone automatically (it is not the newest transaction)");
		return Out;
	}
	Out.bReverted = GEditor->UndoTransaction(/*bCanRedo*/ false);
	if (!Out.bReverted)
	{
		Out.Error += TEXT(" | the failed Accept could NOT be undone automatically (UndoTransaction refused)");
	}
	return Out;
}

// =========================================================================================================
// Library
// =========================================================================================================

void UTheatreDressingProposalLibrary::NotifyDressingProposalChanged(const FString& StagePath, const FString& ProposalId, int32 Revision, const FString& State)
{
	if (UTheatreDressingProposalService* Service = UTheatreDressingProposalService::Get())
	{
		Service->HandleNotify(StagePath, ProposalId, Revision, State);
	}
}

FString UTheatreDressingProposalLibrary::DescribeDressing()
{
	const UTheatreDressingProposalService* Service = UTheatreDressingProposalService::Get();
	return Service ? Service->Describe() : FString(TEXT("{}"));
}

FString UTheatreDressingProposalLibrary::DescribeUndoBuffer()
{
	TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
	UTransactor* Trans = GEditor ? GEditor->Trans.Get() : nullptr;
	const int32 Num = Trans ? Trans->GetQueueLength() : 0;
	O->SetNumberField(TEXT("queue_length"), Num);
	O->SetNumberField(TEXT("undo_count"), Trans ? Trans->GetUndoCount() : 0);
	TArray<TSharedPtr<FJsonValue>> Titles;
	for (int32 I = FMath::Max(0, Num - 5); I < Num; ++I)
	{
		if (const FTransaction* T = Trans->GetTransaction(I))
		{
			Titles.Add(MakeShared<FJsonValueString>(T->GetTitle().ToString()));
		}
	}
	O->SetArrayField(TEXT("newest_titles"), Titles);
	return TheatreDressingService::WriteJson(O);
}

// =========================================================================================================
// Service: lifecycle
// =========================================================================================================

UTheatreDressingProposalService* UTheatreDressingProposalService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreDressingProposalService>() : nullptr;
}

void UTheatreDressingProposalService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreDressingProposalService::TickWork), 0.f);
	MountTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreDressingProposalService::TickMountPanel), 0.5f);
}

void UTheatreDressingProposalService::Deinitialize()
{
	for (FTSTicker::FDelegateHandle* H : {&TickHandle, &RegistrationTicker, &MountTicker})
	{
		if (H->IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(*H);
			H->Reset();
		}
	}
	if (PanelOverlay.IsValid())
	{
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			VS->RemoveViewportOverlay(PanelOverlay.ToSharedRef());
		}
		PanelOverlay.Reset();
	}
	DestroyGhosts();
	KitMeshes.Reset();
	OnViewChanged.Clear();
	Super::Deinitialize();
}

bool UTheatreDressingProposalService::HasSomethingToShow() const
{
	if (bBusy || bRegistering || View.IsOpen())
	{
		return true;
	}
	if (!DismissedProposalId.IsEmpty() && DismissedProposalId == View.ProposalId)
	{
		return false; // the user closed this accepted proposal's card
	}
	return View.IsAccepted() && View.Registration.bPresent && View.Registration.State != TEXT("none");
}

bool UTheatreDressingProposalService::CanDismiss() const
{
	return View.IsAccepted() && !bBusy && !bRegistering;
}

void UTheatreDressingProposalService::Dismiss()
{
	if (!CanDismiss())
	{
		return;
	}
	DismissedProposalId = View.ProposalId;
	UE_LOG(LogTheatreDressing, Log, TEXT("card closed for accepted proposal %s"), *View.ProposalId);
	SetStatus(FString()); // broadcasts: the panel's visibility is re-read
}

FString UTheatreDressingProposalService::ResolveStagePath(AUsdStageActor** OutStage)
{
	if (OutStage)
	{
		*OutStage = nullptr;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	AUsdStageActor* Stage = TheatreSky::FindStageActor(World);
	if (!Stage)
	{
		return FString();
	}
	const UE::FUsdStage UsdStage = Stage->GetUsdStage();
	if (!UsdStage)
	{
		return FString();
	}
	if (OutStage)
	{
		*OutStage = Stage;
	}
	return UsdStage.GetRootLayer().GetRealPath();
}

void UTheatreDressingProposalService::SetStatus(const FString& Line)
{
	StatusLine = Line;
	OnViewChanged.Broadcast();
}

bool UTheatreDressingProposalService::CallPythonString(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutValue, FString& OutError)
{
	const bool bOk = UTheatreStatics::TheatreExecutePythonCmdString(Cmd, Kwargs, OutValue, OutError);
	if (!bOk)
	{
		UE_LOG(LogTheatreDressing, Warning, TEXT("%s failed: %s"), *Cmd, *TheatreDressing::LastErrorLine(OutError));
	}
	return bOk;
}

// =========================================================================================================
// Reading
// =========================================================================================================

void UTheatreDressingProposalService::HandleNotify(const FString& StagePath, const FString& ProposalId, int32 Revision, const FString& State)
{
	UE_LOG(LogTheatreDressing, Verbose, TEXT("notify: %s rev %d %s (%s)"), *ProposalId, Revision, *State, *StagePath);
	if (!bNotifyTickQueued)
	{
		bNotifyTickQueued = true;
		TWeakObjectPtr<UTheatreDressingProposalService> WeakThis(this);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float)
		{
			if (UTheatreDressingProposalService* Self = WeakThis.Get())
			{
				Self->bNotifyTickQueued = false;
				Self->RequestRefresh();
			}
			return false;
		}), 0.f);
	}
}

void UTheatreDressingProposalService::RequestRefresh()
{
	bReadFailed = false; // an explicit ask (or a notify) always reads
	if (bRefreshQueued)
	{
		return;
	}
	bRefreshQueued = true;
	TWeakObjectPtr<UTheatreDressingProposalService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis](bool /*bWasDeferred*/)
	{
		if (UTheatreDressingProposalService* Self = WeakThis.Get())
		{
			Self->bRefreshQueued = false;
			Self->DoRefresh();
		}
	});
}

FString UTheatreDressingProposalService::CurrentChatSurface()
{
	const UTheatreDressingProposalService* S = Get();
	if (!S)
	{
		return FString();
	}
	const FString StagePath = ResolveStagePath();
	const bool bOpenForStage = S->View.IsOpen() && !StagePath.IsEmpty() && S->ViewStagePath == StagePath;
	return TheatreDressing::ChatSurfaceFor(!TheatreDressingService::IsShotDesign() && !StagePath.IsEmpty(), bOpenForStage);
}

void UTheatreDressingProposalService::DoRefresh()
{
	const FString StagePath = ResolveStagePath();
	if (StagePath.IsEmpty())
	{
		if (View.bValid)
		{
			ApplyView(FTheatreDressingView());
		}
		return;
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	FString Json, Error;
	if (!CallPythonString(TEXT("querylib.get_dressing_proposal"), Kwargs, Json, Error))
	{
		// Stop polling: a missing handler (older theatre_py) must not raise on a timer. A notify or an explicit action
		// (Seed, Refresh, Accept, ...) reads again.
		if (!bReadFailed)
		{
			UE_LOG(LogTheatreDressing, Warning, TEXT("set dressing polling paused after a failed read; Theatre.Dressing.Refresh reads again"));
		}
		bReadFailed = true;
		return;
	}
	FTheatreDressingView NewView;
	FString ParseError;
	if (!TheatreDressing::ParseView(Json, NewView, ParseError))
	{
		UE_LOG(LogTheatreDressing, Warning, TEXT("get_dressing_proposal: %s"), *ParseError);
		bReadFailed = true;
		return;
	}
	bReadFailed = false;
	ViewStagePath = StagePath;
	ApplyView(MoveTemp(NewView));
}

void UTheatreDressingProposalService::ApplyView(FTheatreDressingView&& NewView)
{
	const FString Before = TheatreDressingService::ViewSignature(View);
	if (NewView.bValid)
	{
		bReadFailed = false; // Python answered: polling may resume
	}
	View = MoveTemp(NewView);
	SyncGhosts();
	TSet<FString> Live;
	Ghosts.GetKeys(Live);
	Hover.Prune(Live);
	ApplyHover();
	if (TheatreDressingService::ViewSignature(View) != Before)
	{
		OnViewChanged.Broadcast();
	}
}

bool UTheatreDressingProposalService::TickWork(float /*DeltaTime*/)
{
	const bool bShowGhosts = !TheatreDressingService::IsShotDesign();
	if (bShowGhosts != bGhostsVisible)
	{
		SetGhostsVisible(bShowGhosts);
	}

	// Slow poll: the agent's propose path may change the store without a notify.
	const double Now = FPlatformTime::Seconds();
	if (TheatreDressingService::GPollSeconds > 0.f && !bReadFailed && Now >= NextPollTime && !bBusy && GUndo == nullptr && !GIsTransacting)
	{
		const double Interval = TheatreDressingService::GPollSeconds * ((View.IsOpen() || bRegistering) ? 1.0 : 5.0);
		NextPollTime = Now + Interval;
		AUsdStageActor* Stage = nullptr;
		if (!ResolveStagePath(&Stage).IsEmpty())
		{
			DoRefresh();
		}
		else if (View.bValid)
		{
			ApplyView(FTheatreDressingView());
		}
	}

	UpdateViewportHover();
	return true;
}

// =========================================================================================================
// Hover
// =========================================================================================================

void UTheatreDressingProposalService::SetConsoleHover(const FString& EntryIdOrNone)
{
	Hover.SetConsole(EntryIdOrNone);
	ApplyHover();
}

void UTheatreDressingProposalService::SetRowHover(const FString& EntryId)
{
	Hover.SetRow(EntryId);
	ApplyHover();
}

void UTheatreDressingProposalService::ClearRowHover(const FString& EntryId)
{
	Hover.ClearRow(EntryId);
	ApplyHover();
}

void UTheatreDressingProposalService::ApplyHover()
{
	FString Effective = Hover.Effective();
	if (!Ghosts.Contains(Effective) || !bGhostsVisible)
	{
		Effective.Reset();
	}
	if (Effective != HoveredApplied)
	{
		HoveredApplied = Effective;
		TheatreGhostLook::SetHovered(HoveredApplied);
	}
}

void UTheatreDressingProposalService::UpdateViewportHover()
{
	FString Picked;
	if (Ghosts.Num() > 0 && bGhostsVisible && FSlateApplication::IsInitialized())
	{
		FEditorViewportClient* Client = TheatreGhostLook::FindViewportClient();
		FViewport* Viewport = Client ? Client->Viewport : nullptr;
		if (Viewport && Viewport->IsSlateViewport())
		{
			FSceneViewport* SceneViewport = static_cast<FSceneViewport*>(Viewport);
			const TSharedPtr<SViewport> Widget = SceneViewport->GetViewportWidget().Pin();
			const FGeometry& Geometry = SceneViewport->GetCachedGeometry();
			const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
			const FVector2D LocalSize = Geometry.GetLocalSize();
			if (Widget.IsValid() && Widget->IsHovered() && Geometry.IsUnderLocation(Cursor) && LocalSize.X > 1.0 && LocalSize.Y > 1.0)
			{
				const FVector2D Local = Geometry.AbsoluteToLocal(Cursor);
				const FIntPoint Pixels = Viewport->GetSizeXY();
				const FVector2D Pixel(Local.X * Pixels.X / LocalSize.X, Local.Y * Pixels.Y / LocalSize.Y);
				FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Viewport, Client->GetScene(), Client->EngineShowFlags).SetRealtimeUpdate(true));
				if (FSceneView* SceneView = Client->CalcSceneView(&Family))
				{
					FVector Origin, Direction;
					SceneView->DeprojectFVector2D(Pixel, Origin, Direction);
					Picked = TheatreDressing::PickEntry(Origin, Direction, View.Entries);
					if (!Ghosts.Contains(Picked))
					{
						Picked.Reset();
					}
				}
			}
		}
	}
	Hover.SetViewport(Picked);
	ApplyHover();
}

// =========================================================================================================
// Ghosts
// =========================================================================================================

TSharedPtr<UTheatreDressingProposalService::FKitMesh> UTheatreDressingProposalService::GetKitMesh(const FString& KitItem, const FString& KitItemType)
{
	const FString Key = KitItemType + TEXT("/") + KitItem;
	if (const TSharedPtr<FKitMesh>* Found = KitMeshes.Find(Key))
	{
		return *Found;
	}
	TSharedPtr<FKitMesh> Kit = MakeShared<FKitMesh>();
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("kit_item"), KitItem);
	Kwargs->SetStringField(TEXT("kit_item_type"), KitItemType.IsEmpty() ? FString(TEXT("props")) : KitItemType);
	TheatreDressingService::AddKitRoot(Kwargs);
	FString Json, Error;
	if (CallPythonString(TEXT("assetlib.get_kit_item_mesh"), Kwargs, Json, Error))
	{
		FTheatreKitMeshData Data;
		FString ParseError;
		if (TheatreDressing::ParseKitMesh(Json, Data, ParseError) && TheatreDressing::BuildKitDynamicMesh(Data, Kit->Mesh, Kit->Note))
		{
			Kit->bDynamic = true;
			Kit->LocalBounds = Data.LocalBounds;
			Kit->Source = TEXT("python");
		}
		else
		{
			Kit->Note += ParseError;
		}
	}
	else
	{
		Kit->Note = TheatreDressing::LastErrorLine(Error);
	}
	if (!Kit->bDynamic)
	{
		const TCHAR* Path = TheatreDressingService::FallbackShapePath(KitItem);
		Kit->Fallback.Reset(LoadObject<UStaticMesh>(nullptr, Path));
		if (Kit->Fallback.IsValid())
		{
			Kit->LocalBounds = Kit->Fallback->GetBoundingBox();
			Kit->Source = FString(TEXT("fallback:")) + Path;
		}
		UE_LOG(LogTheatreDressing, Warning, TEXT("kit item %s: no real mesh (%s); drawn as %s"), *Key, *Kit->Note, *Kit->Source);
	}
	else if (!Kit->Note.IsEmpty())
	{
		UE_LOG(LogTheatreDressing, Warning, TEXT("kit item %s: %s"), *Key, *Kit->Note);
	}
	else
	{
		UE_LOG(LogTheatreDressing, Log, TEXT("kit item %s: %d triangles, local bounds %s"), *Key, Kit->Mesh.TriangleCount(), *Kit->LocalBounds.ToString());
	}
	KitMeshes.Add(Key, Kit);
	return Kit;
}

void UTheatreDressingProposalService::DestroyGhosts()
{
	for (TPair<FString, FGhostEntry>& Pair : Ghosts)
	{
		TheatreGhostLook::RemoveGroup(Pair.Key);
		if (AActor* A = Pair.Value.Actor.Get())
		{
			A->Destroy();
		}
	}
	Ghosts.Reset();
	HoveredApplied.Reset();
}

void UTheatreDressingProposalService::SetGhostsVisible(bool bVisible)
{
	bGhostsVisible = bVisible;
	for (TPair<FString, FGhostEntry>& Pair : Ghosts)
	{
		if (AActor* A = Pair.Value.Actor.Get())
		{
			A->SetIsTemporarilyHiddenInEditor(!bVisible);
		}
	}
	ApplyHover();
}

void UTheatreDressingProposalService::SyncGhosts()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TMap<FString, const FTheatreDressingEntry*> Wanted;
	if (View.IsOpen())
	{
		for (const FTheatreDressingEntry& E : View.Entries)
		{
			if (E.IsProposed() && E.Parts.Num() > 0)
			{
				Wanted.Add(E.EntryId, &E);
			}
		}
	}

	// Drop ghosts no longer wanted, or whose parts / name changed, or whose actor went away.
	for (auto It = Ghosts.CreateIterator(); It; ++It)
	{
		const FTheatreDressingEntry* const* E = Wanted.Find(It.Key());
		const bool bKeep = E && It.Value().Actor.IsValid() && It.Value().BuiltFrom == TheatreDressingService::PartsFingerprint(**E);
		if (!bKeep)
		{
			TheatreGhostLook::RemoveGroup(It.Key());
			if (AActor* A = It.Value().Actor.Get())
			{
				A->Destroy();
			}
			It.RemoveCurrent();
		}
	}
	if (!World)
	{
		return;
	}

	for (const TPair<FString, const FTheatreDressingEntry*>& Pair : Wanted)
	{
		if (Ghosts.Contains(Pair.Key))
		{
			continue;
		}
		const FTheatreDressingEntry& Entry = *Pair.Value;
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ATheatreGhostActor* Actor = World->SpawnActor<ATheatreGhostActor>(ATheatreGhostActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!Actor)
		{
			continue;
		}
		Actor->SetActorEnableCollision(false);
#if WITH_EDITOR
		Actor->SetActorLabel(FString::Printf(TEXT("Dressing ghost %s"), *Entry.EntryId));
#endif
		USceneComponent* Root = Actor->GetRootComponent();
		TArray<UPrimitiveComponent*> Made;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> MadeWeak;
		for (const FTheatreDressingPart& Part : Entry.Parts)
		{
			const TSharedPtr<FKitMesh> Kit = GetKitMesh(Part.KitItem, Part.KitItemType);
			if (!Kit.IsValid() || (!Kit->bDynamic && !Kit->Fallback.IsValid()))
			{
				UE_LOG(LogTheatreDressing, Warning, TEXT("entry %s: part %s/%s has nothing to draw"), *Entry.EntryId, *Part.KitItemType, *Part.KitItem);
				continue;
			}
			UMeshComponent* C = nullptr;
			if (Kit->bDynamic)
			{
				UDynamicMeshComponent* D = NewObject<UDynamicMeshComponent>(Actor, NAME_None, RF_Transient);
				UE::Geometry::FDynamicMesh3 Copy = Kit->Mesh;
				D->SetMesh(MoveTemp(Copy));
				C = D;
			}
			else
			{
				UStaticMeshComponent* S = NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
				S->SetStaticMesh(Kit->Fallback.Get());
				C = S;
			}
			C->SetMobility(EComponentMobility::Movable);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetGenerateOverlapEvents(false);
			C->SetCanEverAffectNavigation(false);
			C->SetCastShadow(false);
			C->bSelectable = false;
			C->SetupAttachment(Root);
			C->RegisterComponent();
			Actor->AddInstanceComponent(C);
			C->SetWorldTransform(TheatreDressing::FitPartTransform(Kit->LocalBounds, Part));
			Made.Add(C);
			MadeWeak.Add(C);
		}
		if (Made.Num() == 0)
		{
			Actor->Destroy();
			continue;
		}
		if (!bGhostsVisible)
		{
			Actor->SetIsTemporarilyHiddenInEditor(true);
		}
		const FString Label = !Entry.Name.IsEmpty() ? Entry.Name : (!Entry.ItemKey.IsEmpty() ? Entry.ItemKey : Entry.DressingId);
		TheatreGhostLook::SetGroup(Entry.EntryId, Label, Made);
		FGhostEntry& G = Ghosts.Add(Entry.EntryId);
		G.Actor = Actor;
		G.BuiltFrom = TheatreDressingService::PartsFingerprint(Entry);
		G.Components = MoveTemp(MadeWeak);
	}
}

// =========================================================================================================
// Verbs
// =========================================================================================================

void UTheatreDressingProposalService::Seed(const FString& ResearchPath, TOptional<FVector> OriginCm, double RowYawDeg)
{
	if (bBusy)
	{
		SetStatus(TEXT("Busy - try again in a moment."));
		return;
	}
	const FString StagePath = ResolveStagePath();
	if (StagePath.IsEmpty())
	{
		SetStatus(TEXT("Seed refused: no scene is open."));
		return;
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("research_path"), ResearchPath);
	if (OriginCm.IsSet())
	{
		Kwargs->SetArrayField(TEXT("origin_cm"), TheatreDressingService::VecJson(OriginCm.GetValue()));
	}
	Kwargs->SetNumberField(TEXT("row_yaw_deg"), RowYawDeg);
	TheatreDressingService::AddKitRoot(Kwargs);
	FString Json, Error;
	if (!CallPythonString(TEXT("stagelib.seed_dressing_proposal"), Kwargs, Json, Error))
	{
		const FString Why = TheatreDressing::LastErrorLine(Error);
		SetStatus(FString::Printf(TEXT("Seed refused: %s"), *Why));
		TheatreDressingService::PostNotification(FText::Format(LOCTEXT("SeedRefused", "Set dressing was not seeded: {0}"), FText::FromString(Why)), true, 10.f);
		return;
	}
	FTheatreDressingView NewView;
	FString ParseError;
	if (TheatreDressing::ParseView(Json, NewView, ParseError))
	{
		ViewStagePath = StagePath;
		ApplyView(MoveTemp(NewView));
		// Doc 140 s2 (lead ruling 2): each script prop's v001 starts building now, one agent run at a time; its Generate It
		// tab appears when it is ready.
		FString GenerateLine;
		if (UTheatreGenerateBuildService* Builds = UTheatreGenerateBuildService::Get())
		{
			TArray<FString> AlreadyBuilt;
			const int32 Queued = Builds->EnqueueSeedBuilds(View, &AlreadyBuilt);
			if (Queued > 0 || AlreadyBuilt.Num() > 0)
			{
				GenerateLine = FString::Printf(TEXT(" Generate It: %d script prop(s) queued"), Queued);
				if (AlreadyBuilt.Num() > 0)
				{
					GenerateLine += FString::Printf(TEXT(", already built: %s"), *FString::Join(AlreadyBuilt, TEXT(", ")));
				}
				GenerateLine += TEXT(".");
			}
		}
		SetStatus(FString::Printf(TEXT("Seeded %d item(s).%s"), View.Entries.Num(), *GenerateLine));
		UE_LOG(LogTheatreDressing, Log, TEXT("seeded %s rev %d: %d entries (%s)"), *View.ProposalId, View.Revision, View.Entries.Num(), *ResearchPath);
	}
	else
	{
		RequestRefresh();
	}
}

void UTheatreDressingProposalService::Accept()
{
	if (bBusy)
	{
		return;
	}
	if (!View.IsOpen())
	{
		SetStatus(TEXT("Nothing to accept: no open set dressing proposal."));
		return;
	}
	if (TheatreDressingService::IsShotDesign())
	{
		TheatreDressingService::PostNotification(LOCTEXT("AcceptShotDesign", "Set dressing is placed in master: switch to Set Design to accept it."), true);
		SetStatus(TEXT("Accept refused: switch to Set Design (dressing is placed in master)."));
		return;
	}
	FString LockedWhy;
	if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
	{
		SetStatus(FString::Printf(TEXT("Cannot accept now: %s"), *LockedWhy));
		return;
	}

	bBusy = true;
	OnViewChanged.Broadcast();
	const FString ProposalId = View.ProposalId;
	const int32 ShownRevision = View.Revision; // the revision the panel SHOWS: Python refuses if it moved
	TWeakObjectPtr<UTheatreDressingProposalService> WeakThis(this);

	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, ProposalId, ShownRevision](bool /*bWasDeferred*/)
	{
		UTheatreDressingProposalService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		struct FDone { UTheatreDressingProposalService* S; ~FDone() { S->bBusy = false; S->OnViewChanged.Broadcast(); } } Done{Self};

		AUsdStageActor* Stage = nullptr;
		const FString StagePath = ResolveStagePath(&Stage);
		if (StagePath.IsEmpty())
		{
			Self->SetStatus(TEXT("Accept refused: no scene is open."));
			return;
		}

		FString ResultJson;
		const double Start = FPlatformTime::Seconds();
		const FTheatreDressingTransactionOutcome Outcome = TheatreDressing::RunAcceptTransaction(
			LOCTEXT("AcceptTransaction", "Accept set dressing"), Stage,
			[&](FString& OutError) -> bool
			{
				const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
				Kwargs->SetStringField(TEXT("stage_path"), StagePath);
				Kwargs->SetStringField(TEXT("proposal_id"), ProposalId);
				Kwargs->SetNumberField(TEXT("expected_revision"), ShownRevision);
				TheatreDressingService::AddKitRoot(Kwargs);
				// The project root crosses explicitly (the AddAssetToStage rule); unset = Python derives it from the sequence path.
				const FString ProjRoot = GetDefault<UTheatreStageSettings>()->RootPath.Path;
				if (!ProjRoot.IsEmpty())
				{
					Kwargs->SetStringField(TEXT("proj_root"), ProjRoot);
				}
				FString PyError;
				if (!Self->CallPythonString(TEXT("stagelib.accept_dressing_proposal"), Kwargs, ResultJson, PyError))
				{
					OutError = TheatreDressing::LastErrorLine(PyError);
					return false;
				}
				if (TheatreDressingService::GDebugFailAfterAccept != 0)
				{
					TheatreDressingService::GDebugFailAfterAccept = 0;
					OutError = TEXT("forced failure after a successful accept (Theatre.Dressing.Debug.FailAfterAccept)");
					return false;
				}
				return true;
			});
		const double Seconds = FPlatformTime::Seconds() - Start;

		if (!Outcome.bWorkOk)
		{
			const FString Tail = !Outcome.bOpened ? FString()
				: (Outcome.bReverted ? FString(TEXT(" Master is unchanged.")) : FString(TEXT(" WARNING: master may hold part of it - check it before saving.")));
			UE_LOG(LogTheatreDressing, Warning, TEXT("accept of %s refused (%.2f s, reverted=%d): %s"), *ProposalId, Seconds, Outcome.bReverted ? 1 : 0, *Outcome.Error);
			Self->SetStatus(FString::Printf(TEXT("Not accepted: %s%s"), *Outcome.Error, *Tail));
			TheatreDressingService::PostNotification(FText::Format(LOCTEXT("AcceptRefused", "The set dressing was not accepted: {0}{1}"),
				FText::FromString(Outcome.Error), FText::FromString(Tail)), true, 12.f);
			Self->RequestRefresh();
			return;
		}

		const TSharedPtr<FJsonObject> Root = TheatreDressingService::ReadObject(ResultJson);
		int32 Placed = 0;
		const TArray<TSharedPtr<FJsonValue>>* PlacedList = nullptr;
		if (Root.IsValid() && Root->TryGetArrayField(TEXT("placed"), PlacedList) && PlacedList)
		{
			Placed = PlacedList->Num();
			for (const TSharedPtr<FJsonValue>& P : *PlacedList)
			{
				const TSharedPtr<FJsonObject>* PO = nullptr;
				if (P.IsValid() && P->TryGetObject(PO) && PO)
				{
					UE_LOG(LogTheatreDressing, Log, TEXT("placed %s (%s) at %s"), *(*PO)->GetStringField(TEXT("entry_id")),
						*(*PO)->GetStringField(TEXT("dressing_id")), *(*PO)->GetStringField(TEXT("prim_path")));
				}
			}
		}
		UE_LOG(LogTheatreDressing, Log, TEXT("accept of %s rev %d: %d placement(s) in one transaction, %.2f s"), *ProposalId, ShownRevision, Placed, Seconds);

		const TSharedPtr<FJsonObject>* ViewObj = nullptr;
		FTheatreDressingView NewView;
		FString ParseError;
		if (Root.IsValid() && Root->TryGetObjectField(TEXT("view"), ViewObj) && ViewObj && TheatreDressing::ParseViewObject(*ViewObj, NewView, ParseError))
		{
			Self->ApplyView(MoveTemp(NewView));
		}
		else
		{
			Self->RequestRefresh();
		}

		const FString Message = FString::Printf(
			TEXT("Placed %d items in master. Registering them in the catalog... Undo (Ctrl+Z) removes the placements but not the catalog entries."), Placed);
		Self->SetStatus(Message);
		TheatreDressingService::PostNotification(FText::FromString(Message), false, 10.f);
		Self->BeginRegistration(ProposalId, /*bRetry*/ false);
	});
}

void UTheatreDressingProposalService::Reject()
{
	if (bBusy || !View.IsOpen())
	{
		return;
	}
	const FString StagePath = ResolveStagePath();
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath.IsEmpty() ? View.StagePath : StagePath);
	Kwargs->SetStringField(TEXT("proposal_id"), View.ProposalId);
	FString Json, Error;
	if (!CallPythonString(TEXT("stagelib.reject_dressing_proposal"), Kwargs, Json, Error))
	{
		SetStatus(FString::Printf(TEXT("Reject refused: %s"), *TheatreDressing::LastErrorLine(Error)));
		RequestRefresh();
		return;
	}
	FTheatreDressingView NewView;
	FString ParseError;
	if (TheatreDressing::ParseView(Json, NewView, ParseError))
	{
		ApplyView(MoveTemp(NewView));
	}
	else
	{
		RequestRefresh();
	}
	SetStatus(TEXT("Proposal rejected. Nothing was written."));
}

void UTheatreDressingProposalService::RetryRegistration()
{
	if (bRegistering || View.ProposalId.IsEmpty())
	{
		return;
	}
	if (View.Registration.IsPartial() || View.Registration.HasItemRefusals())
	{
		// The panel offers no Retry here (same key = same fingerprint: the registrar replays its earlier answer); the
		// console twin still runs it, for diagnostics.
		UE_LOG(LogTheatreDressing, Display, TEXT("registration retry after a partial / per-item-refused result: the same key replays the registrar's earlier answer; %s"),
			TheatreDressing::PartialRegistrationHint);
	}
	BeginRegistration(View.ProposalId, /*bRetry*/ true);
}

// =========================================================================================================
// Registration (background, polled)
// =========================================================================================================

void UTheatreDressingProposalService::BeginRegistration(const FString& ProposalId, bool bRetry)
{
	const FString StagePath = ResolveStagePath();
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath.IsEmpty() ? View.StagePath : StagePath);
	Kwargs->SetStringField(TEXT("proposal_id"), ProposalId);
	const TCHAR* Cmd = bRetry ? TEXT("assetlib.register_dressing_retry") : TEXT("assetlib.register_dressing_begin");
	FString Json, Error;
	if (!CallPythonString(Cmd, Kwargs, Json, Error))
	{
		const FString Why = TheatreDressing::LastErrorLine(Error);
		SetStatus(FString::Printf(TEXT("Catalog registration did not start: %s"), *Why));
		TheatreDressingService::PostNotification(FText::Format(LOCTEXT("RegisterNotStarted", "Catalog registration did not start: {0}"), FText::FromString(Why)), true, 10.f);
		return;
	}
	const TSharedPtr<FJsonObject> Root = TheatreDressingService::ReadObject(Json);
	FString State, StartError;
	if (Root.IsValid())
	{
		Root->TryGetStringField(TEXT("state"), State);
		Root->TryGetStringField(TEXT("error"), StartError);
	}
	if (!StartError.IsEmpty() && State != TEXT("running") && State != TEXT("done"))
	{
		SetStatus(FString::Printf(TEXT("Catalog registration did not start: %s"), *StartError));
		TheatreDressingService::PostNotification(FText::Format(LOCTEXT("RegisterRefused", "Catalog registration did not start: {0}"), FText::FromString(StartError)), true, 10.f);
		return;
	}
	bRegistering = true;
	RegisteringProposalId = ProposalId;
	UE_LOG(LogTheatreDressing, Log, TEXT("registration %s for %s (state %s)"), bRetry ? TEXT("retry") : TEXT("begin"), *ProposalId, *State);
	if (!RegistrationTicker.IsValid())
	{
		RegistrationTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &UTheatreDressingProposalService::PollRegistration), TheatreDressingService::RegistrationPollSeconds);
	}
	OnViewChanged.Broadcast();
}

bool UTheatreDressingProposalService::PollRegistration(float /*DeltaTime*/)
{
	if (GUndo != nullptr || GIsTransacting)
	{
		return true; // not while an undo / transaction is running; next tick
	}
	FString Json, Error;
	if (!CallPythonString(TEXT("assetlib.register_dressing_poll"), MakeShared<FJsonObject>(), Json, Error))
	{
		bRegistering = false;
		RegistrationTicker.Reset();
		SetStatus(FString::Printf(TEXT("Catalog registration: polling failed: %s"), *TheatreDressing::LastErrorLine(Error)));
		return false;
	}
	FTheatreDressingPoll Poll;
	FString ParseError;
	if (!TheatreDressing::ParsePoll(Json, Poll, ParseError))
	{
		bRegistering = false;
		RegistrationTicker.Reset();
		SetStatus(FString::Printf(TEXT("Catalog registration: unreadable poll answer: %s"), *ParseError));
		return false;
	}
	if (Poll.State == TEXT("running"))
	{
		return true;
	}
	bRegistering = false;
	RegistrationTicker.Reset();
	if (Poll.State == TEXT("done") && Poll.Registration.bPresent)
	{
		ReportRegistration(Poll.Registration);
	}
	else
	{
		UE_LOG(LogTheatreDressing, Warning, TEXT("registration poll answered '%s' with no result (consumed elsewhere?); reading the stored record"), *Poll.State);
	}
	RequestRefresh();
	return false;
}

void UTheatreDressingProposalService::ReportRegistration(const FTheatreDressingRegistration& R)
{
	int32 Registered = 0, Already = 0, Refused = 0;
	for (const FTheatreDressingRegistrationItem& Item : R.Items)
	{
		if (Item.Status == TEXT("registered"))
		{
			++Registered;
		}
		else if (Item.Status == TEXT("already_registered"))
		{
			++Already;
		}
		else
		{
			++Refused;
		}
		UE_LOG(LogTheatreDressing, Log, TEXT("REGISTRATION ITEM %s: %s %s %s"), *Item.DressingId, *Item.Status, *Item.ErrorCode, *Item.Message);
	}
	UE_LOG(LogTheatreDressing, Log, TEXT("REGISTRATION %s key=%s registered=%d already=%d refused=%d message=%s"), *R.State, *R.RegistrationKey,
		Registered, Already, Refused, *R.Message);
	FString Line = FString::Printf(TEXT("Catalog: %s - %d registered, %d already registered, %d refused."), *R.State, Registered, Already, Refused);
	if (!R.Message.IsEmpty())
	{
		Line += TEXT(" ") + R.Message;
	}
	SetStatus(Line);
	TheatreDressingService::PostNotification(FText::FromString(Line), R.State != TEXT("registered"), 10.f);
}

// =========================================================================================================
// Panel mount + describe
// =========================================================================================================

bool UTheatreDressingProposalService::TickMountPanel(float /*DeltaTime*/)
{
	ITheatreViewportService* VS = GetTheatreViewportService();
	if (!VS)
	{
		// Not in Theatre.exe (or the bus is not up yet): give up after ~2 minutes; the console twins still work.
		if (++MountAttempts > 240)
		{
			MountTicker.Reset();
			return false;
		}
		return true;
	}
	MountPanel();
	MountTicker.Reset();
	return false;
}

void UTheatreDressingProposalService::MountPanel()
{
	ITheatreViewportService* VS = GetTheatreViewportService();
	if (!VS || PanelOverlay.IsValid())
	{
		return;
	}
	TWeakObjectPtr<UTheatreDressingProposalService> WeakThis(this);
	PanelOverlay = SNew(SBox)
		// SelfHitTestInvisible: the box fills the viewport; only the card takes clicks.
		.Visibility_Lambda([WeakThis]()
		{
			const UTheatreDressingProposalService* Self = WeakThis.Get();
			return (Self && Self->HasSomethingToShow() && !TheatreDressingService::IsShotDesign()) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		.Cursor(EMouseCursor::Default)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding_Lambda([]() -> FMargin
		{
			float Right = 0.f, Top = 0.f, Gap = 8.f;
			if (ITheatreViewportService* Bus = GetTheatreViewportService())
			{
				Gap = Bus->GetDockChromeGap();
				Right = Bus->GetDockEdgeChromeExtent(ETheatreDockEdge::Right);
				Top = Bus->GetDockEdgeChromeExtent(ETheatreDockEdge::Top);
			}
			// Clear the viewport toolbar row at the top.
			return FMargin(0.f, Top + Gap + 48.f, Right + Gap, 0.f);
		})
		[
			SNew(STheatreDressingPanel)
		];
	VS->AddViewportOverlay(PanelOverlay.ToSharedRef());
	UE_LOG(LogTheatreDressing, Log, TEXT("set dressing panel mounted (top-right viewport overlay)"));
}

FString UTheatreDressingProposalService::Describe() const
{
	using namespace TheatreDressingService;
	TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
	O->SetBoolField(TEXT("valid"), View.bValid);
	O->SetStringField(TEXT("stage_path"), ViewStagePath);
	O->SetStringField(TEXT("proposal_id"), View.ProposalId);
	O->SetNumberField(TEXT("revision"), View.Revision);
	O->SetStringField(TEXT("state"), View.State);
	O->SetBoolField(TEXT("busy"), bBusy);
	O->SetBoolField(TEXT("registering"), bRegistering);
	O->SetStringField(TEXT("status_line"), StatusLine);
	O->SetStringField(TEXT("hovered"), HoveredApplied);
	O->SetStringField(TEXT("hover_label"), TheatreGhostLook::GetVisibleLabel());
	O->SetNumberField(TEXT("ghost_look"), TheatreGhostLook::GetAppliedLook());
	O->SetBoolField(TEXT("ghosts_visible"), bGhostsVisible);
	O->SetBoolField(TEXT("polling_paused"), bReadFailed);
	TSharedRef<FJsonObject> Reg = MakeShared<FJsonObject>();
	Reg->SetBoolField(TEXT("present"), View.Registration.bPresent);
	Reg->SetStringField(TEXT("state"), View.Registration.State);
	Reg->SetStringField(TEXT("registration_key"), View.Registration.RegistrationKey);
	Reg->SetStringField(TEXT("message"), View.Registration.Message);
	TArray<TSharedPtr<FJsonValue>> RegItems;
	for (const FTheatreDressingRegistrationItem& I : View.Registration.Items)
	{
		TSharedRef<FJsonObject> IO = MakeShared<FJsonObject>();
		IO->SetStringField(TEXT("dressing_id"), I.DressingId);
		IO->SetStringField(TEXT("status"), I.Status);
		IO->SetStringField(TEXT("error_code"), I.ErrorCode);
		IO->SetStringField(TEXT("message"), I.Message);
		RegItems.Add(MakeShared<FJsonValueObject>(IO));
	}
	Reg->SetArrayField(TEXT("items"), RegItems);
	O->SetObjectField(TEXT("registration"), Reg);

	TArray<TSharedPtr<FJsonValue>> Entries;
	for (const FTheatreDressingEntry& E : View.Entries)
	{
		TSharedRef<FJsonObject> EO = MakeShared<FJsonObject>();
		EO->SetStringField(TEXT("entry_id"), E.EntryId);
		EO->SetStringField(TEXT("dressing_id"), E.DressingId);
		EO->SetStringField(TEXT("name"), E.Name);
		EO->SetStringField(TEXT("code"), E.Code);
		EO->SetStringField(TEXT("status"), E.Status);
		EO->SetArrayField(TEXT("size_cm"), VecJson(E.SizeCm));
		FBox PartsBox(ForceInit);
		for (const FTheatreDressingPart& P : E.Parts)
		{
			PartsBox += TheatreDressing::PartWorldBounds(P);
		}
		EO->SetObjectField(TEXT("parts_world_bounds"), BoxJson(PartsBox));
		EO->SetNumberField(TEXT("parts"), E.Parts.Num());
		if (const FGhostEntry* G = Ghosts.Find(E.EntryId))
		{
			FBox GhostBox(ForceInit);
			int32 Alive = 0;
			for (const TWeakObjectPtr<UPrimitiveComponent>& C : G->Components)
			{
				if (const UPrimitiveComponent* P = C.Get())
				{
					GhostBox += P->Bounds.GetBox();
					++Alive;
				}
			}
			EO->SetObjectField(TEXT("ghost_world_bounds"), BoxJson(GhostBox));
			EO->SetNumberField(TEXT("ghost_components"), Alive);
			EO->SetNumberField(TEXT("ghost_stencil"), TheatreGhostLook::GetGroupStencil(E.EntryId));
		}
		Entries.Add(MakeShared<FJsonValueObject>(EO));
	}
	O->SetArrayField(TEXT("entries"), Entries);

	TSharedRef<FJsonObject> Kits = MakeShared<FJsonObject>();
	for (const TPair<FString, TSharedPtr<FKitMesh>>& Pair : KitMeshes)
	{
		TSharedRef<FJsonObject> KO = MakeShared<FJsonObject>();
		KO->SetStringField(TEXT("source"), Pair.Value->Source);
		KO->SetStringField(TEXT("note"), Pair.Value->Note);
		KO->SetNumberField(TEXT("triangles"), Pair.Value->bDynamic ? Pair.Value->Mesh.TriangleCount() : 0);
		KO->SetObjectField(TEXT("local_bounds"), BoxJson(Pair.Value->LocalBounds));
		Kits->SetObjectField(Pair.Key, KO);
	}
	O->SetObjectField(TEXT("kit_meshes"), Kits);
	return WriteJson(O);
}

#undef LOCTEXT_NAMESPACE
