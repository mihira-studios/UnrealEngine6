// Copyright Mihira Visual Labs Pvt Ltd.

#include "Details/TheatreDetailsContext.h"

#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"

#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"

#include "Components/SceneComponent.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

FTheatreDetailsContext::FTheatreDetailsContext()
{
	TheatreDetailRows::RegisterBuiltins(Registry);
}

FTheatreDetailsContext::~FTheatreDetailsContext()
{
	Stop();
}

void FTheatreDetailsContext::Start()
{
	if (SelectionHandle.IsValid())
	{
		return;
	}

	Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();
	SelectionHandle = Store->OnSelectionChanged().AddRaw(
		this, &FTheatreDetailsContext::HandleSelectionChanged);

	// Adopt whatever was already selected before the panel opened.
	Rebuild(Store->GetSelection());
}

void FTheatreDetailsContext::Stop()
{
	if (Store.IsValid() && SelectionHandle.IsValid())
	{
		Store->OnSelectionChanged().Remove(SelectionHandle);
	}

	SelectionHandle.Reset();
	Store.Reset();
	Subjects.Reset();
}

void FTheatreDetailsContext::HandleSelectionChanged(
	const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource /*Source*/)
{
	Rebuild(Ids);
}

void FTheatreDetailsContext::Rebuild(const TArray<TheatreVm::FNodeId>& Ids)
{
	Subjects.Reset(Ids.Num());

	for (const TheatreVm::FNodeId Id : Ids)
	{
		// The pseudo-root stands for the stage itself, not for anything the user picked.
		const TheatreVm::FNodeSnapshot* Snapshot = Store.IsValid() ? Store->FindNode(Id) : nullptr;
		if (!Snapshot || Snapshot->bIsPseudoRoot)
		{
			continue;
		}

		FResolvedSubject Resolved;
		if (Resolve(Id, Snapshot->Path, Resolved))
		{
			Subjects.Add(MoveTemp(Resolved));
		}
	}

	bRowsCached = false;
	ContextChanged.Broadcast();
}

bool FTheatreDetailsContext::Resolve(uint64 NodeId, const FString& Path, FResolvedSubject& Out) const
{
	if (!Store.IsValid())
	{
		return false;
	}

	// The id is the authority; the path is the fallback, because a store reset hands the same prim
	// a new id and only the path still finds it.
	TheatreVm::FNodeId ResolvedId = NodeId;
	const TheatreVm::FNodeSnapshot* Snapshot = ResolvedId != TheatreVm::InvalidNodeId
		? Store->FindNode(ResolvedId)
		: nullptr;

	if (!Snapshot && !Path.IsEmpty())
	{
		ResolvedId = Store->ResolveByPath(Path);
		Snapshot = ResolvedId != TheatreVm::InvalidNodeId ? Store->FindNode(ResolvedId) : nullptr;
	}

	if (!Snapshot)
	{
		return false;
	}

	// Cleared rather than left alone: this also runs to refresh an existing subject, and a
	// component that has since been destroyed must not survive the refresh.
	Out.Type = nullptr;
	Out.ValueSource = nullptr;

	Out.NodeId = ResolvedId;
	Out.Path = Snapshot->Path;
	Out.DisplayName = Snapshot->Name.ToString();
	Out.PrimTypeName = Snapshot->TypeName;

	// The generated component's class - not the prim's USD type name - is what identifies the
	// subject for row lookup. USD's light types do not map one to one onto UE's: a SphereLight
	// becomes a point light or a spot light depending on whether UsdLuxShapingAPI is applied, and
	// both RectLight and DiskLight become a rect light. Keying off the type name would show point
	// light properties on every spot light.
	//
	// No stage actor, or a prim the actor built nothing for (an unloaded payload, a scope, a type
	// with no UE representation), still resolves - it names itself in the panel header and simply
	// has no properties to offer.
	IUsdStageModule& UsdStageModule = FModuleManager::LoadModuleChecked<IUsdStageModule>(TEXT("UsdStage"));
	AUsdStageActor* StageActor = UsdStageModule.FindUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	if (!StageActor)
	{
		return true;
	}

	if (USceneComponent* Component = StageActor->GetGeneratedComponent(Snapshot->Path))
	{
		Out.Type = Component->GetClass();
		Out.ValueSource = Component;
	}

	return true;
}

