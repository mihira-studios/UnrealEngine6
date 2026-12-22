// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreAnimTake.h"

#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "Misc/Paths.h"
#include "TimelineObjects/TheatreShots.h"
#include "FTheatreAppStyle.h"
#include "TheatreStatics.h"
#include "Systems/TheatreUsdHelperFunctions.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"


int32 UTheatreAnimTake::GetNumSections()
{
	return Sections.Num();
}

bool UTheatreAnimTake::RefuseIfDiskReadOnly(const TCHAR* What) const
{
	if (!bDiskReadOnly)
	{
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::%s: '%s' on %s is a DCC anim take shown read-only from disk (%s); nothing was changed."),
		What, *GetTakeName().ToString(), *GetParentPrimPath(), *GetTakeUsdPath());
	return true;
}

void UTheatreAnimTake::InitFromDiskReadOnly(const FTheatreSceneDataAnimFile& File, UTheatreShots* InParentShot, bool bInIsCamera)
{
	if (!InParentShot || File.File.IsEmpty())
	{
		return;
	}
	TakeType = ETheatreTakeType::AnimationTake;
	Name = FName(*File.Name);
	ParentPrimPath = File.Prim;
	ParentShot = InParentShot;
	bIsCamera = bInIsCamera;
	bIsBaked = true;
	// What USD composes (lay payloads the file); set directly, never through SetTakeActiveState, which would author.
	bIsTakeActive = File.bActive;
	SetTakeUsdPath(File.File);

	// As AddSection's section: over the shot, named after the file.
	FTheatreAnimationSection Section = FTheatreAnimationSection();
	// Deterministic, so a rebuild keeps the same section identity; never stored.
	Section.SectionId = FGuid::NewDeterministicGuid(File.File.ToLower());
	Section.StartFrame = InParentShot->ShotStartFrame;
	Section.SectionLength = InParentShot->ShotDuration;
	Section.EndFrame = InParentShot->GetEndFrame();
	Section.AnimationFilePath = File.File;
	Section.Name = FName(*FPaths::GetCleanFilename(File.File));
	// FRAMES, as InitFromFile stores it (not seconds; see doc 115 section 16): read from the file by theatre_py, in the
	// shot's frames, both ends included. 0 = the file has no time range.
	Section.AnimationDuration = static_cast<float>(FMath::Max(File.Frames.Get(0), 0));
	Sections.Reset();
	Sections.Add(TInstancedStruct<FTheatreAnimationSection>::Make(Section));
	SetCurrentSectionId(0);
	bDiskReadOnly = true;
}

