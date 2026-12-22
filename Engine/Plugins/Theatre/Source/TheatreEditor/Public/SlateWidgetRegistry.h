#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"


class FSlateWidgetRegistry
{
public:
	static FSlateWidgetRegistry& Get()
	{
		static FSlateWidgetRegistry Instance;
		return Instance;
	}

	using FFactory = TFunction<TSharedRef<SWidget>()>;

	void Register(FName Name, FFactory Factory) 
	{ 
		Map.Add(Name, MoveTemp(Factory)); 
	}

	void Unregister(FName Name) { Map.Remove(Name); }

	TSharedPtr<SWidget> Create(FName Name) const
	{
		if (const FFactory* F = Map.Find(Name)) { return (*F)(); }
		return nullptr;
	}

private:
	TMap<FName, FFactory> Map;
};