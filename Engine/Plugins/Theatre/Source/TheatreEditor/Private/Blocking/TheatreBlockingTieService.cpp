// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingTieService.h"

#include "TheatreBlockingPairText.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreMarkStyle.h"
#include "Blocking/TheatreRouteGroup.h"
#include "Blocking/TheatreRouteTakeReader.h"
#include "ITheatreViewportService.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "Components/LineBatchComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBlockingTies, Log, All);

namespace
{
	TAutoConsoleVariable<int32> CVarTiesShow(
		TEXT("Theatre.Blocking.Ties.Show"),
		1,
		TEXT("choreoGRAPH: draw the tie lines between tied characters' marks in the viewport (1, default) or not (0)."));

	TAutoConsoleVariable<int32> CVarTiesShowFaint(
		TEXT("Theatre.Blocking.Ties.ShowFaint"),
		1,
		TEXT("choreoGRAPH: also draw, faintly, the ties of characters that are neither focused nor selected Together (1, default) or hide them (0)."));

	// MY calls (two-way): line weights / alphas / label size. Bright = the focused character's ties and the Together selection's.
	constexpr float TieBrightThickness = 4.f;
	constexpr float TieFaintThickness = 1.5f;
	constexpr float TieFaintAlpha = 0.3f;
	constexpr double TieLiftCm = 12.0;
	constexpr double TieLabelLiftCm = 30.0;
	constexpr float TieLabelWorldSize = 16.f;

	UTheatreShots* TiesCurrentShot()
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return Timeline ? Timeline->GetCurrentShot() : nullptr;
	}

	FString TiesInputHash(const UTheatreShots* Shot, const FString& TakePath)
	{
		const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, TakePath) : nullptr;
		return Take ? Take->GetInputHash() : FString();
	}

	/** A take path from a take id (an edit's view carries the id only); empty when no projected take has it. */
	FString TiesTakePathFromId(const UTheatreShots* Shot, const FString& TakeId)
	{
		if (!Shot || TakeId.IsEmpty())
		{
			return FString();
		}
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			if (Pair.Value && Pair.Value->GetTakeId() == TakeId)
			{
				return Pair.Value->GetTakePath();
			}
		}
		return FString();
	}

	TArray<FString> TiesCastCharacters()
	{
		TArray<FString> Out;
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			for (const FString& Prim : Mode->GetCast())
			{
				if (TheatreBlockingTies::IsCharacterPrim(Prim))
				{
					Out.Add(Prim);
				}
			}
		}
		return Out;
	}

	FAutoConsoleCommand GTheatreBlockingTiesDumpCmd(
		TEXT("Theatre.Blocking.Ties.Dump"),
		TEXT("choreoGRAPH (must be open): log every tie - each set of tied characters with its colour, its Ties-list row, each character's lane label, the untied characters and pending reads."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
			const FTheatreBlockingTieService* Ties = Mode && FTheatreBlockingMode::IsActive() ? Mode->GetTieService() : nullptr;
			if (!Ties)
			{
				UE_LOG(LogTheatreBlockingTies, Warning, TEXT("ties: enter choreoGRAPH first (Theatre.Blocking.Enter)."));
				return;
			}
			Ties->Dump();
		}));

	FAutoConsoleCommand GTheatreBlockingTiesRereadCmd(
		TEXT("Theatre.Blocking.Ties.Reread"),
		TEXT("choreoGRAPH (must be open): forget the cached take reads behind the ties and read them again."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
			if (FTheatreBlockingTieService* Ties = Mode && FTheatreBlockingMode::IsActive() ? Mode->GetTieService() : nullptr)
			{
				Ties->ForceReread();
				UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: re-reading"));
			}
		}));
}

FTheatreBlockingTieService::FTheatreBlockingTieService()
{
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTheatreBlockingTieService::Tick), 0.05f);
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		// The cast changes the graph (refresh); focus / Together change only the brightness (redraw). Both are cheap: a refresh re-reads
		// nothing whose input hash held.
		ModeStateHandle = Mode->OnStateChanged.AddLambda([this]()
		{
			RequestRefresh();
			RequestRedraw();
		});
	}
	if (UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get())
	{
		// A member read landing can be borrowed instead of read again.
		GroupChangedHandle = Group->OnChanged.AddLambda([this]() { RequestRefresh(); });
	}
}

FTheatreBlockingTieService::~FTheatreBlockingTieService()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		Mode->OnStateChanged.Remove(ModeStateHandle);
	}
	if (UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get())
	{
		Group->OnChanged.Remove(GroupChangedHandle);
	}
	BindShot(nullptr);
	ApplyLocks(TMap<FString, FString>()); // leaving choreoGRAPH releases every lock
	if (AActor* H = Holder.Get())
	{
		H->Destroy();
	}
	OnChanged.Clear();
}

void FTheatreBlockingTieService::ApplyLocks(const TMap<FString, FString>& NewLocks)
{
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit)
	{
		HeldLocks.Reset();
		return;
	}
	auto Split = [](const FString& Key, FString& Take, FString& Mark) { return Key.Split(TEXT("|"), &Take, &Mark, ESearchCase::CaseSensitive, ESearchDir::FromEnd); };
	for (const TPair<FString, FString>& Held : HeldLocks)
	{
		FString Take, Mark;
		if (!NewLocks.Contains(Held.Key) && Split(Held.Key, Take, Mark))
		{
			Edit->SetMarkLock(Take, Mark, FString());
		}
	}
	for (const TPair<FString, FString>& Want : NewLocks)
	{
		FString Take, Mark;
		if (Split(Want.Key, Take, Mark))
		{
			Edit->SetMarkLock(Take, Mark, Want.Value);
		}
	}
	HeldLocks = NewLocks;
}

void FTheatreBlockingTieService::RequestRefresh()
{
	bRefreshQueued = true;
}

void FTheatreBlockingTieService::RequestRedraw()
{
	bRedrawQueued = true;
}

void FTheatreBlockingTieService::ForceReread()
{
	Cache.Reset();
	ReadQueue.Reset();
	bRefreshQueued = true;
}

