// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/TheatreGenerateHost.h"

#include "Generate/STheatreGeneratePreviewViewport.h"
#include "Generate/STheatreGenerateTab.h"
#include "Generate/TheatreGenerateBuildService.h"

#include "TheatreAssetDefinition.h"
#include "TheatreAssetGenerate.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformMisc.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenerateHost, Log, All);

#define LOCTEXT_NAMESPACE "TheatreGenerateHost"

namespace TheatreGenerateHostImpl
{
	const FName HostTabId(TEXT("TheatreGenerateHost"));
	/** The document placeholder inside the host's own tab manager: every asset tab is inserted next to it. */
	const FName DocTabId(TEXT("TheatreGenerateAsset"));

	/** "Busy" (doc 140 s3: "not focused if the user is busy"): any input in the last IdleSeconds, a held mouse button,
	 *  a modal, or the keyboard in a text field. A finished build's tab waits until none of these hold. */
	constexpr double IdleSeconds = 2.0;
	constexpr float PendingPollSeconds = 0.5f;
	/** An owner not ticked for this long is not on screen any more. */
	constexpr double OwnerStaleSeconds = 0.25;

	/** All host state. One instance between Startup and Shutdown. */
	struct FState
	{
		TWeakPtr<SDockTab> HostTab;
		TSharedPtr<FTabManager> InnerManager;
		TSharedPtr<STheatreGeneratePreviewViewport> Viewport;
		TWeakPtr<STheatreGenerateTab> ViewportOwner;
		TWeakPtr<SBox> ViewportOwnerSlot;
		/** Slate time the owner last ticked (= was in the foreground). A stale owner gives the viewport up. */
		double OwnerLastSeen = 0.0;
		/** The asset tab the user last activated: with two stacks side by side, it alone may take the viewport from a
		 *  still-visible owner (otherwise two foreground tabs would pass it back and forth every tick). */
		TWeakPtr<STheatreGenerateTab> Activated;

		struct FDoc
		{
			TWeakPtr<SDockTab> Tab;
			TWeakPtr<STheatreGenerateTab> Widget;
		};
		TMap<FString, FDoc> Docs;

		TArray<FTheatreGenerateTarget> PendingBackground;
		FTSTicker::FDelegateHandle PendingTicker;
		FDelegateHandle PreExitHandle;
		bool bSpawnerRegistered = false;
	};

	TUniquePtr<FState>& State()
	{
		static TUniquePtr<FState> Instance;
		return Instance;
	}

	void ReleaseHostContent(FState& S)
	{
		// HostTab first: closing the asset tabs below fires their OnTabClosed, which must not close the host again.
		S.HostTab.Reset();
		if (S.Viewport.IsValid())
		{
			S.Viewport->ClearStage();	// unload the draft's stage before the preview world goes
		}
		if (const TSharedPtr<SBox> Slot = S.ViewportOwnerSlot.Pin())
		{
			Slot->SetContent(SNullWidget::NullWidget);
		}
		S.Viewport.Reset();
		S.ViewportOwner.Reset();
		S.ViewportOwnerSlot.Reset();
		S.Activated.Reset();
		S.Docs.Reset();
		if (S.InnerManager.IsValid())
		{
			const TSharedPtr<FTabManager> Manager = MoveTemp(S.InnerManager);
			S.InnerManager.Reset();
			Manager->CloseAllAreas();
		}
	}

