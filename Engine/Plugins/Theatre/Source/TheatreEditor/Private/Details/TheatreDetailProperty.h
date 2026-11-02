// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

class UStruct;

/**
 * A selected prim, turned into something the rows below can read values off.
 *
 * Lives here rather than beside the context because every row's read and write functions take
 * one, and this header is the one they all already include.
 */
struct FResolvedSubject
{
	/**
	 * The outliner store's id for this prim. A plain uint64 rather than TheatreVm::FNodeId - the
	 * same type - so a row description does not drag in the outliner's headers.
	 */
	uint64 NodeId = 0;

	/**
	 * The prim path, and an identity in its own right: a stage reload renumbers ids, and the path
	 * is what finds the prim again afterwards.
	 */
	FString Path;

	/**
	 * What the subject *is*, for row lookup. Null when the prim exists but has no readable
	 * surface, e.g. a payload that is not loaded, so no component was generated for it.
	 */
	UStruct* Type = nullptr;

	/** Where the values live - the component the stage actor generated for this prim. */
	TWeakObjectPtr<UObject> ValueSource;

	/**
	 * The prim's own USD type name.
	 *
	 * Carried because the generated component class is not always specific enough to decide what
	 * to show: a DiskLight and a RectLight both arrive as URectLightComponent, and only the prim
	 * knows which one it was.
	 */
	FName PrimTypeName;

	/** Shown in the panel header. */
	FString DisplayName;
};

/** How a property is drawn. Determines the widget and how many channels it reads. */
enum class ETheatreDetailRow : uint8
{
	/** Three axis-coloured fields. */
	Vector3,

	/** Three axis-coloured fields labelled with the rotation axis names. */
	Rotator,

	/** One field. */
	Scalar,

	/** Two fields side by side, for one quantity that happens to have two components. */
	Vector2,

	/** A swatch that opens the colour picker. Channels are R, G, B, A. */
	Color,

	/** A named choice from a fixed list - reads and writes an index, not a channel. */
	Choice,

	/** A checkbox - reads and writes through GetChoiceIndex/SetChoiceIndex, 0 off and 1 on. */
	Toggle,

	/** A date, picked from a calendar - reads and writes through GetDate/SetDate. */
	Date
};

/**
 * The bounds a numeric row is edited within, mirroring UPROPERTY metadata.
 *
 * UIMin/UIMax bound the SLIDER only - UE lets you type outside them - whereas ClampMin/ClampMax
 * bound the value itself. Leaving a field unset means unbounded; that matters because the numeric
 * widgets default their slider range to 0..100, so a row that says nothing is silently capped.
 */
struct FTheatreDetailRange
{
	TOptional<float> ClampMin;
	TOptional<float> ClampMax;
	TOptional<float> UIMin;
	TOptional<float> UIMax;
	float SliderExponent = 1.f;
};

/**
 * One row in the details panel.
 *
 * Values are read and written a channel at a time, as floats, so that aggregation across a
 * multi-selection is one rule for every row type rather than one per value type: a channel whose
 * subjects disagree is the channel that renders blank.
 */
struct FTheatreDetailProperty
{
	FName Id;
	FText Label;

	/** Rows sharing a group are drawn under one heading, in registration order. */
	FName Group;

	ETheatreDetailRow Row = ETheatreDetailRow::Scalar;

	/** Drawn, but not editable. */
	bool bReadOnly = false;

	/**
	 * A slider drag on this row is seen live by the stage: AUsdStageActor normally holds back USD notices until the drag's
	 * transaction ends (only then do the generated components update). Rows that write USD directly and drive other
	 * things from it - the sky's time of day moving the sun - set this so each step is handled as it happens.
	 */
	bool bLiveWhileDragging = false;

	/** Names the undo entry for a committed edit. */
	FText TransactionName;

	/**
	 * Editing bounds. Rows built from a component property take these from the UPROPERTY itself and
	 * should leave them alone; set them only where the row deliberately wants different bounds from
	 * the property it writes. Unset is unbounded, which is right for transform.
	 */
	FTheatreDetailRange Range;