void FTheatreBlockingTieService::BindShot(UTheatreShots* Shot)
{
	if (UTheatreShots* Old = BoundShot.Get())
	{
		Old->OnRouteTakesChanged.Remove(ProjectionHandle);
	}
	ProjectionHandle.Reset();
	BoundShot = Shot;
	if (Shot)
	{
		ProjectionHandle = Shot->OnRouteTakesChanged.AddLambda([this]() { RequestRefresh(); });
	}
}

bool FTheatreBlockingTieService::Tick(float /*DeltaTime*/)
{
	UTheatreShots* Shot = TiesCurrentShot();
	if (Shot != BoundShot.Get())
	{
		BindShot(Shot);
		Cache.Reset();
		ReadQueue.Reset();
		bRefreshQueued = true;
	}

	if (bRefreshQueued)
	{
		bRefreshQueued = false;
		Rebuild();
	}

	// ONE read per tick, never while a write / bake holds the takes (the read would wait on the same queue anyway).
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (ReadQueue.Num() > 0 && !bReadInFlight && !(Edit && Edit->IsBusy()) && !TheatreGenAnim::Edit::IsLocked(nullptr))
	{
		const FString TakePath = ReadQueue[0];
		ReadQueue.RemoveAt(0);
		bReadInFlight = true;
		// The service is owned by the mode and destroyed at Exit: RunOutsideTransaction may defer, so hold a weak token.
		TWeakPtr<bool> Alive = AliveToken;
		TheatreGenAnim::Edit::RunOutsideTransaction([this, Alive, TakePath](bool /*bWasDeferred*/)
		{
			if (!Alive.IsValid())
			{
				return;
			}
			ReadOne(TakePath);
			bReadInFlight = false;
			bRefreshQueued = true;
		});
	}

	// Automatic Re-place after a tie / a side change: once the edit that asked for it landed (nothing in flight, a short settle).
	if (PendingReplaces.Num() > 0 && !bReplaceInFlight && !bReadInFlight && !(Edit && Edit->IsBusy()) && !TheatreGenAnim::Edit::IsLocked(nullptr)
		&& FPlatformTime::Seconds() >= PendingReplaceDue)
	{
		TMap<FString, FString> Batch = MoveTemp(PendingReplaces);
		PendingReplaces.Reset();
		bReplaceInFlight = true;
		TWeakPtr<bool> Alive = AliveToken;
		TheatreGenAnim::Edit::RunOutsideTransaction([this, Alive, Batch](bool /*bWasDeferred*/)
		{
			if (!Alive.IsValid())
			{
				return;
			}
			bReplaceInFlight = false;
			TArray<FString> Takes;
			TArray<FString> Whys;
			for (const TPair<FString, FString>& P : Batch)
			{
				Takes.Add(P.Key);
				Whys.AddUnique(P.Value);
			}
			TArray<FString> Log;
			const int32 Fixed = FixContactsNow(Takes, /*bOnlyIfStale*/ true, FString::Printf(TEXT("for the takedown (%s)"), *FString::Join(Whys, TEXT(", "))), Log);
			for (const FString& Line : Log)
			{
				UE_LOG(LogTheatreBlockingTies, Display, TEXT("takedown: automatic re-place: %s"), *Line);
			}
			if (Fixed == 0)
			{
				UE_LOG(LogTheatreBlockingTies, Display, TEXT("takedown: automatic re-place: nothing written"));
			}
		});
	}

	// DrawLines compares its inputs (the Show / ShowFaint CVars, focus, Together) with the last draw and returns at once when they held,
	// so asking every tick costs a string compare - the lines are rebuilt only on a change, never per frame.
	bRedrawQueued = false;
	DrawLines();
	if (bChanged)
	{
		bChanged = false;
		OnChanged.Broadcast();
	}
	return true;
}

void FTheatreBlockingTieService::ReadOne(const FString& TakePath)
{
	const UTheatreShots* Shot = BoundShot.Get();
	FCachedView Entry;
	const double T0 = FPlatformTime::Seconds();
	FString Error;
	if (!TheatreRouteTakeReader::ReadTakeView(TakePath, Entry.View, Error))
	{
		Entry.View = FTheatreRouteTakeView();
		Entry.Error = Error.IsEmpty() ? FString(TEXT("could not be read")) : Error;
	}
	// The hash the read answers to: taken after it (nothing writes in between on the game thread).
	Entry.InputHash = TiesInputHash(Shot, TakePath);
	UE_LOG(LogTheatreBlockingTies, Log, TEXT("ties: read %s (%.0f ms)%s%s"), *TakePath, (FPlatformTime::Seconds() - T0) * 1000.0,
		Entry.Error.IsEmpty() ? TEXT("") : TEXT(": "), *Entry.Error);
	Cache.Add(TakePath, MoveTemp(Entry));
}