	TSharedRef<SDockTab> SpawnHostTab(const FSpawnTabArgs& Args)
	{
		FState& S = *State();
		const TSharedRef<SDockTab> Major = SNew(SDockTab)
			.TabRole(ETabRole::MajorTab)
			.Label(LOCTEXT("HostLabel", "Generate It"));

		S.InnerManager = FGlobalTabmanager::Get()->NewTabManager(Major);
		// Fallback only: InsertNewDocumentTab invokes the placeholder if its closed slot was lost.
		S.InnerManager->RegisterTabSpawner(DocTabId, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			return SNew(SDockTab)
				.TabRole(ETabRole::DocumentTab)
				.Label(LOCTEXT("EmptyLabel", "Generate It"))
				[
					SNew(STextBlock).Text(LOCTEXT("EmptyBody", "Open an asset's Generate It from the asset library."))
				];
		}))
		.SetMenuType(ETabSpawnerMenuType::Hidden);

		const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("TheatreGenerateHost_Layout_v1")
			->AddArea(
				FTabManager::NewPrimaryArea()
				->SetOrientation(Orient_Vertical)
				->Split(FTabManager::NewStack()->AddTab(DocTabId, ETabState::ClosedTab)->SetHideTabWell(false)));

		// The one shared preview (one FAdvancedPreviewScene) for every asset tab in this host.
		S.Viewport = SNew(STheatreGeneratePreviewViewport);
		Major->SetContent(S.InnerManager->RestoreFrom(Layout, Args.GetOwnerWindow()).ToSharedRef());
		Major->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([](TSharedRef<SDockTab>)
		{
			if (FState* Live = State().Get())
			{
				ReleaseHostContent(*Live);
			}
		}));
		S.HostTab = Major;
		return Major;
	}

	/** The host tab, spawned if needed. bActivate false = do not bring an existing host forward. */
	bool EnsureHost(bool bActivate)
	{
		FState& S = *State();
		if (S.HostTab.IsValid() && S.InnerManager.IsValid())
		{
			if (bActivate)
			{
				FGlobalTabmanager::Get()->DrawAttention(S.HostTab.Pin().ToSharedRef());
			}
			return true;
		}
		FGlobalTabmanager::Get()->TryInvokeTab(FTabId(HostTabId));
		return S.HostTab.IsValid() && S.InnerManager.IsValid();
	}

	void OpenTab(const FTheatreGenerateTarget& Target, bool bActivate)
	{
		FState* SPtr = State().Get();
		if (!SPtr || !Target.IsValid())
		{
			return;
		}
		FState& S = *SPtr;
		const FString Key = Target.Key();
		if (!EnsureHost(bActivate))
		{
			UE_LOG(LogTheatreGenerateHost, Warning, TEXT("the Generate It host tab could not be opened for %s"), *Key);
			return;
		}
		if (const FState::FDoc* Existing = S.Docs.Find(Key))
		{
			if (const TSharedPtr<SDockTab> Tab = Existing->Tab.Pin())
			{
				if (bActivate)
				{
					S.InnerManager->DrawAttention(Tab.ToSharedRef());
				}
				return;
			}
			S.Docs.Remove(Key);
		}

		const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT")).TrimStartAndEnd();
		const TSharedRef<STheatreGenerateTab> Widget = SNew(STheatreGenerateTab).Target(Target).Proj(Proj);
		const TWeakPtr<STheatreGenerateTab> WeakWidget = Widget;
		const TSharedRef<SDockTab> Tab = SNew(SDockTab)
			.TabRole(ETabRole::DocumentTab)
			.Label_Lambda([WeakWidget, Target]()
			{
				const TSharedPtr<STheatreGenerateTab> Live = WeakWidget.Pin();
				return Live.IsValid() ? Live->GetLabel() : FText::FromString(Target.DisplayName());
			})
			.ToolTipText(FText::FromString(FString::Printf(TEXT("%s / %s / %s"), *Target.Type, *Target.Category, *Target.Code)))
			.OnTabClosed_Lambda([Key](TSharedRef<SDockTab>)
			{
				// The build (if any) goes on: it is the service's (doc 140 s2).
				FState* Live = State().Get();
				if (!Live)
				{
					return;
				}
				Live->Docs.Remove(Key);
				if (Live->Docs.Num() == 0 && Live->HostTab.IsValid())
				{
					// The last asset closed: close the host, so the next open starts from a fresh layout. Next tick, not
					// from inside the inner tab manager's own close of this tab.
					FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
					{
						FState* Now = State().Get();
						if (Now && Now->Docs.Num() == 0)
						{
							if (const TSharedPtr<SDockTab> Host = Now->HostTab.Pin())
							{
								Host->RequestCloseTab();
							}
						}
						return false;
					}));
				}
			})
			[
				Widget
			];
		Tab->SetOnTabActivated(SDockTab::FOnTabActivatedCallback::CreateLambda([WeakWidget](TSharedRef<SDockTab>, ETabActivationCause)
		{
			if (FState* Live = State().Get())
			{
				Live->Activated = WeakWidget;
			}
		}));
		S.Docs.Add(Key, FState::FDoc{ Tab, Widget });
		if (bActivate)
		{
			S.Activated = Widget;
		}
		S.InnerManager->InsertNewDocumentTab(DocTabId, FTabManager::ESearchPreference::PreferLiveTab, Tab);
	}

	bool TickPendingBackground(float)
	{
		FState* S = State().Get();
		if (!S)
		{
			return false;
		}
		if (S->PendingBackground.Num() == 0)
		{
			S->PendingTicker.Reset();
			return false;
		}
		if (IsEngineExitRequested() || TheatreGenerateHost::IsUserBusy())
		{
			return true;
		}
		TArray<FTheatreGenerateTarget> Ready = MoveTemp(S->PendingBackground);
		S->PendingBackground.Reset();
		for (const FTheatreGenerateTarget& Target : Ready)
		{
			OpenTab(Target, /*bActivate*/ false);
		}
		S->PendingTicker.Reset();
		return false;
	}
}