void FTheatreDetailsContext::ResolveAll() const
{
	// Backwards, and the identity is copied out first: Resolve writes into the same subject it is
	// being told to look up, and a prim that has stopped existing drops out of the list entirely.
	for (int32 Index = Subjects.Num() - 1; Index >= 0; --Index)
	{
		const uint64 NodeId = Subjects[Index].NodeId;
		const FString Path = Subjects[Index].Path;

		if (!Resolve(NodeId, Path, Subjects[Index]))
		{
			Subjects.RemoveAt(Index);
		}
	}
}

const TArray<const FTheatreDetailProperty*>& FTheatreDetailsContext::GetRows() const
{
	// Nothing selected shows nothing at all, rather than a set of rows with every field blanked -
	// an empty selection is not a selection whose values disagree.
	UStruct* RowType = GetSubjects().Num() > 0 ? GetCommonType() : nullptr;

	if (!bRowsCached || RowType != CachedRowType)
	{
		Registry.CollectFor(RowType, CachedAllRows);
		bHasDynamicRows = CachedAllRows.ContainsByPredicate([](const FTheatreDetailProperty* Row) { return Row && Row->bDynamicApplies; });
		bRowsCached = false;
	}

	if (!bRowsCached || bHasDynamicRows)
	{
		CachedRows = CachedAllRows;

		// A row survives only if it applies to every selected prim - the same intersection rule
		// the values themselves follow, so a mixed selection never offers a control that would only
		// mean something for part of it.
		CachedRows.RemoveAll([this](const FTheatreDetailProperty* Row)
		{
			if (!Row || !Row->Applies)
			{
				return false;
			}

			for (const FResolvedSubject& Subject : Subjects)
			{
				if (!Row->Applies(Subject))
				{
					return true;
				}
			}

			return false;
		});

		CachedRowType = RowType;
		bRowsCached = true;
	}

	return CachedRows;
}

const TArray<FResolvedSubject>& FTheatreDetailsContext::GetSubjects() const
{
	for (const FResolvedSubject& Subject : Subjects)
	{
		if (Subject.Type && !Subject.ValueSource.IsValid())
		{
			// Resolve without broadcasting: this runs from the panel's paint-time attribute reads,
			// where re-entering the panel rebuild would be a bad idea.
			ResolveAll();
			break;
		}
	}

	return Subjects;
}

UStruct* FTheatreDetailsContext::GetCommonType() const
{
	UStruct* Common = nullptr;

	for (const FResolvedSubject& Subject : GetSubjects())
	{
		if (!Subject.Type)
		{
			return nullptr;
		}

		if (!Common)
		{
			Common = Subject.Type;
			continue;
		}

		// Walk up until one type contains the other. The result is the nearest shared ancestor,
		// which is exactly the set of properties both subjects can offer.
		while (Common && !Subject.Type->IsChildOf(Common))
		{
			Common = Common->GetSuperStruct();
		}

		if (!Common)
		{
			return nullptr;
		}
	}

	return Common;
}

// The transform shown here is the actor's, not the generated component's relative transform.
// That is what this panel has always displayed, so it is preserved; for prims whose component
// is a child within the stage hierarchy the two differ, and which one Theatre should author is
// an open question that has to be settled before transform rows are considered finished.
AActor* FTheatreDetailsContext::TransformActorFor(const FResolvedSubject& Subject)
{
	if (USceneComponent* Component = Cast<USceneComponent>(Subject.ValueSource.Get()))
	{
		return Component->GetOwner();
	}

	return Cast<AActor>(Subject.ValueSource.Get());
}
