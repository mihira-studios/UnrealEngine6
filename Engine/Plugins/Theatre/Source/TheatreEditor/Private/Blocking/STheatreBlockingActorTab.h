// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SMenuAnchor;
class SScrollBox;
class FJsonObject;

/**
 * The Blocking tray's actor tab for one cast character: the MANUAL Route editor (doc 66 9A.3, build plan C5 / D2; the lead's
 * ruling 2026-10-12: manual edits apply immediately, Ctrl+Z / Ctrl+Y).
 *
 *   marks row   - one horizontally scrolling row of fixed-width MARK CARDS (name, kind, predicted arrive time, Delete top-right,
 *                 + Beat under the name, that mark's beats as compact cards stacked inside the card);
 *   leg pills   - between marks: gait (auto / walk / run) and travel time (natural / authored seconds), edited inline;
 *   beat cards  - inside their mark card: drag to reorder, edit length / key value, delete; provider, variant, elastic and
 *                 until-shot-end live in a collapsed "Advanced" section; each shows its start and length inside the mark's stay
 *                 and its preview status when the solve preview reports them;
 *   no take yet - a "Create Route take" button.
 *
 * It reads UTheatreRouteEditService (a projection) and writes ONLY through its SubmitEdit; it never touches USD or Python. A
 * refusal's message is shown inline, verbatim, until the next edit. Structure is rebuilt on the service's OnViewChanged
 * (deferred to its tick, never from inside a widget callback); preview-derived text (arrive times, beat offsets) is bound
 * through lambdas, so a preview arriving mid-typing never tears a text box down.
 */
class STheatreBlockingActorTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingActorTab) {}
		/** The cast character's slot prim, e.g. /world/sc_02/chr/paler_1. */
		SLATE_ARGUMENT(FString, PrimPath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreBlockingActorTab() override;

private:
	struct FMenuItem
	{
		FText Label;
		FText Tooltip;
		bool bEnabled = true;
		bool bChecked = false;
		TFunction<void()> Action;
	};

	void Rebuild();
	/** Next-tick rebuild for local UI state changes made inside a widget callback (never destroy a widget under its own click). */
	void RequestRebuild();

	TSharedRef<SWidget> MakeToolbar(const FTheatreRouteTakeView& V, const TArray<FTheatreRouteTakeChoice>& Choices);
	TSharedRef<SWidget> MakeMessages();
	TSharedRef<SWidget> MakeNoTake(const TArray<FTheatreRouteTakeChoice>& Choices);
	TSharedRef<SWidget> MakeMarksRow(const FTheatreRouteTakeView& V);
	TSharedRef<SWidget> MakeMarkCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected);
	TSharedRef<SWidget> MakeLegPill(const FTheatreRouteMarkView& Mark);
	TSharedRef<SWidget> MakeBeatStack(const FTheatreRouteMarkView& Mark);
	TSharedRef<SWidget> MakeBeatRow(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeBeatKeyValue(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeBeatAdvanced(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeDraftForm(const FTheatreRouteMarkView& Mark);

	// ---- small widget factories ----
	TSharedRef<SWidget> MakePill(const FText& Label, const FText& Tooltip, TFunction<void()> OnClicked, bool bEnabled = true, bool bOn = false, bool bLarge = false, bool bDestructive = false);
	TSharedRef<SWidget> MakeMenuPill(const FText& Label, const FText& Tooltip, TArray<FMenuItem> Items, bool bEnabled = true, bool bLarge = false, bool bPrimary = false);
	TSharedRef<SWidget> MakeTextField(const FString& Value, const FText& Hint, float Width, TFunction<void(const FString&)> OnCommit, TAttribute<FText> HintOverride = TAttribute<FText>());
	TSharedRef<SWidget> MakeLabeled(const FText& Label, TSharedRef<SWidget> Field);

	// ---- edits (each is ONE service SubmitEdit = one atomic = one undo step) ----
	void Submit(const TCHAR* Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label) const;
	void AddMarkAfterLast();
	void DeleteMark(const FString& MarkName);
	void SetGait(const FString& MarkName, const FString& Gait);
	void SetTravel(const FString& MarkName, const FString& Text);
	void SetEndBehavior(const FString& MarkName, const FString& Behavior);
	void AddBeat(const FString& MarkName, const FString& Kind);
	void DeleteBeat(const FString& MarkName, const FString& BeatName);
	void ReorderBeat(const FString& MarkName, const FString& DraggedBeat, const FString& TargetBeat, bool bAfter);
	void CommitBeatDuration(const FString& MarkName, const FString& BeatName, const FString& Text);
	void ToggleBeatFlag(const FString& MarkName, const FString& BeatName, const TCHAR* Field, bool bNewValue);
	void CommitBeatText(const FString& MarkName, const FString& BeatName, const TCHAR* Field, const FString& Text);
	void CommitTurn(const FString& MarkName, const FTheatreRouteBeatView& Beat, int32 Mode, const FString& Text);
	void CommitDraft(const FString& MarkName);

	static const FTheatreRouteBeatView* FindBeat(const FString& MarkName, const FString& BeatName);
	static FText Secs(double Value);

	FString PrimPath;
	TSharedPtr<SBox> Host;
	TSharedPtr<SScrollBox> MarksScroll;
	FDelegateHandle ViewChangedHandle;
	bool bObserving = false;
	bool bRebuildQueued = false;
	float SavedMarksOffset = 0.f;

	/** sitOn / lookAt need fields a bare "add" cannot supply: a draft form collects them, then ONE add_route_beat. */
	FString DraftMark;
	FString DraftKind;
	FString DraftTarget;
	FString DraftPlaceRef;
	FString DraftSlot;

	/** Turn beats: 0 = degrees, 1 = face direction, 2 = target. Local until a value is committed ("MARK/BEAT" -> mode). */
	TMap<FString, int32> TurnModeUI;

	/** Beat cards whose "Advanced" section is expanded ("MARK/BEAT"). Local UI state; survives rebuilds. */
	TSet<FString> AdvancedOpen;

	/** Each mark card's vertical beat scroll, and its offset across a rebuild (keyed by mark name). */
	TMap<FString, TWeakPtr<SScrollBox>> BeatScrolls;
	TMap<FString, float> SavedBeatOffsets;

	FSlateBrush PillBrush;
	FSlateBrush PillOnBrush;
	FSlateBrush CardBrush;
	FSlateBrush CardSelectedBrush;
	FSlateBrush RowBrush;
	FButtonStyle FlatStyle;
};