// =========================================================================================================

void TheatreGenerateHost::Startup()
{
	using namespace TheatreGenerateHostImpl;
	State() = MakeUnique<FState>();
	// The shared preview viewport is an SEditorViewport with its own FEditorModeTools: it must be destroyed while the
	// editor's mode system is alive. Module shutdown is too late (crash in FEditorModeTools::ExitAllModesPendingDeactivate
	// on quit, hem sc14 2026-12-01); the old floating window closed with the main window, so it never hit this.
	State()->PreExitHandle = FEditorDelegates::OnEditorPreExit.AddLambda([]()
	{
		if (FState* Live = State().Get())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Live->PendingTicker);
			Live->PendingTicker.Reset();
			Live->PendingBackground.Reset();
			const TSharedPtr<SDockTab> Host = Live->HostTab.Pin();
			ReleaseHostContent(*Live);
			if (Host.IsValid())
			{
				Host->RequestCloseTab();
			}
		}
	});
	if (!FGlobalTabmanager::Get()->HasTabSpawner(HostTabId))
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(HostTabId, FOnSpawnTab::CreateStatic(&SpawnHostTab))
			.SetDisplayName(LOCTEXT("HostTab", "Generate It"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		State()->bSpawnerRegistered = true;
	}

	FTheatreGenerateWindowHooks& Hooks = FTheatreGenerateWindowHooks::Get();
	Hooks.OpenWindow = [](const FTheatreAsset& Asset) { OpenAsset(Asset); };
	Hooks.IsBuilding = [](const FString& Key)
	{
		const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
		return Service && (Service->IsBuilding(Key) || Service->IsQueued(Key));
	};
}

