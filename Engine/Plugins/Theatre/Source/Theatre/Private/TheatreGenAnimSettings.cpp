// Copyright 2026 Mihira Visual Labs

#include "TheatreGenAnimSettings.h"

#include "HAL/IConsoleManager.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimSettings, Log, All);

namespace
{
	/**
	 * The only property types this settings class uses (float / bool / int32) - the same set
	 * UDeveloperSettings::ExportValuesToConsoleVariables special-cases for CVar export (DeveloperSettings.cpp).
	 * A generic FProperty::ExportTextItem_Direct route was deliberately NOT used here: its exact overload
	 * shape has moved across engine versions, and every field this settings class declares is one of these
	 * three primitive types, so a small explicit switch is both simpler and version-stable.
	 */
	FString DescribePropertyValue(const FProperty* Property, const UObject* Container)
	{
		if (const FFloatProperty* FloatProp = CastField<const FFloatProperty>(Property))
		{
			return FString::Printf(TEXT("%g"), FloatProp->GetPropertyValue_InContainer(Container));
		}
		if (const FBoolProperty* BoolProp = CastField<const FBoolProperty>(Property))
		{
			return BoolProp->GetPropertyValue_InContainer(Container) ? TEXT("true") : TEXT("false");
		}
		if (const FIntProperty* IntProp = CastField<const FIntProperty>(Property))
		{
			return FString::Printf(TEXT("%d"), IntProp->GetPropertyValue_InContainer(Container));
		}
		return TEXT("<unsupported property type>");
	}

	/** CVar->Set from a property's current value, at the given SetBy priority. False (logged) for a type
	 *  this settings class does not use. Mirrors the same three cases DescribePropertyValue reads. */
	bool SetCVarFromProperty(IConsoleVariable& CVar, const FProperty* Property, const UObject* Container, EConsoleVariableFlags SetBy)
	{
		if (const FFloatProperty* FloatProp = CastField<const FFloatProperty>(Property))
		{
			CVar.Set(FloatProp->GetPropertyValue_InContainer(Container), SetBy);
			return true;
		}
		if (const FBoolProperty* BoolProp = CastField<const FBoolProperty>(Property))
		{
			CVar.Set(static_cast<int32>(BoolProp->GetPropertyValue_InContainer(Container)), SetBy);
			return true;
		}
		if (const FIntProperty* IntProp = CastField<const FIntProperty>(Property))
		{
			CVar.Set(IntProp->GetPropertyValue_InContainer(Container), SetBy);
			return true;
		}
		return false;
	}
}

int32 UTheatreGenAnimSettings::ApplyToConsoleVariables()
{
	int32 NotFound = 0;
#if WITH_EDITOR
	for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
	{
		FProperty* Property = *It;
		if (!Property->HasMetaData(TEXT("ConsoleVariable")))
		{
			continue;
		}
		const FString CVarName = Property->GetMetaData(TEXT("ConsoleVariable"));
		if (CVarName.IsEmpty())
		{
			continue;
		}
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
		if (!CVar)
		{
			++NotFound;
			UE_LOG(LogTheatreGenAnimSettings, Error,
				TEXT("ApplyToConsoleVariables: %s names CVar %s, which was not found (module not loaded, or renamed)."),
				*Property->GetName(), *CVarName);
			continue;
		}
		const uint32 PriorSetBy = CVar->GetFlags() & ECVF_SetByMask;
		// UDeveloperSettings::ExportValuesToConsoleVariables only ever touches the single FProperty it is
		// handed (DeveloperSettings.cpp) - there is no "export everything" overload, so this class's own
		// ApplyToConsoleVariables is the loop that visits every migrated property. Safe to call unconditionally:
		// IConsoleVariable::Set at ECVF_SetByProjectSetting is a no-op against a CVar already set at a higher
		// priority (HAL/IConsoleManager.h's ECVF_SetByMask ordering) - that is the whole mechanism PF8/section 7.2
		// relies on for "an explicit session override wins".
		ExportValuesToConsoleVariables(Property);
		if (PriorSetBy > static_cast<uint32>(ECVF_SetByProjectSetting))
		{
			UE_LOG(LogTheatreGenAnimSettings, Warning,
				TEXT("ApplyToConsoleVariables: %s (%s) kept its own value %s - overridden this session (source=%s)."),
				*CVarName, *Property->GetName(), *CVar->GetString(),
				GetConsoleVariableSetByName(static_cast<EConsoleVariableFlags>(PriorSetBy)));
		}
		else
		{
			UE_LOG(LogTheatreGenAnimSettings, Log, TEXT("ApplyToConsoleVariables: %s (%s) = %s"),
				*CVarName, *Property->GetName(), *CVar->GetString());
		}
	}
#endif
	return NotFound;
}

