// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreTakeBase.h"

#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"

void UTheatreTakeBase::ApplySceneDataRecord(const FTheatreSceneDataTake& Record, UTheatreShots* InParentShot, bool bInIsCamera, float FrameRate)
{
	ApplySceneDataIdentity(Record, InParentShot, bInIsCamera);
	RestoreSceneDataSections(Record, FrameRate > 0.f ? FrameRate : 24.f);
}

void UTheatreTakeBase::ApplySceneDataIdentity(const FTheatreSceneDataTake& Record, UTheatreShots* InParentShot, bool bInIsCamera)
{
	SceneDataTakeId = Record.Id;
	Name = FName(*Record.Name);
	ParentPrimPath = Record.Prim;
	ParentShot = InParentShot;
	bIsCamera = bInIsCamera;
	bIsBaked = Record.bFileExists;
	bIsTakeActive = Record.bActive;
	TakeFilePath = Record.File;
}

void UTheatreTakeBase::FillSceneDataSection(FTheatreSectionBase& Out, const FTheatreSceneDataSection& In, float FrameRate)
{
	// A section with no stored id still needs a stable identity for the UI's by-id lookups; never written anywhere.
	Out.SectionId = In.Id.IsValid() ? In.Id : FGuid::NewGuid();
	Out.Name = FName(*In.Name);
	Out.StartFrame = FFrameNumber(In.StartFrame);
	Out.EndFrame = FFrameNumber(In.EndFrame);
	Out.SectionLength = (In.EndFrame - In.StartFrame) / FrameRate;
}

void UTheatreTakeBase::ShiftFrames(int32 Delta)
{
	const int32 NumSections = GetNumSections();
	for (int32 Index = 0; Index < NumSections; ++Index)
	{
		FStructView View = GetSectionMutable(Index);
		const UScriptStruct* Struct = View.GetScriptStruct();
		if (!Struct || !View.GetMemory() || !Struct->IsChildOf(FTheatreSectionBase::StaticStruct()))
		{
			continue;
		}

		FTheatreSectionBase& Section = *reinterpret_cast<FTheatreSectionBase*>(View.GetMemory());
		Section.StartFrame += Delta;
		Section.EndFrame += Delta;

		if (Struct->IsChildOf(FTheatreTransformSectionBase::StaticStruct()))
		{
			FTheatreTransformSectionBase& TransformSection = static_cast<FTheatreTransformSectionBase&>(Section);
			TMap<FFrameNumber, FTransformInfo> Shifted;
			Shifted.Reserve(TransformSection.Transforms.Num());
			for (const TPair<FFrameNumber, FTransformInfo>& Key : TransformSection.Transforms)
			{
				Shifted.Add(Key.Key + Delta, Key.Value);
			}
			TransformSection.Transforms = MoveTemp(Shifted);
		}
	}
}