void TheatreGenerateHost::Shutdown()
{
	using namespace TheatreGenerateHostImpl;
	FTheatreGenerateWindowHooks& Hooks = FTheatreGenerateWindowHooks::Get();
	Hooks.OpenWindow = nullptr;
	Hooks.IsBuilding = nullptr;
	if (FState* S = State().Get())
	{
		FEditorDelegates::OnEditorPreExit.Remove(S->PreExitHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(S->PendingTicker);
		const TSharedPtr<SDockTab> Host = S->HostTab.Pin();
		ReleaseHostContent(*S);
		if (Host.IsValid())
		{
			Host->RequestCloseTab();
		}
		if (S->bSpawnerRegistered && FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(HostTabId);
		}
	}
	State().Reset();
}

void TheatreGenerateHost::Open(const FTheatreGenerateTarget& Target)
{
	TheatreGenerateHostImpl::OpenTab(Target, /*bActivate*/ true);
}

void TheatreGenerateHost::OpenAsset(const FTheatreAsset& Asset)
{
	FTheatreGenerateTarget Target;
	Target.Type = Asset.Type;
	Target.Category = Asset.Category;
	Target.Code = Asset.DisplayName;
	Target.Name = Asset.Name;
	Open(Target);
}

void TheatreGenerateHost::OpenInBackground(const FTheatreGenerateTarget& Target)
{
	using namespace TheatreGenerateHostImpl;
	FState* S = State().Get();
	if (!S || !Target.IsValid() || IsEngineExitRequested())
	{
		return;
	}
	const FString Key = Target.Key();
	if (const FState::FDoc* Existing = S->Docs.Find(Key); Existing && Existing->Tab.IsValid())
	{
		return;	// already open: its own reload shows the new version; nothing is brought forward
	}
	if (!IsUserBusy() && S->PendingBackground.Num() == 0)
	{
		OpenTab(Target, /*bActivate*/ false);
		return;
	}
	if (!S->PendingBackground.ContainsByPredicate([&Key](const FTheatreGenerateTarget& T) { return T.Key() == Key; }))
	{
		S->PendingBackground.Add(Target);
	}
	if (!S->PendingTicker.IsValid())
	{
		S->PendingTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickPendingBackground), PendingPollSeconds);
	}
}

bool TheatreGenerateHost::IsUserBusy()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& App = FSlateApplication::Get();
	if (App.GetActiveModalWindow().IsValid() || App.GetPressedMouseButtons().Num() > 0)
	{
		return true;
	}
	if (const TSharedPtr<SWidget> Focused = App.GetKeyboardFocusedWidget())
	{
		if (Focused->GetTypeAsString().Contains(TEXT("EditableText")))
		{
			return true;
		}
	}
	return App.GetCurrentTime() - App.GetLastUserInteractionTime() < TheatreGenerateHostImpl::IdleSeconds;
}

TSharedPtr<STheatreGeneratePreviewViewport> TheatreGenerateHost::GetViewportFor(const STheatreGenerateTab* Tab)
{
	const TheatreGenerateHostImpl::FState* S = TheatreGenerateHostImpl::State().Get();
	if (!S || !Tab || S->ViewportOwner.Pin().Get() != Tab)
	{
		return nullptr;
	}
	return S->Viewport;
}

bool TheatreGenerateHost::ClaimViewport(const TSharedRef<STheatreGenerateTab>& Tab, const TSharedRef<SBox>& Slot)
{
	TheatreGenerateHostImpl::FState* S = TheatreGenerateHostImpl::State().Get();
	if (!S || !S->Viewport.IsValid())
	{
		return false;
	}
	const double Now = FSlateApplication::Get().GetCurrentTime();
	const TSharedPtr<STheatreGenerateTab> Owner = S->ViewportOwner.Pin();
	if (Owner == Tab && S->ViewportOwnerSlot.Pin() == Slot)
	{
		S->OwnerLastSeen = Now;
		return false;
	}
	const bool bOwnerGone = !Owner.IsValid() || !S->ViewportOwnerSlot.IsValid() || Now - S->OwnerLastSeen > TheatreGenerateHostImpl::OwnerStaleSeconds;
	if (!bOwnerGone && S->Activated.Pin() != Tab)
	{
		return false;
	}
	// Move the one viewport widget: out of the previous foreground tab's slot, into this one. The widget (and its
	// preview scene and stage actor) survives the move; only its parent changes.
	if (const TSharedPtr<SBox> OldSlot = S->ViewportOwnerSlot.Pin(); OldSlot.IsValid() && OldSlot != Slot)
	{
		OldSlot->SetContent(SNullWidget::NullWidget);
	}
	Slot->SetContent(S->Viewport.ToSharedRef());
	S->ViewportOwner = Tab;
	S->ViewportOwnerSlot = Slot;
	S->OwnerLastSeen = Now;
	return true;
}

#undef LOCTEXT_NAMESPACE