void FTheatreBlockingTieService::Rebuild()
{
	using namespace TheatreBlockingTies;
	const UTheatreShots* Shot = BoundShot.Get();
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	const UTheatreRouteGroupService* GroupService = UTheatreRouteGroupService::Get();
	const TArray<FString> Lanes = TiesCastCharacters();

	// One chosen take per cast character (the tray's, as Play / Record).
	TMap<FString, FString> ChosenOf;
	for (const FString& Prim : Lanes)
	{
		const FString Take = (Shot && Edit) ? Edit->GetChosenTakeForPrim(Shot, Prim) : FString();
		if (!Take.IsEmpty())
		{
			ChosenOf.Add(Prim, Take);
		}
	}

	// Takes worth reading: a chosen take with a dependency edge (it waits for someone), and the chosen take of every cast character it
	// waits for. Look-at targets are edges too: those reads simply find no tie.
	TArray<FString> Needed;
	for (const TPair<FString, FString>& Pair : ChosenOf)
	{
		const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, Pair.Value) : nullptr;
		if (!Take || Take->GetDependsOnPrims().Num() == 0)
		{
			continue;
		}
		Needed.AddUnique(Pair.Value);
		for (const FString& Dep : Take->GetDependsOnPrims())
		{
			if (const FString* LeaderTake = ChosenOf.Find(Dep))
			{
				Needed.AddUnique(*LeaderTake);
			}
		}
	}

	// A cached view is good while its take's input hash holds; the group service's fresh read is borrowed; otherwise read it.
	auto EnsureFresh = [this, Shot, GroupService](const FString& TakePath) -> const FCachedView*
	{
		const FString Hash = TiesInputHash(Shot, TakePath);
		if (const FCachedView* Hit = Cache.Find(TakePath); Hit && Hit->InputHash == Hash && (Hit->View.bValid || !Hit->Error.IsEmpty()))
		{
			return Hit;
		}
		if (GroupService)
		{
			for (const FTheatreRouteGroupMember& M : GroupService->GetMembers())
			{
				if (M.TakePath == TakePath && M.View.bValid && !Hash.IsEmpty() && M.ReadInputHash == Hash)
				{
					FCachedView Borrowed;
					Borrowed.View = M.View;
					Borrowed.InputHash = Hash;
					return &Cache.Add(TakePath, MoveTemp(Borrowed));
				}
			}
		}
		ReadQueue.AddUnique(TakePath);
		const FCachedView* Stale = Cache.Find(TakePath);
		return Stale; // the last read (stale) keeps the lines up until the re-read lands
	};

	TArray<FTieLink> Links;
	TArray<FString> LeaderTakesSeen;
	TMap<FString, FString> NewLocks; // "<take>|<mark>" -> reason
	for (const TPair<FString, FString>& Pair : ChosenOf)
	{
		if (!Needed.Contains(Pair.Value))
		{
			continue;
		}
		const FCachedView* Follower = EnsureFresh(Pair.Value);
		if (!Follower || !Follower->View.bValid)
		{
			continue;
		}
		for (const FTheatreRouteMarkView& Mark : Follower->View.Marks)
		{
			auto MakeLink = [&](ETieKind Kind, FString LeaderTake, const FString& LeaderTakeId, const FString& LeaderMark, const FString& Label)
			{
				if (LeaderTake.IsEmpty())
				{
					LeaderTake = TiesTakePathFromId(Shot, LeaderTakeId);
				}
				const UTheatreRouteTake* LeaderProjected = (Shot && !LeaderTake.IsEmpty()) ? TheatreRoute::FindTakeByPath(Shot, LeaderTake) : nullptr;
				if (!LeaderProjected)
				{
					return; // a broken link (SYNC_BROKEN / PAIR_BROKEN): the card says so; there is no one to tie to
				}
				FTieLink Link;
				Link.Kind = Kind;
				Link.FollowerPrim = Pair.Key;
				Link.FollowerTake = Pair.Value;
				Link.FollowerMark = Mark.Name;
				Link.LeaderPrim = LeaderProjected->GetRoutePrimPath();
				Link.LeaderTake = LeaderTake;
				Link.LeaderMark = LeaderMark;
				Link.TakedownLabel = Label;
				const FString* LeaderChosen = ChosenOf.Find(Link.LeaderPrim);
				Link.bLeaderTakeIsChosen = !LeaderChosen || *LeaderChosen == LeaderTake;
				if (Mark.bHasLocation)
				{
					Link.FollowerLocation = Mark.Location;
				}
				LeaderTakesSeen.AddUnique(LeaderTake);
				Links.Add(MoveTemp(Link));
			};

			if (Mark.Sync.bSet)
			{
				MakeLink(ETieKind::ArriveWith, Mark.Sync.LeaderTakePath, Mark.Sync.LeaderTakeId, Mark.Sync.LeaderMark, FString());
			}
			for (const FTheatreRouteBeatView& Beat : Mark.Beats)
			{
				if (Beat.Kind != TEXT("paired"))
				{
					continue;
				}
				const TheatreBlockingPair::FAuthored Pair2 = TheatreBlockingPair::AuthoredOf(Beat);
				if (Pair2.IsTied())
				{
					const int32 Before = Links.Num();
					MakeLink(ETieKind::Takedown, Pair2.Leader.TakePath, Pair2.LeaderTakeId, Pair2.LeaderMark, Pair2.bHasClip ? Pair2.ClipLabel : FString());
					// The contact mark (the take's last mark, not START - the one place_route_pair_attacker owns) is DERIVED from the victim's
					// takedown: its handle is locked (doc 95 "As built (tray layout + takedown setup)", MY call: refuse + say why, never
					// re-place on release - a release that silently moves the mark elsewhere reads as a bug).
					const bool bContact = Follower->View.Marks.Num() > 1 && Follower->View.Marks.Last().Name == Mark.Name;
					if (bContact && Links.Num() > Before)
					{
						const FTieLink& L = Links.Last();
						NewLocks.Add(Pair.Value + TEXT("|") + Mark.Name, FString::Printf(
							TEXT("%s's takedown decides where %s stands - change the side (Attack from) or move %s."),
							*NameOf(L.LeaderPrim), *NameOf(L.FollowerPrim), *NameOf(L.LeaderPrim)));
					}
				}
			}
		}
	}

	// The leaders' marks, for the lines (a leader take the tray does not show is read too, so its line still draws).
	for (FTieLink& Link : Links)
	{
		if (const FCachedView* Leader = EnsureFresh(Link.LeaderTake); Leader && Leader->View.bValid)
		{
			if (const FTheatreRouteMarkView* M = Leader->View.FindMark(Link.LeaderMark); M && M->bHasLocation)
			{
				Link.LeaderLocation = M->Location;
			}
		}
	}

	ReadProblems.Reset();
	for (const FString& Take : Needed)
	{
		if (const FCachedView* C = Cache.Find(Take); C && !C->Error.IsEmpty())
		{
			ReadProblems.Add(FString::Printf(TEXT("%s: %s"), *NameOf(C->View.PrimPath.IsEmpty() ? Take : C->View.PrimPath), *C->Error));
		}
	}

	ApplyLocks(NewLocks);

	FTieGraph Next = ComputeGraph(Lanes, Links);
	AssignColours(Next, ColourOf);

	// Only a real change rebuilds the Cast view and redraws (this runs on every cast / projection / group change).
	FString Sig = FString::Printf(TEXT("%d|%s|"), IsReading() ? 1 : 0, *FString::Join(ReadProblems, TEXT(";")));
	for (const FTieLink& L : Next.Links)
	{
		Sig += FString::Printf(TEXT("%d,%s,%s,%s,%s,%s,%d,%s,%s;"), static_cast<int32>(L.Kind), *L.FollowerPrim, *L.FollowerMark, *L.LeaderPrim, *L.LeaderMark,
			*L.TakedownLabel, L.bLeaderTakeIsChosen ? 1 : 0, L.FollowerLocation.IsSet() ? *L.FollowerLocation->ToString() : TEXT("-"),
			L.LeaderLocation.IsSet() ? *L.LeaderLocation->ToString() : TEXT("-"));
	}
	for (const FTieGroup& G : Next.Groups)
	{
		Sig += FString::Printf(TEXT("g%d:%s;"), G.Colour, *FString::Join(G.Members, TEXT(",")));
	}
	Sig += FString::Join(Next.Untied, TEXT(","));
	Graph = MoveTemp(Next);
	if (Sig != LastGraphSig)
	{
		LastGraphSig = Sig;
		bChanged = true;
		bRedrawQueued = true;
		LastDrawSig.Reset(); // the links moved: redraw even if the brightness inputs did not
	}
}

