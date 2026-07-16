// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdEditorStyle.h"

#include "Interfaces/IPluginManager.h"
#include "SlateOptMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/SlateStyleMacros.h"

#define IMAGE_PLUGIN_BRUSH(RelativePath, ...) FSlateImageBrush(FTheatreUsdEditorStyle::InContent(RelativePath, ".png"), __VA_ARGS__)
#define RootToContentDir StyleSet->RootToContentDir

FString FTheatreUsdEditorStyle::InContent(const FString& RelativePath, const ANSICHAR* Extension)
{
	static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("Theatre"))->GetContentDir();
	return (ContentDir / RelativePath) + Extension;
}

TSharedPtr<FSlateStyleSet> FTheatreUsdEditorStyle::StyleSet = nullptr;
TSharedPtr<class ISlateStyle> FTheatreUsdEditorStyle::Get()
{
	return StyleSet;
}

FName FTheatreUsdEditorStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("TheatreUsdEditor"));
	return StyleSetName;
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FTheatreUsdEditorStyle::Initialize()
{
	// const icon sizes
	const FVector2D Icon8x8(8.0f, 8.0f);
	const FVector2D Icon14x14(14.0f, 14.0f);
	const FVector2D Icon16x16(16.0f, 16.0f);
	const FVector2D Icon20x20(20.0f, 20.0f);
	const FVector2D Icon40x40(40.0f, 40.0f);

	// register once.
	if (StyleSet.IsValid())
		return;

	StyleSet = MakeShareable(new FSlateStyleSet(GetStyleSetName()));
	StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	{
		// Height of items in the stage/layer tree views
		StyleSet->Set("TheatreUsdEditor.ListItemHeight", 20.f);

		// Color of Prim labels that have composition arcs
		StyleSet->Set("TheatreUsdEditor.PrimCompositionArcColor", FLinearColor(FColor::Orange));

		// Highlighted color of prim labels with composition arcs
		StyleSet->Set("TheatreUsdEditor.HighlightPrimCompositionArcColor", FLinearColor(0.2f, 0.08f, 0.0f, 1.0f));

		/**
		 * Checkmark that is always white. We can't use the editor style one in some places (which by default is styled blue)
		 * because the highlight color is also the same blue, so the checkbox would be invisible
		 */
		StyleSet->Set("TheatreUsdEditor.CheckBoxImage", new IMAGE_BRUSH("Common/Check", Icon14x14, FLinearColor::White));
		StyleSet->Set("TheatreUsdEditor.ActorPickerFlashBrush", new FSlateRoundedBoxBrush(FLinearColor::White, 4.0f));

		/**
		 * Button without a background, border or foreground color that doesn't move when pressed.
		 * No foreground color is important to let the automatic slate foreground color propagate down.
		 */
		const FButtonStyle Style = FButtonStyle()
										.SetNormal(FSlateNoResource())
										.SetHovered(FSlateNoResource())
										.SetPressed(FSlateNoResource())
										.SetDisabled(FSlateNoResource())
										.SetNormalPadding(FMargin(2, 2, 2, 2))
										.SetPressedPadding(FMargin(2, 2, 2, 2));

		StyleSet->Set("TheatreNoBorder", Style);
	}

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef IMAGE_PLUGIN_BRUSH
#undef RootToContentDir

void FTheatreUsdEditorStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}