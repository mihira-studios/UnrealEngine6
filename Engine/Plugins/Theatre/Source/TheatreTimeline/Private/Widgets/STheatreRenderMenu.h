// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "ITheatreRenderLauncher.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

/**
 * The Render button's pop-up (2026-12-04): EXR | PNG pills, one checkbox per pass, the folder the render is written to,
 * and a Render button that starts it with those settings. Warns, and keeps Render disabled, while no pass is ticked.
 *
 * Edits the caller's FTheatreRenderRequest in place, so the choices outlive the pop-up (it closes when the folder
 * dialog opens, and the timeline re-opens it). Content only, in the Theatre card look (STheatreMenuCard's background);
 * the host pushes it as a menu.
 */
class STheatreRenderMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreRenderMenu) {}
		/** The settings shown and edited. */
		SLATE_ARGUMENT(TSharedPtr<FTheatreRenderRequest>, Settings)
		/** The pipeline's render folder, shown while Settings->OutputFolder is empty. */
		SLATE_ARGUMENT(FString, DefaultFolder)
		/** "Render shot sh003" / "Render all 4 shots". */
		SLATE_ARGUMENT(FText, Title)
		/** What Render does, under the title. */
		SLATE_ARGUMENT(FText, Subtitle)
		/** Browse... was clicked: the host opens the folder dialog (and re-opens this pop-up after it). */
		SLATE_EVENT(FSimpleDelegate, OnBrowseFolder)
		/** Any setting changed (the host saves them). */
		SLATE_EVENT(FSimpleDelegate, OnSettingsChanged)
		/** Render was clicked with at least one pass ticked. */
		SLATE_EVENT(FSimpleDelegate, OnRender)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakeSectionLabel(const FText& Label) const;
	TSharedRef<SWidget> MakePassRow(ETheatreRenderPass Pass, const FText& Label, const FText& Hint);
	bool HasAnyPass() const;
	FText GetFolderText() const;
	void Changed() const;

	TSharedPtr<FTheatreRenderRequest> Settings;
	FString DefaultFolder;
	FSimpleDelegate OnBrowseFolder;
	FSimpleDelegate OnSettingsChanged;
	FSimpleDelegate OnRender;
	FButtonStyle RowStyle;
	FEditableTextBoxStyle FolderStyle;
};
