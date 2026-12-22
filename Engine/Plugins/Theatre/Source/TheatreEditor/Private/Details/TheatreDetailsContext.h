// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Details/TheatreDetailRegistry.h"
#include "Templates/Function.h"
#include "TheatreVmTypes.h"

class AActor;
class FTheatreUsdStageVm;
enum class ESelectionSource : uint8;

/**
 * What the details panel binds to: the current selection, already resolved, plus the aggregation
 * rule that turns several selected prims into one set of displayable values.
 */
class FTheatreDetailsContext : public TSharedFromThis<FTheatreDetailsContext>
{
public:
	DECLARE_MULTICAST_DELEGATE(FOnContextChanged);

	FTheatreDetailsContext();
	~FTheatreDetailsContext();

	void Start();
	void Stop();

	/** Fires when the selection changed, i.e. when the panel should rebuild its rows. */
	FOnContextChanged& OnChanged() { return ContextChanged; }

	/**
	 * Re-resolves first if any subject's value source has gone stale. A stage resync destroys and
	 * recreates the generated actors, so a cached component can die without the selection changing;
	 * without this the panel would silently blank until the user reselected.
	 */
	const TArray<FResolvedSubject>& GetSubjects() const;

	/** Registry key shared by everything selected, or null when they disagree or nothing is. */
	UStruct* GetCommonType() const;

	/**
	 * The rows to draw for the current selection, in draw order. Empty when nothing is selected,
	 * and empty when the selected prims have no rows in common - which is what leaves the panel
	 * bare rather than showing one prim's properties as if they applied to all of them.
	 */
	const TArray<const FTheatreDetailProperty*>& GetRows() const;

	/**
	 * Reads one value off every selected prim and collapses them into a single display value.
	 *
	 * Unset means "nothing to show": either nothing is selected, or a subject could not supply
	 * the value, or the subjects disagree. The last of those is what makes a multi-selection
	 * with differing values render blank instead of picking one arbitrarily.
	 */
	template <typename T>
	TOptional<T> Aggregate(TFunctionRef<bool(const FResolvedSubject&, T&)> Read) const
	{
		TOptional<T> Result;

		for (const FResolvedSubject& Subject : GetSubjects())
		{
			T Value{};
			if (!Read(Subject, Value))
			{
				return TOptional<T>();
			}

			if (!Result.IsSet())
			{
				Result = Value;
			}
			else if (!(Result.GetValue() == Value))
			{
				return TOptional<T>();
			}
		}

		return Result;
	}

	/** The actor a subject's transform is read from and written to. */
	static AActor* TransformActorFor(const FResolvedSubject& Subject);

private:
	void HandleSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source);
	void Rebuild(const TArray<TheatreVm::FNodeId>& Ids);

	/**
	 * Turns one selected node into something the rows can read.
	 *
	 * False when the node no longer exists at all. True with no value source is the normal answer
	 * for a prim the stage actor built nothing for - an unloaded payload, a scope - which still
	 * names itself in the panel header but has no properties to offer.
	 */
	bool Resolve(uint64 NodeId, const FString& Path, FResolvedSubject& Out) const;

	/** Re-runs Resolve over everything currently selected. */
	void ResolveAll() const;

	FTheatreDetailRegistry Registry;

	TSharedPtr<FTheatreUsdStageVm> Store;

	mutable TArray<FResolvedSubject> Subjects;

	/** Rows only change when the common type does, so they are recomputed on that rather than per read. */
	mutable TArray<const FTheatreDetailProperty*> CachedRows;
	/** Every row registered for CachedRowType, before Applies; and whether any of them is bDynamicApplies. */
	mutable TArray<const FTheatreDetailProperty*> CachedAllRows;
	mutable bool bHasDynamicRows = false;
	mutable UStruct* CachedRowType = nullptr;
	mutable bool bRowsCached = false;

	FOnContextChanged ContextChanged;
	FDelegateHandle SelectionHandle;
};
