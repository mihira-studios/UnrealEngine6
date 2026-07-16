// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 05/02/2026

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

/*
 *Message widget that is drawn at the bottom right corner of the viewport
 *
 *This class maintains a library of message widgets that are mapped to parent objects. Use static accessors to create, edit and remove messages
 */
class SViewportStatusMessage : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SViewportStatusMessage){}
		
	SLATE_END_ARGS()
	
	void Construct(FArguments Args);
	
	static void CreateStatusMessageWidget(void* Owner, const FText& Message);
	static void SetMessageText(void* Owner, const FText& Message);
	static void RemoveStatusMessageWidget(void* Owner);
	
	void SetMessage(const FText& Message) const;
	
protected:
	
	TSharedPtr<STextBlock> MessageBox;
};