AActor* FTheatreBlockingTieService::EnsureHolder()
{
	if (AActor* H = Holder.Get())
	{
		return H;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.bHideFromSceneOutliner = true;
	AActor* H = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
	if (!H)
	{
		return nullptr;
	}
	// The group service's holder recipe; NOT FlushPersistentDebugLines (world-wide, BA3b's rule).
	ULineBatchComponent* Batch = NewObject<ULineBatchComponent>(H);
	Batch->bCalculateAccurateBounds = false;
	H->SetRootComponent(Batch);
	Batch->RegisterComponent();
#if WITH_EDITOR
	H->SetActorLabel(TEXT("choreoGRAPH tie lines"));
#endif
	Holder = H;
	Lines = Batch;
	return H;
}

void FTheatreBlockingTieService::ClearLines()
{
	if (ULineBatchComponent* Batch = Lines.Get())
	{
		Batch->Flush();
	}
	if (AActor* H = Holder.Get())
	{
		TArray<UTextRenderComponent*> Labels;
		H->GetComponents<UTextRenderComponent>(Labels);
		for (UTextRenderComponent* Label : Labels)
		{
			Label->DestroyComponent();
		}
	}
}

void FTheatreBlockingTieService::DrawLines()
{
	using namespace TheatreBlockingTies;
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const bool bShow = CVarTiesShow.GetValueOnGameThread() != 0;
	const bool bShowFaint = CVarTiesShowFaint.GetValueOnGameThread() != 0;

	// Which groups are bright: the focused character's, and every group a Together member sits in.
	TSet<int32> Bright;
	FString Sig = FString::Printf(TEXT("%d%d|"), bShow ? 1 : 0, bShowFaint ? 1 : 0);
	if (Mode)
	{
		const FTheatreBlockingShellState& State = Mode->GetState();
		if (const int32 G = Graph.GroupIndexOf(State.FocusedPrim); G != INDEX_NONE)
		{
			Bright.Add(G);
		}
		if (State.IsGroup())
		{
			for (const FString& M : State.SelectedGroup)
			{
				if (const int32 G = Graph.GroupIndexOf(M); G != INDEX_NONE)
				{
					Bright.Add(G);
				}
			}
		}
		Sig += State.FocusedPrim + TEXT("|") + FString::Join(State.SelectedGroup, TEXT(","));
	}
	if (Sig == LastDrawSig)
	{
		return;
	}
	LastDrawSig = Sig;

	ClearLines();
	if (!bShow || Graph.Links.Num() == 0)
	{
		return;
	}
	AActor* H = EnsureHolder();
	ULineBatchComponent* Batch = Lines.Get();
	if (!H || !Batch)
	{
		return;
	}

	FVector CameraLocation = FVector::ZeroVector;
	FRotator CameraRotation = FRotator::ZeroRotator;
	const bool bHaveCamera = GetTheatreViewportService() && GetTheatreViewportService()->GetViewTransform(CameraLocation, CameraRotation);
	const FVector Lift(0.0, 0.0, TieLiftCm);
	int32 Drawn = 0;

	for (int32 G = 0; G < Graph.Groups.Num(); ++G)
	{
		const bool bBright = Bright.Contains(G);
		if (!bBright && !bShowFaint)
		{
			continue;
		}
		const FLinearColor Base = PaletteColour(Graph.Groups[G].Colour);
		const FLinearColor Colour = bBright ? Base : Base.CopyWithNewOpacity(TieFaintAlpha);
		const float Thickness = bBright ? TieBrightThickness : TieFaintThickness;
		auto Emit = [Batch, Lift, Thickness](const FVector& A, const FVector& B, const FLinearColor& C, float /*IgnoredThickness*/)
		{
			Batch->DrawLine(A + Lift, B + Lift, C, SDPG_Foreground, Thickness, 0.f);
		};
		for (const int32 LI : Graph.Groups[G].Links)
		{
			const FTieLink& L = Graph.Links[LI];
			if (!L.LeaderLocation.IsSet() || !L.FollowerLocation.IsSet())
			{
				continue;
			}
			// Leader's mark -> follower's mark (arrive with, solid); victim's takedown mark -> attacker's contact mark (takedown, dashed).
			const FVector A = L.LeaderLocation.GetValue();
			const FVector B = L.FollowerLocation.GetValue();
			if (L.Kind == ETieKind::ArriveWith)
			{
				Emit(A, B, Colour, Thickness);
			}
			else
			{
				TheatreMarkStyle::EmitDashedPolyline({ A, B }, Colour, Emit);
			}
			++Drawn;

			// The short label, bright ties only (MY call: faint labels would be clutter in a crowd).
			if (bBright)
			{
				UTextRenderComponent* Label = NewObject<UTextRenderComponent>(H, NAME_None, RF_Transient);
				const FVector At = (A + B) * 0.5 + FVector(0.0, 0.0, TieLabelLiftCm);
				Label->SetText(FText::FromString(L.Kind == ETieKind::ArriveWith ? TEXT("with") : TEXT("takedown")));
				Label->SetTextRenderColor(Base.ToFColor(true));
				Label->SetWorldSize(TieLabelWorldSize);
				Label->SetHorizontalAlignment(EHTA_Center);
				Label->SetVerticalAlignment(EVRTA_TextCenter);
				Label->SetupAttachment(H->GetRootComponent());
				Label->RegisterComponent();
				// Faces the view as it is NOW (rebuilt on change, not per frame - the label may read edge-on after an orbit).
				const FRotator Facing = bHaveCamera ? FRotator(0.0, (CameraLocation - At).Rotation().Yaw, 0.0) : FRotator::ZeroRotator;
				Label->SetWorldLocationAndRotation(At, Facing);
			}
		}
	}
	UE_LOG(LogTheatreBlockingTies, Verbose, TEXT("ties: drew %d line(s), %d bright set(s)"), Drawn, Bright.Num());
}

void FTheatreBlockingTieService::Dump() const
{
	using namespace TheatreBlockingTies;
	UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: %d set(s) of tied characters, %d link(s), %d untied; reads cached %d, queued %d%s"),
		Graph.Groups.Num(), Graph.Links.Num(), Graph.Untied.Num(), Cache.Num(), ReadQueue.Num(), bReadInFlight ? TEXT(" (+1 running)") : TEXT(""));
	for (int32 G = 0; G < Graph.Groups.Num(); ++G)
	{
		const FTieGroup& Group = Graph.Groups[G];
		const FLinearColor C = PaletteColour(Group.Colour);
		UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: row %d: %s - root %s - colour %d #%s - %s"), G + 1, *GroupName(Graph, G), *NameOf(Group.RootLeader),
			Group.Colour, *C.ToFColor(true).ToHex(), *TiesRowText(Graph, G));
		for (const FString& M : Group.Members)
		{
			UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties:     %s: %s"), *NameOf(M), *LaneLabel(Graph, M));
		}
		for (const int32 LI : Group.Links)
		{
			const FTieLink& L = Graph.Links[LI];
			UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties:     link %s %s %s -> %s %s (%s)%s%s"), L.Kind == ETieKind::ArriveWith ? TEXT("with") : TEXT("takedown"),
				*NameOf(L.FollowerPrim), *L.FollowerMark, *NameOf(L.LeaderPrim), *L.LeaderMark, *L.LeaderTake,
				L.bLeaderTakeIsChosen ? TEXT("") : TEXT(" [other take]"), (L.LeaderLocation.IsSet() && L.FollowerLocation.IsSet()) ? TEXT("") : TEXT(" [no line: a mark has no location yet]"));
		}
	}
	const FString Untied = UntiedLine(Graph);
	if (!Untied.IsEmpty())
	{
		UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: %s"), *Untied);
	}
	for (const FString& P : ReadProblems)
	{
		UE_LOG(LogTheatreBlockingTies, Warning, TEXT("ties: unreadable %s"), *P);
	}
	if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		const FTheatreBlockingShellState& State = Mode->GetState();
		UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: focus %s; together [%s] leader %s"), *NameOf(State.FocusedPrim),
			*FString::JoinBy(State.SelectedGroup, TEXT(", "), [](const FString& P) { return NameOf(P); }), *NameOf(State.GroupLeader));
		for (const FTogetherLine& Line : TogetherNote(Graph, State.SelectedGroup, State.GroupLeader))
		{
			UE_LOG(LogTheatreBlockingTies, Display, TEXT("ties: together note%s: %s"), Line.bWarning ? TEXT(" (amber)") : TEXT(""), *Line.Text);
		}
	}
}