	/** Per-channel captions, for row kinds that draw more than one field. */
	TArray<FText> ChannelLabels;

	/** Choice rows only: what the list offers, and how to read/write the current pick. */
	TArray<FText> ChoiceOptions;
	TFunction<int32(const FResolvedSubject&)> GetChoiceIndex;
	TFunction<void(const FResolvedSubject&, int32)> SetChoiceIndex;

	/**
	 * Choice rows only, optional: what the closed field shows, when that is not one of the options - the Image row
	 * shows the current file name and offers "Choose image..." / "Clear image". Subjects that disagree show
	 * "Multiple Values", as everywhere.
	 */
	TFunction<FText(const FResolvedSubject&)> GetChoiceText;

	/** Date rows only: the subject's date (false when it has none), and setting it. */
	TFunction<bool(const FResolvedSubject&, FDateTime&)> GetDate;
	TFunction<void(const FResolvedSubject&, const FDateTime&)> SetDate;

	/**
	 * An option that can be REPORTED but not picked - "Custom", meaning the values match no entry in
	 * the list. Offering it would be offering to apply nothing. INDEX_NONE when every option is real.
	 */
	int32 ReadoutChoiceIndex = INDEX_NONE;

	/**
	 * Whether this row belongs behind the Advanced disclosure for a given subject.
	 *
	 * A predicate rather than a flag because the same registered row is plain on one kind and advanced
	 * on another: Reach is a headline control on a point light, but on a rect light it is one of the
	 * things a Shape sets for you, so it belongs out of the way.
	 */
	TFunction<bool(const FResolvedSubject&)> IsAdvanced;

	/**
	 * Whether this row belongs on a given subject, beyond what its registered type already says.
	 *
	 * Needed because the type is not always specific enough: a USD disk light and a rect light both
	 * become URectLightComponent, so "rect only" cannot be expressed by registration alone. Unset
	 * means the row always applies. A row is shown only if it applies to EVERY focused subject.
	 */
	TFunction<bool(const FResolvedSubject&)> Applies;

	/**
	 * Applies reads a value that can change while the selection stays put (the sky's Image row exists only in HDRI
	 * mode) - so the panel re-checks it a few times a second, and on undo, a shot change or a scrub it still follows.
	 * Rows whose Applies depends only on what is selected leave this false and are filtered once per selection.
	 */
	bool bDynamicApplies = false;

	/**
	 * The unit shown after the value, read per subject because it is not always fixed - light
	 * intensity is in nits on a USD-created light and candelas on a native one. Unset draws nothing;
	 * subjects that disagree draw nothing rather than one subject's unit standing for all of them.
	 */
	TFunction<FText(const FResolvedSubject&)> UnitSuffix;

	/** False when this subject cannot supply the channel, which blanks the whole row. */
	TFunction<bool(const FResolvedSubject&, int32 Channel, float& OutValue)> ReadChannel;

	TFunction<void(const FResolvedSubject&, int32 Channel, float Value)> WriteChannel;

	/**
	 * What to Modify() so the edit lands in the transaction. Unset means the subject's value
	 * source, which is right whenever the property is written on the same object it is read from.
	 */
	TFunction<UObject*(const FResolvedSubject&)> GetUndoTarget;

	/**
	 * Runs once per subject after a committed write. This is where the edit is announced to
	 * whatever has to hear about it - for stage prims, the property-changed broadcast that makes
	 * AUsdStageActor author the value back out to USD.
	 */
	TFunction<void(const FResolvedSubject&)> PostWrite;

	int32 GetNumChannels() const
	{
		switch (Row)
		{
			case ETheatreDetailRow::Scalar:  return 1;
			case ETheatreDetailRow::Vector2: return 2;
			case ETheatreDetailRow::Color:   return 4;
			default:                         return 3;
		}
	}
};
