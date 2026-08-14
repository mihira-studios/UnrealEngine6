// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreCameraContextStack.h"

#include "Editor.h"

namespace
{
	UTheatreInputSubsystem* GetInputSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UTheatreInputSubsystem>() : nullptr;
	}
}

void FTheatreCameraContextStack::ReregisterAll()
{
	UTheatreInputSubsystem* Sub = GetInputSubsystem();
	if (!Sub)
	{
		return;
	}

	// Unregister everything currently in the stack first (idempotent/no-op for anything not
	// actually registered), then register in stack order so InputProcessors ends up ordered
	// top-to-bottom — AddUnique appends, so registering Contexts[0] first makes it
	// InputProcessors[0], which FTheatreInputListener's fan-out loop checks first.
	for (const TSharedRef<ITheatreCameraInputContext>& Ctx : Contexts)
	{
		Sub->UnregisterInputProcessor(Ctx);
	}
	for (const TSharedRef<ITheatreCameraInputContext>& Ctx : Contexts)
	{
		Sub->RegisterInputProcessor(Ctx);
	}
}

void FTheatreCameraContextStack::Push(TSharedRef<ITheatreCameraInputContext> Ctx)
{
	if (Contexts.Num() > 0)
	{
		Contexts[0]->OnDeactivated();
	}

	Contexts.Insert(Ctx, 0);
	ReregisterAll();

	Ctx->OnActivated();
}

void FTheatreCameraContextStack::Pop()
{
	if (Contexts.Num() == 0)
	{
		return;
	}

	TSharedRef<ITheatreCameraInputContext> Popped = Contexts[0];
	Contexts.RemoveAt(0);
	ReregisterAll();

	Popped->OnDeactivated();

	if (Contexts.Num() > 0)
	{
		Contexts[0]->OnActivated();
	}
}

void FTheatreCameraContextStack::Reset(TSharedRef<ITheatreCameraInputContext> Root)
{
	if (Contexts.Num() > 0)
	{
		Contexts[0]->OnDeactivated();
	}

	if (UTheatreInputSubsystem* Sub = GetInputSubsystem())
	{
		for (const TSharedRef<ITheatreCameraInputContext>& Ctx : Contexts)
		{
			Sub->UnregisterInputProcessor(Ctx);
		}
	}
	Contexts.Empty();

	Contexts.Add(Root);
	ReregisterAll();

	Root->OnActivated();
}

TSharedPtr<ITheatreCameraInputContext> FTheatreCameraContextStack::Top() const
{
	return Contexts.Num() > 0 ? TSharedPtr<ITheatreCameraInputContext>(Contexts[0]) : nullptr;
}

void FTheatreCameraContextStack::Clear()
{
	if (Contexts.Num() > 0)
	{
		Contexts[0]->OnDeactivated();
	}

	if (UTheatreInputSubsystem* Sub = GetInputSubsystem())
	{
		for (const TSharedRef<ITheatreCameraInputContext>& Ctx : Contexts)
		{
			Sub->UnregisterInputProcessor(Ctx);
		}
	}
	Contexts.Empty();
}
