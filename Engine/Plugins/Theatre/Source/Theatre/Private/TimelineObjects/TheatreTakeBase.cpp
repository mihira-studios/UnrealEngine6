// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreTakeBase.h"

#include "TimelineObjects/TheatreSection.h"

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