const FTheatreRouteTakeView* FTheatreBlockingTieService::FindCachedView(const FString& TakePath) const
{
	const FCachedView* Hit = Cache.Find(TakePath);
	return (Hit && Hit->View.bValid) ? &Hit->View : nullptr;
}

// =========================================================================================================
// Takedown contact marks + the attack side
// =========================================================================================================

namespace
{
	/** The take's tied attacker beat (the first), with its mark. False when it has none. */
	bool TiesFindAttackerBeat(const FTheatreRouteTakeView& View, const FTheatreRouteMarkView*& OutMark, const FTheatreRouteBeatView*& OutBeat)
	{
		for (const FTheatreRouteMarkView& M : View.Marks)
		{
			for (const FTheatreRouteBeatView& B : M.Beats)
			{
				if (B.Kind == TEXT("paired") && TheatreBlockingPair::AuthoredOf(B).IsAttacker())
				{
					OutMark = &M;
					OutBeat = &B;
					return true;
				}
			}
		}
		return false;
	}

	TSharedRef<FJsonObject> TiesPlaceKwargs(const FString& TakePath, const TheatreBlockingPair::FPlaceDecision& D)
	{
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		Kw->SetStringField(TEXT("take_path"), TakePath);
		Kw->SetStringField(TEXT("leader_take_path"), D.LeaderTakePath);
		Kw->SetStringField(TEXT("leader_mark"), D.LeaderMark);
		Kw->SetStringField(TEXT("leader_beat"), D.LeaderBeat);
		Kw->SetArrayField(TEXT("location"), TArray<TSharedPtr<FJsonValue>>{
			MakeShared<FJsonValueNumber>(D.Location.X), MakeShared<FJsonValueNumber>(D.Location.Y), MakeShared<FJsonValueNumber>(D.Location.Z) });
		return Kw;
	}