int32 UTheatreAnimTake::AddSection()
{
	if (!GetParentShot())
		return -1;
	if (RefuseIfDiskReadOnly(TEXT("AddSection")))
	{
		return INDEX_NONE;
	}
	
	if (Sections.Num() > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::AddSection: Unable to get the DesktopPlatformModule"));
		return INDEX_NONE;
	}
	
	IDesktopPlatform* DeskPlat = FDesktopPlatformModule::Get();
	if (!DeskPlat)
	{
		UE_LOG(LogTemp, Warning, TEXT("STakeRow::AddSection: Unable to get the DesktopPlatformModule"));
		return -1;
	}
	const FString ProjName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
	if (ProjName.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("STakeTow::AddSection : Unable to identify the project."));
		return -1;
	}
	
	void* ParentWindowHandle = nullptr;
	if (TSharedPtr<SWindow> ParentWindow = FSlateApplication::Get().GetActiveTopLevelWindow())
	{
		ParentWindowHandle = ParentWindow->GetNativeWindow()->GetOSWindowHandle();
	}
	
	const FString DialogTitle = TEXT("Choose an animation to load");
	const FString DefaultPath = FPaths::Combine("C:/projects", ProjName);
	const FString DefaultFile = TEXT("");
	const FString FileTypes = TEXT("USD files (*.usd, *.usda, *.usdc)|*.usd;*.usda;*.usdc");
	
	TArray<FString> OutFileNames;
	const bool bOpened = DeskPlat->OpenFileDialog(
		ParentWindowHandle,
		DialogTitle,
		DefaultPath,
		DefaultFile,
		FileTypes,
		EFileDialogFlags::Multiple,
		OutFileNames);
	
	if (!(bOpened && OutFileNames.Num() > 0))
	{
		//Did not open a file so don't create a section
		return -1;
	}
	
	FString OutFile = OutFileNames[0];
	OutFile = FPaths::ConvertRelativePathToFull(OutFile);
	FPaths::NormalizeFilename(OutFile);
	FPaths::CollapseRelativeDirectories(OutFile);
		
	SetTakeUsdPath(OutFile);
	
	const FString UsdFilePath = GetTakeUsdPath();
	
	if (Sections.Num() == 0)
	{
		GetParentShot()->Modify();
		// Let's set the UsdAnimPath here
		FTheatreAnimationSection Section = FTheatreAnimationSection();
		Section.StartFrame = ParentShot->ShotStartFrame;
		Section.SectionLength = ParentShot->ShotDuration;
		Section.EndFrame = ParentShot->GetEndFrame();
		Section.AnimationFilePath = UsdFilePath;
		// FRAMES, read from the file by the rule the disk path uses (ReadAnimFileFrames; was never set, so the take's
		// length read 0). 0 when the file has no time range.
		Section.AnimationDuration = static_cast<float>(FMath::Max(ReadAnimFileFrames(UsdFilePath, ParentShot->GetShotLayoutLayerPath()).Get(0), 0));
		Section.Name = FName(FPaths::GetCleanFilename(UsdFilePath)); //TEXT("Animation");
		Sections.Add(TInstancedStruct<FTheatreAnimationSection>::Make(Section));
		SetCurrentSectionId(0);
		GetParentShot()->SaveShot();
	}
	
	// Route through the same single entry point the eye-icon (ActivateTake)
	// uses, instead of calling AddAnimationToLayer directly. AddTakeForPrim's
	// earlier ActivateTakeForPrim call at creation time bailed out (no file
	// yet -> bIsTakeActive stayed false), so this is the first activation:
	// ActivateTakeForPrim's `!Take->IsTakeActive()` guard passes, deactivates
	// any previously-active sibling take for this prim, then calls
	// SetTakeActiveState(true) -- which now has a non-empty TakeUsdPath, runs
	// Super:: to flip bIsTakeActive to true, and imports exactly once. Once
	// bIsTakeActive is true here, a later eye-icon click's guard correctly
	// no-ops instead of re-importing (was the double-import bug).
	if (UTheatreShots* Shot = GetParentShot())
	{
		Shot->ActivateTakeForPrim(this, ParentPrimPath);
	}
	return  0;
}

bool UTheatreAnimTake::InitFromFile(const FString& UsdFilePath, FName SectionName, int32 NumFrames)
{
	UTheatreShots* Shot = GetParentShot();
	if (!Shot || Sections.Num() > 0 || UsdFilePath.IsEmpty() || RefuseIfDiskReadOnly(TEXT("InitFromFile")))
	{
		return false;
	}
	FString File = FPaths::ConvertRelativePathToFull(UsdFilePath);
	FPaths::NormalizeFilename(File);
	FPaths::CollapseRelativeDirectories(File);

	Modify();
	Shot->Modify();
	SetTakeUsdPath(File);

	// As AddSection's dialog path, minus the dialog.
	FTheatreAnimationSection Section = FTheatreAnimationSection();
	Section.StartFrame = Shot->ShotStartFrame;
	Section.SectionLength = Shot->ShotDuration;
	Section.EndFrame = Shot->GetEndFrame();
	Section.AnimationFilePath = GetTakeUsdPath();
	Section.AnimationDuration = static_cast<float>(FMath::Max(NumFrames, 0));
	Section.Name = SectionName.IsNone() ? FName(FPaths::GetCleanFilename(File)) : SectionName;
	Sections.Add(TInstancedStruct<FTheatreAnimationSection>::Make(Section));
	SetCurrentSectionId(0);
	Shot->SaveShot();
	return true;
}

