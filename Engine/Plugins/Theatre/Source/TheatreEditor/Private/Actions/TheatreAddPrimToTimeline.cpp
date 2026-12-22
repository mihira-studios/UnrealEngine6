// Fill out your copyright notice in the Description page of Project Settings.


#include "Actions/TheatreAddPrimToTimeline.h"

#include "TheatreOutliner.h"
#include "TheatreEditor.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "Actors/TheatreActor.h"
#include "Editor.h"


bool FTheatreAddPrimToTimeline::Execute()
{
	// Access the Module
	FTheatreEditorModule& Mod = FModuleManager::GetModuleChecked<FTheatreEditorModule>("TheatreEditor");
	
	// Get a reference to the Outliner
	TSharedPtr<STheatreOutliner> Outliner = Mod.GetOutliner();
	
	// Fetch the Selected Prim Path and the related selected actor
	FString SelectedPrimPath = Outliner->GetSelectedPrimPath();
	TSet<AActor*> CurrentlySelectedActors = Outliner->GetCurrentlySelectedActors();
	
	if (UEditorActorSubsystem* EAS = GEditor->GetEditorSubsystem<UEditorActorSubsystem>())
	{		
		for (AActor* Actor : CurrentlySelectedActors)
		{
			AActor* NewActor = EAS->SpawnActorFromClass(ATheatreActor::StaticClass(), Actor->GetActorLocation(),Actor->GetActorRotation());
			if (NewActor)
			{
				if (ATheatreActor* TA = Cast<ATheatreActor>(NewActor))
				{
					TA->SetLinkedPrim(SelectedPrimPath);
				}
			}
			
			// quit after the first one.
			break;
		}
	}
	
	return true;
}