	/** A cast prim from a console word (a full prim path, or its last segment, case-insensitive). */
	FString TiesResolveCastWord(const FString& Word)
	{
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			for (const FString& Prim : Mode->GetCast())
			{
				if (Prim == Word || TheatreBlockingTies::NameOf(Prim).Equals(Word, ESearchCase::IgnoreCase))
				{
					return Prim;
				}
			}
		}
		return FString();
	}

	FAutoConsoleCommand GTheatreBlockingPairSideCmd(
		TEXT("Theatre.Blocking.Pair.Side"),
		TEXT("choreoGRAPH (must be open): what the attacker card's \"Attack from\" does: Theatre.Blocking.Pair.Side <attacker> <front|back|left|right> - rewrites the victim's takedown to that side (its default standing clip), then re-places the attacker."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (!FTheatreBlockingMode::IsActive() || Args.Num() != 2)
			{
				UE_LOG(LogTheatreBlockingTies, Warning, TEXT("takedown: usage Theatre.Blocking.Pair.Side <attacker> <front|back|left|right> (choreoGRAPH open)"));
				return;
			}
			const FString Prim = TiesResolveCastWord(Args[0]);
			FString What;
			const bool bOk = !Prim.IsEmpty() && FTheatreBlockingTieService::ChangeAttackSide(Prim, Args[1].ToLower(), What);
			UE_LOG(LogTheatreBlockingTies, Display, TEXT("takedown: side %s for %s: %s"), *Args[1], *Args[0],
				Prim.IsEmpty() ? TEXT("not in the cast - nothing changed") : *What);
			(void)bOk;
		}));

	FAutoConsoleCommand GTheatreBlockingPairAfterCmd(
		TEXT("Theatre.Blocking.Pair.After"),
		TEXT("choreoGRAPH (must be open): what the victim card's \"after:\" pill does: Theatre.Blocking.Pair.After <victim> <down|up> - the victim stays down after its takedown (the default) or gets up once the body comes to rest (one undo step)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FString Choice = Args.Num() == 2 ? Args[1].ToLower() : FString();
			if (!FTheatreBlockingMode::IsActive() || (Choice != TEXT("down") && Choice != TEXT("up")))
			{
				UE_LOG(LogTheatreBlockingTies, Warning, TEXT("takedown: usage Theatre.Blocking.Pair.After <victim> <down|up> (choreoGRAPH open)"));
				return;
			}
			const FString Prim = TiesResolveCastWord(Args[0]);
			FString What;
			const bool bOk = !Prim.IsEmpty() && FTheatreBlockingTieService::SetVictimAfter(Prim, Choice == TEXT("up"), What);
			UE_LOG(LogTheatreBlockingTies, Display, TEXT("takedown: after %s for %s: %s"), *Choice, *Args[0],
				Prim.IsEmpty() ? TEXT("not in the cast - nothing changed") : *What);
			(void)bOk;
		}));

	FAutoConsoleCommand GTheatreBlockingPairReplaceCmd(
		TEXT("Theatre.Blocking.Pair.Replace"),
		TEXT("choreoGRAPH (must be open): Re-place the attacker's takedown contact mark onto the spot the victim's takedown needs (one undo step): Theatre.Blocking.Pair.Replace <attacker>."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
			const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			if (!FTheatreBlockingMode::IsActive() || Args.Num() != 1 || !Shot || !Edit)
			{
				UE_LOG(LogTheatreBlockingTies, Warning, TEXT("takedown: usage Theatre.Blocking.Pair.Replace <attacker> (choreoGRAPH open)"));
				return;
			}
			const FString Prim = TiesResolveCastWord(Args[0]);
			const FString Take = Prim.IsEmpty() ? FString() : Edit->GetChosenTakeForPrim(Shot, Prim);
			if (Take.IsEmpty())
			{
				UE_LOG(LogTheatreBlockingTies, Warning, TEXT("takedown: %s is not in the cast or has no Route take - nothing changed"), *Args[0]);
				return;
			}
			TheatreGenAnim::Edit::RunOutsideTransaction([Take](bool /*bWasDeferred*/)
			{
				TArray<FString> Log;
				FTheatreBlockingTieService::FixContactsNow({ Take }, /*bOnlyIfStale*/ false, TEXT("for the takedown (console)"), Log);
				for (const FString& Line : Log)
				{
					UE_LOG(LogTheatreBlockingTies, Display, TEXT("takedown: re-place: %s"), *Line);
				}
			});
		}));
}