int32 UTheatreAnimTake::GetTakeLength()
{
	if (Sections.Num() == 1)
		return (int32)Sections[0].GetPtr()->AnimationDuration;
	
	return 0;
}

TOptional<int32> UTheatreAnimTake::ReadAnimFileFrames(const FString& UsdFilePath, const FString& ShotLayerPath)
{
	if (UsdFilePath.IsEmpty())
	{
		return {};
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("file_path"), FPaths::ConvertRelativePathToFull(UsdFilePath));
	Kwargs->SetStringField(TEXT("shot_layer"), ShotLayerPath);
	TSharedPtr<FJsonValue> Result;
	FString Error;
	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (!TheatreGenAnim::CallPython(TEXT("querylib.get_anim_file_length"), Kwargs, Result, Error)
		|| !Result.IsValid() || !Result->TryGetObject(Obj) || !Obj || !Obj->IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::ReadAnimFileFrames: could not read the length of %s (%s)."),
			*UsdFilePath, Error.IsEmpty() ? TEXT("no result") : *Error);
		return {};
	}
	int32 Frames = 0;
	// "frames" is null for a file with no time range (static) or one that cannot be opened.
	if (!(*Obj)->TryGetNumberField(TEXT("frames"), Frames))
	{
		return {};
	}
	return Frames;
}

bool UTheatreAnimTake::FillMissingLengthFromFile()
{
	if (bDiskReadOnly || Sections.Num() != 1)
	{
		return false;
	}
	FTheatreAnimationSection* Section = Sections[0].GetMutablePtr();
	if (!Section || Section->AnimationDuration > 0.f)
	{
		return false;
	}
	const FString File = !Section->AnimationFilePath.IsEmpty() ? Section->AnimationFilePath : GetTakeUsdPath();
	if (File.IsEmpty())
	{
		return false;
	}
	UTheatreShots* Shot = GetParentShot();
	const TOptional<int32> Frames = ReadAnimFileFrames(File, Shot ? Shot->GetShotLayoutLayerPath() : FString());
	if (!Frames.IsSet() || Frames.GetValue() <= 0)
	{
		return false;
	}
	// Directly: no Modify() / MarkPackageDirty (see the header) - a value derived from the file is not an edit.
	Section->AnimationDuration = static_cast<float>(Frames.GetValue());
	UE_LOG(LogTemp, Log, TEXT("UTheatreAnimTake: '%s' on %s had no length; %d frames read from %s (not saved until the shot is)."),
		*GetTakeName().ToString(), *GetParentPrimPath(), Frames.GetValue(), *File);
	return true;
}

bool UTheatreAnimTake::IsTakeEmpty()
{
	return Sections.Num() == 0;
}

void UTheatreAnimTake::RemoveSection(int Index)
{
	if (RefuseIfDiskReadOnly(TEXT("RemoveSection")))
	{
		return;
	}
	// Remove all sections. We will first clear the animation layer
	// if it has been loaded and applied in.

	Sections.Reset();
	CurrentSectionId = INDEX_NONE;
}

void UTheatreAnimTake::BakeTake()
{
	// Do nothing: NOT RELEVANT TO ANIMATION SECTIONS
}

void UTheatreAnimTake::SetCurrentSectionId(int32 NewSectionId)
{
	CurrentSectionId = NewSectionId;
}

void UTheatreAnimTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	for (const TInstancedStruct<FTheatreAnimationSection>& S : Sections)
	{
		Fn(S.Get());
	}
}