int32 UTheatreGenAnimSettings::ReapplyAsConsoleOverride()
{
	int32 Applied = 0;
	for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
	{
		FProperty* Property = *It;
		if (!Property->HasMetaData(TEXT("ConsoleVariable")))
		{
			continue;
		}
		const FString CVarName = Property->GetMetaData(TEXT("ConsoleVariable"));
		if (CVarName.IsEmpty())
		{
			continue;
		}
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
		if (!CVar)
		{
			UE_LOG(LogTheatreGenAnimSettings, Error, TEXT("Settings.Reapply: CVar %s (property %s) not found."),
				*CVarName, *Property->GetName());
			continue;
		}
		if (SetCVarFromProperty(*CVar, Property, this, ECVF_SetByConsole))
		{
			++Applied;
			UE_LOG(LogTheatreGenAnimSettings, Log, TEXT("Settings.Reapply: %s (%s) forced to %s at ECVF_SetByConsole."),
				*CVarName, *Property->GetName(), *CVar->GetString());
		}
	}
	return Applied;
}

float UTheatreGenAnimSettings::GetEffectiveProximityWarnCm() const
{
	if (ProximityWarnCm >= 0.0f)
	{
		return ProximityWarnCm;
	}
	float EffectiveAgentRadiusCm = AgentRadiusCm;
	if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Nav.AgentRadiusCm")))
	{
		EffectiveAgentRadiusCm = CVar->GetFloat();
	}
	return 2.0f * EffectiveAgentRadiusCm;
}

void UTheatreGenAnimSettings::DumpToLog(const FString& Context) const
{
	UE_LOG(LogTheatreGenAnimSettings, Log, TEXT("=== Theatre GenAnim settings dump (%s) ==="), *Context);
	for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
	{
		FProperty* Property = *It;
		if (!Property->HasMetaData(TEXT("ConsoleVariable")))
		{
			continue;
		}
		const FString CVarName = Property->GetMetaData(TEXT("ConsoleVariable"));
		if (CVarName.IsEmpty())
		{
			continue;
		}
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
		if (!CVar)
		{
			UE_LOG(LogTheatreGenAnimSettings, Warning, TEXT("  %-42s NOT FOUND"), *CVarName);
			continue;
		}
		const FString SettingValueStr = DescribePropertyValue(Property, this);
		const uint32 SetBy = CVar->GetFlags() & ECVF_SetByMask;
		FString Source;
		if (SetBy == static_cast<uint32>(ECVF_SetByProjectSetting))
		{
			Source = TEXT("setting");
		}
		else if (SetBy == static_cast<uint32>(ECVF_SetByConstructor))
		{
			Source = TEXT("default");
		}
		else
		{
			Source = FString::Printf(TEXT("override(%s)"), GetConsoleVariableSetByName(static_cast<EConsoleVariableFlags>(SetBy)));
		}
		UE_LOG(LogTheatreGenAnimSettings, Log, TEXT("  %-42s effective=%-16s setting=%-16s source=%s"),
			*CVarName, *CVar->GetString(), *SettingValueStr, *Source);
	}
}

#if WITH_EDITOR
void UTheatreGenAnimSettings::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);

	FProperty* Property = Event.Property;
	if (!Property || !Property->HasMetaData(TEXT("ConsoleVariable")))
	{
		return;
	}
	const FString CVarName = Property->GetMetaData(TEXT("ConsoleVariable"));
	if (CVarName.IsEmpty())
	{
		return;
	}
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
	const uint32 PriorSetBy = CVar ? (CVar->GetFlags() & ECVF_SetByMask) : 0;

	ExportValuesToConsoleVariables(Property);

	if (CVar && PriorSetBy > static_cast<uint32>(ECVF_SetByProjectSetting))
	{
		UE_LOG(LogTheatreGenAnimSettings, Warning,
			TEXT("%s is overridden this session (%s); the new setting applies after restart or Theatre.GenAnim.Settings.Reapply."),
			*CVarName, GetConsoleVariableSetByName(static_cast<EConsoleVariableFlags>(PriorSetBy)));
	}
}
#endif