bool FTheatreBlockingTieService::PlanContactFix(const FString& AttackerTake, bool bOnlyIfStale, FContactFix& Out, FString& OutWhyNot)
{
	Out = FContactFix();
	OutWhyNot.Reset();
	FTheatreRouteTakeView View;
	FString Error;
	if (!UTheatreRouteGroupService::ReadAndPreviewTake(AttackerTake, View, Error))
	{
		OutWhyNot = FString::Printf(TEXT("could not be read: %s"), *Error);
		return false;
	}
	Out.AttackerTake = AttackerTake;
	Out.AttackerName = TheatreBlockingTies::NameOf(View.PrimPath.IsEmpty() ? AttackerTake : View.PrimPath);
	const FTheatreRouteMarkView* Mark = nullptr;
	const FTheatreRouteBeatView* Beat = nullptr;
	if (!TiesFindAttackerBeat(View, Mark, Beat))
	{
		OutWhyNot = TEXT("no attack beat");
		return false;
	}
	const TheatreBlockingPair::FAuthored A = TheatreBlockingPair::AuthoredOf(*Beat);
	const TheatreBlockingPair::FPreview P = TheatreBlockingPair::PreviewOf(*Beat);
	const bool bLastMark = Mark->Index == View.Marks.Num() - 1;
	const bool bLastBeat = Mark->Beats.Num() > 0 && Mark->Beats.Last().Name == Beat->Name;
	const TheatreBlockingPair::FPlaceDecision D = TheatreBlockingPair::DecidePlace(A, P, bLastMark && bLastBeat, Mark->Index == 0, !Mark->PlaceRef.IsEmpty(),
		/*bPreviewStale*/ false);
	if (!D.bEnabled)
	{
		OutWhyNot = D.Reason.IsEmpty() ? FString(TEXT("cannot be placed")) : D.Reason;
		if (P.bPresent && !P.Message.IsEmpty())
		{
			OutWhyNot += FString::Printf(TEXT(" (prediction: %s)"), *P.Message);
		}
		return false;
	}
	Out.MarkName = Mark->Name;
	if (D.bReplace)
	{
		const TOptional<double> Off = Mark->bHasLocation ? TheatreBlockingPair::ContactOffCm(P, Mark->Location) : TOptional<double>();
		Out.OffCm = Off.Get(-1.0);
		if (bOnlyIfStale && Off.IsSet() && Off.GetValue() <= TheatreBlockingPair::GContactStaleCm)
		{
			OutWhyNot = FString::Printf(TEXT("%s is on the spot (%.1f cm)"), *Mark->Name, Off.GetValue());
			return false;
		}
		FTheatreRouteEditStep Step;
		Step.Cmd = TEXT("animlib.place_route_pair_attacker");
		Step.Kwargs = TiesPlaceKwargs(AttackerTake, D);
		Step.Kwargs->SetStringField(TEXT("mark_name"), Mark->Name);
		Out.Steps.Add(MoveTemp(Step));
	}
	else
	{
		// The attack is not on its contact mark yet: the tray's Place (a new contact mark; this beat leaves its old mark in the same batch so
		// the take never holds two attacks on one takedown, PAIR_TWICE).
		Out.bPlace = true;
		FTheatreRouteEditStep Remove;
		Remove.Cmd = TEXT("animlib.remove_route_beat");
		Remove.Kwargs = MakeShared<FJsonObject>();
		Remove.Kwargs->SetStringField(TEXT("take_path"), AttackerTake);
		Remove.Kwargs->SetStringField(TEXT("mark_name"), Mark->Name);
		Remove.Kwargs->SetStringField(TEXT("beat_name"), Beat->Name);
		Out.Steps.Add(MoveTemp(Remove));
		FTheatreRouteEditStep Place;
		Place.Cmd = TEXT("animlib.place_route_pair_attacker");
		Place.Kwargs = TiesPlaceKwargs(AttackerTake, D);
		Out.Steps.Add(MoveTemp(Place));
	}
	return true;
}

int32 FTheatreBlockingTieService::FixContactsNow(const TArray<FString>& AttackerTakes, bool bOnlyIfStale, const FString& Label, TArray<FString>& OutLog)
{
	OutLog.Reset();
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit)
	{
		return 0;
	}
	TArray<FTheatreRouteEditStep> Steps;
	TArray<FString> Names;
	for (const FString& Take : AttackerTakes)
	{
		FContactFix Fix;
		FString WhyNot;
		if (PlanContactFix(Take, bOnlyIfStale, Fix, WhyNot))
		{
			Steps.Append(Fix.Steps);
			Names.Add(Fix.AttackerName);
			OutLog.Add(Fix.bPlace
				? FString::Printf(TEXT("%s: placed on a new contact mark"), *Fix.AttackerName)
				: FString::Printf(TEXT("%s: %s re-placed (%.1f cm off)"), *Fix.AttackerName, *Fix.MarkName, Fix.OffCm));
		}
		else
		{
			OutLog.Add(FString::Printf(TEXT("%s: not re-placed - %s"), *TheatreBlockingTies::NameOf(Take), *WhyNot));
		}
	}
	if (Steps.Num() == 0)
	{
		return 0;
	}
	// ONE edit over every attacker's route file: one capture, all-or-nothing, one Ctrl+Z (explicit take_path on every step).
	Edit->SubmitSteps(Steps, FText::FromString(FString::Printf(TEXT("Re-place %s %s"), *FString::Join(Names, TEXT(", ")), *Label)));
	return Names.Num();
}

void FTheatreBlockingTieService::RequestContactReplace(const FString& AttackerTake, const FString& Why)
{
	if (AttackerTake.IsEmpty())
	{
		return;
	}
	PendingReplaces.Add(AttackerTake, Why);
	PendingReplaceDue = FPlatformTime::Seconds() + 0.5; // the asking edit lands, then the projection refresh it triggers
	UE_LOG(LogTheatreBlockingTies, Log, TEXT("takedown: re-place of %s queued (%s)"), *AttackerTake, *Why);
}

bool FTheatreBlockingTieService::SetVictimAfter(const FString& VictimPrim, bool bGetsUp, FString& OutWhat)
{
	OutWhat.Reset();
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Shot || !Edit)
	{
		OutWhat = TEXT("no shot is open");
		return false;
	}
	const FString Name = TheatreBlockingTies::NameOf(VictimPrim);
	const FString VictimTake = Edit->GetChosenTakeForPrim(Shot, VictimPrim);
	if (VictimTake.IsEmpty())
	{
		OutWhat = FString::Printf(TEXT("%s has no Route take"), *Name);
		return false;
	}
	FTheatreRouteTakeView View;
	FString Error;
	if (!TheatreRouteTakeReader::ReadTakeView(VictimTake, View, Error))
	{
		OutWhat = FString::Printf(TEXT("%s's take could not be read: %s"), *Name, *Error);
		return false;
	}
	const FTheatreRouteMarkView* Mark = nullptr;
	const FTheatreRouteBeatView* Beat = nullptr;
	for (const FTheatreRouteMarkView& M : View.Marks)
	{
		for (const FTheatreRouteBeatView& B : M.Beats)
		{
			if (!Beat && B.Kind == TEXT("paired") && TheatreBlockingPair::AuthoredOf(B).IsVictim())
			{
				Mark = &M;
				Beat = &B;
			}
		}
	}
	if (!Beat)
	{
		OutWhat = FString::Printf(TEXT("%s is not taken down in its take (no takedown beat)"), *Name);
		return false;
	}
	const TheatreBlockingPair::FAuthored A = TheatreBlockingPair::AuthoredOf(*Beat);
	const TCHAR* Words = bGetsUp ? TEXT("gets up") : TEXT("stays down");
	if (A.GetsUp() == bGetsUp)
	{
		OutWhat = FString::Printf(TEXT("%s already %s after the takedown"), *Name, Words);
		return false;
	}
	FTheatreRouteEditStep Step;
	Step.Cmd = TEXT("animlib.set_route_beat");
	Step.Kwargs = MakeShared<FJsonObject>();
	Step.Kwargs->SetStringField(TEXT("take_path"), VictimTake);
	Step.Kwargs->SetStringField(TEXT("mark_name"), Mark->Name);
	Step.Kwargs->SetStringField(TEXT("beat_name"), Beat->Name);
	Step.Kwargs->SetStringField(TEXT("pair_after"), bGetsUp ? TEXT("getsUp") : TEXT("staysDown"));
	Edit->SubmitSteps({ Step }, FText::FromString(FString::Printf(TEXT("%s %s after the takedown"), *Name, Words)));
	OutWhat = FString::Printf(TEXT("%s now %s after the takedown (%s/%s)%s"), *Name, Words, *Mark->Name, *Beat->Name,
		bGetsUp && !A.ClipVictimEnds.IsEmpty() && A.ClipVictimEnds != TEXT("ragdoll")
			? *FString::Printf(TEXT(" - but this takedown ends '%s', not in a fall: the card reads PAIR_AFTER_NOT_RAGDOLL until it is changed"), *A.ClipVictimEnds)
			: TEXT(""));
	return true;
}