FConstStructView UTheatreAnimTake::GetSection(int32 Index) const
{
	if (Sections.IsValidIndex(Index))
	{
		return FConstStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning the default section."));
	return nullptr;
}

FStructView UTheatreAnimTake::GetSectionMutable(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		return FStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMutableMemory());;
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning the default section."));
	return nullptr;
}

void UTheatreAnimTake::Evaluate(FFrameNumber CurrentFrame) const
{

}

void UTheatreAnimTake::OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame)
{
	GetParentShot()->GetUsdStageActor()->SetTime(NewFrame.Value);
}

bool UTheatreAnimTake::RetargetLastImportedTakeFilePath(const FString& OldPath, const FString& NewPath)
{
	if (OldPath.IsEmpty() || NewPath.IsEmpty() || LastImportedTakeFilePath.IsEmpty() || RefuseIfDiskReadOnly(TEXT("RetargetLastImportedTakeFilePath")))
	{
		return false;
	}

	FString NormStored = FPaths::ConvertRelativePathToFull(LastImportedTakeFilePath);
	FString NormOld = FPaths::ConvertRelativePathToFull(OldPath);
	FPaths::NormalizeFilename(NormStored);
	FPaths::NormalizeFilename(NormOld);
	if (!NormStored.Equals(NormOld, ESearchCase::IgnoreCase))
	{
		return false;
	}

	Modify();
	LastImportedTakeFilePath = NewPath;
	MarkPackageDirty();
	return true;
}

void UTheatreAnimTake::RemoveAnimationPayload()
{
	if (RefuseIfDiskReadOnly(TEXT("RemoveAnimationPayload")))
	{
		return;
	}
	const FString LayoutLayerPath = GetParentShot()->GetShotLayoutLayerPath();
	// Pass the slot ParentPrimPath — UnloadAnimationFromLayer derives the
	// .../root/Animation leaf the same way LoadAnimationLayer does. The
	// generic RemovePayloadFromLayer would poke the slot directly and miss it.
	// LastImportedTakeFilePath is forwarded so a camera-typed take can be
	// evicted from the layout's accumulated sublayer stack by exact file path;
	// it's ignored for non-camera targets (see UnloadAnimationFromLayer).
	UTheatreStatics::UnloadAnimationFromLayer(LayoutLayerPath, ParentPrimPath, LastImportedTakeFilePath);
}

const FSlateBrush* UTheatreAnimTake::GetIcon() const
{
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AnimationTake");
}

FSlateColor UTheatreAnimTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TakeAnim"));
}

void UTheatreAnimTake::SetTakeActiveState(bool bNewActive)
{
	// A read-only disk take (InitFromDiskReadOnly) is NOT refused here (fix 2026-11-13): (de)activation swaps the payload
	// in the shot's lay layer only - never the take file - so a prim whose active take is a read-only DCC take can be
	// switched to another take and back. On a sequence locked read-only (every USD-built timeline, where disk takes
	// live) lay may not be saved: load/unload_skel_anim_* then swap it in memory and write nothing.
	const FString LayoutLayerPath = GetParentShot()->GetShotLayoutLayerPath();
	if (bNewActive)
	{
		// Guard BEFORE Super::SetTakeActiveState -- a take with no file yet must
		// never be flagged active with nothing actually loaded.
		if (GetTakeUsdPath().IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::SetTakeActiveState: Invalid TakeUSD found, skipping AddAnimationToLayer"));
			return;
		}

		Super::SetTakeActiveState(bNewActive);
		if (LayoutLayerPath.IsEmpty())
		{
			// No stage / no lay for this shot (a shot that is not loaded): nothing to author into. Was a Python call with
			// an empty layer path.
			UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::SetTakeActiveState: '%s' on %s: the shot has no layout layer open; flagged active, nothing authored."),
				*GetTakeName().ToString(), *ParentPrimPath);
			return;
		}

		// Load = swap-in: load_skel_anim_to_layer clears any prior payload on
		// the leaf and adds this one (target_prim_path=/Animation). For camera
		// prims this instead imports a NEW take file sublayered at index 0
		// (import_camera_take never evicts a prior camera take) -- cache the
		// returned path so a later deactivate/remove can evict exactly this file.
		const FString AnimPath = FPaths::ConvertRelativePathToFull(GetTakeUsdPath());
		const float ShotStartFrame = static_cast<float>(GetParentShot()->ShotStartFrame.Value);
		LastImportedTakeFilePath = UTheatreStatics::AddAnimationToLayer(LayoutLayerPath, ParentPrimPath, AnimPath, ShotStartFrame, TimeOffset);
	}
	else
	{
		// Deactivation always calls Super regardless of guard state.
		Super::SetTakeActiveState(bNewActive);
		if (LayoutLayerPath.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("UTheatreAnimTake::SetTakeActiveState: '%s' on %s: the shot has no layout layer open; flagged inactive, nothing authored."),
				*GetTakeName().ToString(), *ParentPrimPath);
			return;
		}
		UTheatreStatics::UnloadAnimationFromLayer(LayoutLayerPath, ParentPrimPath, LastImportedTakeFilePath);
	}
}

void UTheatreAnimTake::RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap)
{
	if (RefuseIfDiskReadOnly(TEXT("RetargetFilePaths")))
	{
		return;
	}
	Super::RetargetFilePaths(Remap);
	LastImportedTakeFilePath = Remap(LastImportedTakeFilePath);
	for (TInstancedStruct<FTheatreAnimationSection>& Section : Sections)
	{
		if (FTheatreAnimationSection* AnimSection = Section.GetMutablePtr())
		{
			const FString OldPath = AnimSection->AnimationFilePath;
			AnimSection->AnimationFilePath = Remap(OldPath);

			// AddSection names a section after its file; a section still carrying that name follows the file.
			if (AnimSection->Name == FName(FPaths::GetCleanFilename(OldPath)))
			{
				AnimSection->Name = FName(FPaths::GetCleanFilename(AnimSection->AnimationFilePath));
			}
		}
	}
}

void UTheatreAnimTake::OnShotSplit(int32 CutOffset, bool bSecondPart, const FString& ShotFolder)
{
	if (RefuseIfDiskReadOnly(TEXT("OnShotSplit")))
	{
		return;
	}
	Super::OnShotSplit(CutOffset, bSecondPart, ShotFolder);
	if (bSecondPart && !GetTakeUsdPath().IsEmpty())
	{
		TimeOffset -= CutOffset;
	}
}

void UTheatreAnimTake::SetTakeUsdPath(const FString& NewUsdPath)
{
	if (RefuseIfDiskReadOnly(TEXT("SetTakeUsdPath")))
	{
		return;
	}
	FString InPath = NewUsdPath;
	FPaths::NormalizeFilename(InPath);

	// Another file's times are its own: an offset kept for the previous one doesn't apply to it.
	if (InPath != GetTakeUsdPath())
	{
		TimeOffset = 0.f;
	}
	Super::SetTakeUsdPath(InPath);
}

void UTheatreAnimTake::ModifyName(FName NewName)
{
	if (RefuseIfDiskReadOnly(TEXT("ModifyName")))
	{
		return;
	}
	Sections[CurrentSectionId].GetMutablePtr()->Name = NewName;
}

void UTheatreAnimTake::ModifyStartFrame(FFrameNumber NewStartFrame)
{
	if (RefuseIfDiskReadOnly(TEXT("ModifyStartFrame")))
	{
		return;
	}
	Sections[CurrentSectionId].GetMutablePtr()->StartFrame = NewStartFrame;
}

void UTheatreAnimTake::ActivateAnimationLayer()
{

}

void UTheatreAnimTake::DeactivateAnimationLayer()
{

}