bool FTheatreBlockingTieService::ChangeAttackSide(const FString& AttackerPrim, const FString& Side, FString& OutWhat)
{
	OutWhat.Reset();
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Shot || !Edit)
	{
		OutWhat = TEXT("no shot is open");
		return false;
	}
	if (!TheatreBlockingPair::Sides().Contains(Side))
	{
		OutWhat = FString::Printf(TEXT("'%s' is not a side (front, back, left or right)"), *Side);
		return false;
	}
	const FString AttackerTake = Edit->GetChosenTakeForPrim(Shot, AttackerPrim);
	const FString Name = TheatreBlockingTies::NameOf(AttackerPrim);
	if (AttackerTake.IsEmpty())
	{
		OutWhat = FString::Printf(TEXT("%s has no Route take"), *Name);
		return false;
	}
	// The attacker's resolved pair (get_route_take: the tie, its victim's takedown) - read now, so the edit names the CURRENT victim beat.
	FTheatreRouteTakeView View;
	FString Error;
	if (!TheatreRouteTakeReader::ReadTakeView(AttackerTake, View, Error))
	{
		OutWhat = FString::Printf(TEXT("%s's take could not be read: %s"), *Name, *Error);
		return false;
	}
	const FTheatreRouteMarkView* Mark = nullptr;
	const FTheatreRouteBeatView* Beat = nullptr;
	if (!TiesFindAttackerBeat(View, Mark, Beat))
	{
		OutWhat = FString::Printf(TEXT("%s has no attack beat"), *Name);
		return false;
	}
	const TheatreBlockingPair::FAuthored A = TheatreBlockingPair::AuthoredOf(*Beat);
	FString VictimTake = A.Leader.TakePath;
	if (!A.IsTied() || VictimTake.IsEmpty())
	{
		OutWhat = FString::Printf(TEXT("%s's attack is not tied to a takedown yet"), *Name);
		return false;
	}
	if (A.Direction == Side)
	{
		OutWhat = FString::Printf(TEXT("%s already attacks from %s"), *Name, *TheatreBlockingPair::SideWord(Side));
		return false;
	}
	const TheatreBlockingPair::FCatalogue Catalogue = TheatreBlockingPair::LoadCatalogue();
	const TheatreBlockingPair::FCatalogueEntry* Entry = TheatreBlockingPair::DefaultEntryFor(Catalogue, Side);
	if (!Entry)
	{
		OutWhat = FString::Printf(TEXT("no standing takedown %s in the clip catalogue%s"), *TheatreBlockingPair::DirectionPhrase(Side),
			Catalogue.Problem.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Catalogue.Problem));
		return false;
	}
	const FString Victim = A.Leader.Character.IsEmpty() ? TheatreBlockingTies::NameOf(VictimTake) : A.Leader.Character;

	FTheatreRouteEditStep Step;
	Step.Cmd = TEXT("animlib.set_route_beat");
	Step.Kwargs = MakeShared<FJsonObject>();
	Step.Kwargs->SetStringField(TEXT("take_path"), VictimTake); // the VICTIM's beat holds the side (doc 95 2.2)
	Step.Kwargs->SetStringField(TEXT("mark_name"), A.LeaderMark);
	Step.Kwargs->SetStringField(TEXT("beat_name"), A.LeaderBeat);
	Step.Kwargs->SetStringField(TEXT("pair_direction"), Side);
	Step.Kwargs->SetStringField(TEXT("pair_entry"), TEXT("stand"));
	Step.Kwargs->SetStringField(TEXT("variant"), Entry->Id);
	// MY call (the brief asked for the side AND the re-place in one batch): the new side's spot is computed by the C++ solve preview from
	// the new clip's own offset and is not known until the victim's beat says the new side - so the side is ONE undo step, and the attacker
	// is re-placed by the automatic Re-place right after (its own, labelled undo step). Guessing the spot would write a mark the next
	// preview calls stale.
	Edit->SubmitSteps({ Step }, FText::FromString(FString::Printf(TEXT("%s attacks %s %s (%s)"), *Name, *Victim,
		*TheatreBlockingPair::DirectionPhrase(Side), *Entry->Label)));
	OutWhat = FString::Printf(TEXT("%s's takedown is now %s: %s; %s is re-placed when the prediction lands"), *Victim,
		*TheatreBlockingPair::DirectionPhrase(Side), *Entry->Label, *Name);
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		if (FTheatreBlockingTieService* Ties = Mode->GetTieService())
		{
			Ties->RequestContactReplace(AttackerTake, TEXT("side changed"));
		}
	}
	return true;
}
