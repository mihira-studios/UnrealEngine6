// Copyright Mihira Visual Labs Pvt Ltd.

#include "CameraConsolePersistence.h"

#include "CameraConsoleState.h"
#include "CineCameraComponent.h"
#include "Dom/JsonObject.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Editor.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreConsolePersistence, Log, All);

namespace CameraConsolePersistence
{
namespace
{
	const TCHAR* CameraConsoleAttr = TEXT("theatre:cameraConsole");
	const TCHAR* ConfigSection = TEXT("TheatreCameraConsole");
	const TCHAR* ConfigKey = TEXT("OperatorSettings");

	const TPair<EDeliveryAspectPreset, const TCHAR*> AspectNames[] = {
		{ EDeliveryAspectPreset::Aspect_16x9, TEXT("16x9") },
		{ EDeliveryAspectPreset::Aspect_239x1, TEXT("2.39x1") },
		{ EDeliveryAspectPreset::Aspect_185x1, TEXT("1.85x1") },
		{ EDeliveryAspectPreset::Aspect_17x9, TEXT("17x9") },
		{ EDeliveryAspectPreset::Aspect_2x1, TEXT("2x1") },
		{ EDeliveryAspectPreset::Aspect_4x3, TEXT("4x3") },
		{ EDeliveryAspectPreset::Aspect_1x1, TEXT("1x1") },
	};

	const TPair<ELogicalParam, const TCHAR*> AxisNames[] = {
		{ ELogicalParam::Pan, TEXT("pan") },
		{ ELogicalParam::Tilt, TEXT("tilt") },
		{ ELogicalParam::Roll, TEXT("roll") },
		{ ELogicalParam::Dolly, TEXT("dolly") },
		{ ELogicalParam::Truck, TEXT("truck") },
		{ ELogicalParam::Pedestal, TEXT("pedestal") },
	};

	bool NearlyEqualRel(float A, float B)
	{
		return FMath::IsNearlyEqual(A, B, 1e-4f * FMath::Max(1.f, FMath::Abs(A)));
	}

	FString Serialize(const TSharedRef<FJsonObject>& Obj)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Obj, Writer);
		return Out;
	}

	TSharedPtr<FJsonObject> Parse(const FString& Json)
	{
		TSharedPtr<FJsonObject> Obj;
		if (Json.IsEmpty() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Obj))
		{
			return nullptr;
		}
		return Obj;
	}

	TArray<TSharedPtr<FJsonValue>> ColorToJson(const FLinearColor& C)
	{
		return { MakeShared<FJsonValueNumber>(C.R), MakeShared<FJsonValueNumber>(C.G),
			MakeShared<FJsonValueNumber>(C.B), MakeShared<FJsonValueNumber>(C.A) };
	}

	void ReadColor(const FJsonObject& Obj, const TCHAR* Field, FLinearColor& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (Obj.TryGetArrayField(Field, Arr) && Arr->Num() == 4)
		{
			Out = FLinearColor((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber(), (*Arr)[3]->AsNumber());
		}
	}

	void ReadFloat(const FJsonObject& Obj, const TCHAR* Field, float& Out)
	{
		double V = 0.0;
		if (Obj.TryGetNumberField(Field, V))
		{
			Out = static_cast<float>(V);
		}
	}

	void ReadBool(const FJsonObject& Obj, const TCHAR* Field, bool& Out)
	{
		bool V = false;
		if (Obj.TryGetBoolField(Field, V))
		{
			Out = V;
		}
	}

	void ReadString(const FJsonObject& Obj, const TCHAR* Field, FString& Out)
	{
		FString V;
		if (Obj.TryGetStringField(Field, V))
		{
			Out = V;
		}
	}

	void ReadName(const FJsonObject& Obj, const TCHAR* Field, FName& Out)
	{
		FString V;
		if (Obj.TryGetStringField(Field, V) && !V.IsEmpty())
		{
			Out = FName(*V);
		}
	}

	/** Runs a dispatch write with the stage actor deaf to the resulting USD notices, as AUsdStageActor's own
	 *  write-back does: re-reading the camera prim would snap the live camera (its pose in Shot Design, a lens
	 *  value still being dialled) back to USD. */
	FString DispatchBlocked(AUsdStageActor& StageActor, const FString& Cmd, const TArray<FPythonArg>& Args, const TMap<FString, FPythonArg>& KeyArgs)
	{
		FScopedBlockNoticeListening BlockNotices(&StageActor);
		return UTheatreStatics::TheatreExecutePythonCmd(Cmd, Args, KeyArgs);
	}
}

FLensValues FLensValues::Capture(const UCineCameraComponent& Cine)
{
	FLensValues V;
	V.FocalLengthMm = Cine.CurrentFocalLength;
	V.FStop = Cine.CurrentAperture;
	// ManualFocusDistance, not CurrentFocusDistance: the latter is only computed in UpdateCameraLens(), which never
	// runs for a console-piloted camera (see FCameraCaptureWorker::SampleCamera).
	V.FocusDistanceCm = Cine.FocusSettings.ManualFocusDistance;
	V.SensorWidthMm = Cine.Filmback.SensorWidth;
	V.SensorHeightMm = Cine.Filmback.SensorHeight;
	return V;
}

bool FLensValues::NearlyEquals(const FLensValues& Other) const
{
	return NearlyEqualRel(FocalLengthMm, Other.FocalLengthMm)
		&& NearlyEqualRel(FStop, Other.FStop)
		&& NearlyEqualRel(FocusDistanceCm, Other.FocusDistanceCm)
		&& NearlyEqualRel(SensorWidthMm, Other.SensorWidthMm)
		&& NearlyEqualRel(SensorHeightMm, Other.SensorHeightMm);
}

TMap<FString, float> FLensValues::DiffAsIntrinsics(const FLensValues& Base, bool bSkipFocus) const
{
	TMap<FString, float> Out;
	if (!NearlyEqualRel(FocalLengthMm, Base.FocalLengthMm)) Out.Add(TEXT("focal_mm"), FocalLengthMm);
	if (!NearlyEqualRel(FStop, Base.FStop)) Out.Add(TEXT("f_stop"), FStop);
	// A non-positive focus is never a value to keep (USD-resync stomp; see LastKnownGoodManualFocusDistanceCm).
	if (!bSkipFocus && FocusDistanceCm > 0.f && !NearlyEqualRel(FocusDistanceCm, Base.FocusDistanceCm)) Out.Add(TEXT("focus_distance_cm"), FocusDistanceCm);
	if (!NearlyEqualRel(SensorWidthMm, Base.SensorWidthMm)) Out.Add(TEXT("horizontal_aperture_mm"), SensorWidthMm);
	if (!NearlyEqualRel(SensorHeightMm, Base.SensorHeightMm)) Out.Add(TEXT("vertical_aperture_mm"), SensorHeightMm);
	return Out;
}

FString CameraSettingsToJson(const FCameraConsoleState& State)
{
	const TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetNumberField(TEXT("version"), 1);

	Obj->SetStringField(TEXT("focusMode"), State.FocusMode == EConsoleFocusMode::Tracking ? TEXT("Tracking") : TEXT("Manual"));
	Obj->SetBoolField(TEXT("focusLocked"), State.bFocusLocked);
	Obj->SetBoolField(TEXT("lookLocked"), State.bLookLocked);
	Obj->SetBoolField(TEXT("followEnabled"), State.bFollowEnabled);
	Obj->SetStringField(TEXT("trackingTarget"), State.TrackingTargetPrimPath);
	Obj->SetNumberField(TEXT("lookOffsetRightCm"), State.LookLockOffsetRightCm);
	Obj->SetNumberField(TEXT("lookOffsetUpCm"), State.LookLockOffsetUpCm);

	TArray<TSharedPtr<FJsonValue>> Aspects;
	for (const EDeliveryAspectPreset Aspect : State.SelectedDeliveryAspects)
	{
		for (const TPair<EDeliveryAspectPreset, const TCHAR*>& Name : AspectNames)
		{
			if (Name.Key == Aspect)
			{
				Aspects.Add(MakeShared<FJsonValueString>(Name.Value));
			}
		}
	}
	Obj->SetArrayField(TEXT("deliveryAspects"), Aspects);
	Obj->SetNumberField(TEXT("activeDeliveryAspect"), State.ActiveDeliveryAspectIndex);

	const TSharedRef<FJsonObject> Guides = MakeShared<FJsonObject>();
	Guides->SetBoolField(TEXT("thirds"), State.bGuideThirds);
	Guides->SetBoolField(TEXT("phi"), State.bGuidePhi);
	Guides->SetBoolField(TEXT("centralCross"), State.bGuideCentralCross);
	Guides->SetBoolField(TEXT("horizonLevel"), State.bGuideHorizonLevel);
	Guides->SetBoolField(TEXT("actionSafe"), State.bActionSafe);
	Guides->SetBoolField(TEXT("titleSafe"), State.bTitleSafe);
	Obj->SetObjectField(TEXT("guides"), Guides);
	Obj->SetBoolField(TEXT("letterbox"), State.bLetterbox);
	Obj->SetBoolField(TEXT("aspectFill"), State.bAspectRatioFill);
	Obj->SetBoolField(TEXT("finderHud"), State.bFinderHudEnabled);

	Obj->SetStringField(TEXT("shotType"), State.SelectedShotType.ToString());
	TArray<FName> Locked = State.LockedBindings.Array();
	Locked.Sort(FNameLexicalLess());
	TArray<TSharedPtr<FJsonValue>> LockedJson;
	for (const FName& Binding : Locked)
	{
		LockedJson.Add(MakeShared<FJsonValueString>(Binding.ToString()));
	}
	Obj->SetArrayField(TEXT("lockedBindings"), LockedJson);

	Obj->SetStringField(TEXT("body"), State.SelectedBodyId);
	Obj->SetStringField(TEXT("sensorMode"), State.SelectedSensorModeName);

	const TSharedRef<FJsonObject> Shake = MakeShared<FJsonObject>();
	Shake->SetBoolField(TEXT("enabled"), State.bCameraShakeEnabled);
	Shake->SetStringField(TEXT("preset"), State.SelectedCameraShakePresetId.ToString());
	Shake->SetNumberField(TEXT("intensity"), State.CameraShakeIntensity);
	Obj->SetObjectField(TEXT("shake"), Shake);

	return Serialize(Obj);
}

void ApplyCameraSettingsJson(FCameraConsoleState& State, const FString& Json)
{
	const TSharedPtr<FJsonObject> Obj = Parse(Json);
	if (!Obj.IsValid())
	{
		if (!Json.IsEmpty())
		{
			UE_LOG(LogTheatreConsolePersistence, Warning, TEXT("Ignoring unreadable camera console settings: %s"), *Json);
		}
		return;
	}

	FString FocusMode;
	if (Obj->TryGetStringField(TEXT("focusMode"), FocusMode))
	{
		State.FocusMode = FocusMode == TEXT("Tracking") ? EConsoleFocusMode::Tracking : EConsoleFocusMode::Manual;
	}
	ReadBool(*Obj, TEXT("focusLocked"), State.bFocusLocked);
	ReadBool(*Obj, TEXT("lookLocked"), State.bLookLocked);
	ReadBool(*Obj, TEXT("followEnabled"), State.bFollowEnabled);
	ReadString(*Obj, TEXT("trackingTarget"), State.TrackingTargetPrimPath);
	ReadFloat(*Obj, TEXT("lookOffsetRightCm"), State.LookLockOffsetRightCm);
	ReadFloat(*Obj, TEXT("lookOffsetUpCm"), State.LookLockOffsetUpCm);

	const TArray<TSharedPtr<FJsonValue>>* Aspects = nullptr;
	if (Obj->TryGetArrayField(TEXT("deliveryAspects"), Aspects))
	{
		State.SelectedDeliveryAspects.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *Aspects)
		{
			for (const TPair<EDeliveryAspectPreset, const TCHAR*>& Name : AspectNames)
			{
				if (Value->AsString() == Name.Value)
				{
					State.SelectedDeliveryAspects.Add(Name.Key);
				}
			}
		}
	}
	int32 ActiveAspect = 0;
	if (Obj->TryGetNumberField(TEXT("activeDeliveryAspect"), ActiveAspect))
	{
		State.ActiveDeliveryAspectIndex = FMath::Clamp(ActiveAspect, 0, FMath::Max(0, State.SelectedDeliveryAspects.Num() - 1));
	}

	const TSharedPtr<FJsonObject>* Guides = nullptr;
	if (Obj->TryGetObjectField(TEXT("guides"), Guides))
	{
		ReadBool(**Guides, TEXT("thirds"), State.bGuideThirds);
		ReadBool(**Guides, TEXT("phi"), State.bGuidePhi);
		ReadBool(**Guides, TEXT("centralCross"), State.bGuideCentralCross);
		ReadBool(**Guides, TEXT("horizonLevel"), State.bGuideHorizonLevel);
		ReadBool(**Guides, TEXT("actionSafe"), State.bActionSafe);
		ReadBool(**Guides, TEXT("titleSafe"), State.bTitleSafe);
	}
	ReadBool(*Obj, TEXT("letterbox"), State.bLetterbox);
	ReadBool(*Obj, TEXT("aspectFill"), State.bAspectRatioFill);
	ReadBool(*Obj, TEXT("finderHud"), State.bFinderHudEnabled);

	ReadName(*Obj, TEXT("shotType"), State.SelectedShotType);
	const TArray<TSharedPtr<FJsonValue>>* Locked = nullptr;
	if (Obj->TryGetArrayField(TEXT("lockedBindings"), Locked))
	{
		State.LockedBindings.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *Locked)
		{
			State.LockedBindings.Add(FName(*Value->AsString()));
		}
	}

	ReadString(*Obj, TEXT("body"), State.SelectedBodyId);
	ReadString(*Obj, TEXT("sensorMode"), State.SelectedSensorModeName);

	const TSharedPtr<FJsonObject>* Shake = nullptr;
	if (Obj->TryGetObjectField(TEXT("shake"), Shake))
	{
		ReadBool(**Shake, TEXT("enabled"), State.bCameraShakeEnabled);
		ReadName(**Shake, TEXT("preset"), State.SelectedCameraShakePresetId);
		ReadFloat(**Shake, TEXT("intensity"), State.CameraShakeIntensity);
	}
}

FString OperatorSettingsToJson(const FCameraConsoleState& State)
{
	const TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetNumberField(TEXT("version"), 1);

	Obj->SetNumberField(TEXT("movementSpeed"), State.MovementSpeedMultiplier);
	Obj->SetNumberField(TEXT("rotationSpeed"), State.RotationSpeedMultiplier);
	Obj->SetNumberField(TEXT("focusSpeed"), State.FocusSpeedMultiplier);
	Obj->SetBoolField(TEXT("localMovement"), State.bLocalMovement);
	Obj->SetBoolField(TEXT("smoothTranslation"), State.bSmoothTranslation);
	Obj->SetBoolField(TEXT("smoothRotation"), State.bSmoothRotation);
	Obj->SetNumberField(TEXT("translationDamping"), State.TranslationDampingSpeed);
	Obj->SetNumberField(TEXT("rotationDamping"), State.RotationDampingSpeed);
	Obj->SetBoolField(TEXT("smoothFocus"), State.bSmoothFocus);
	Obj->SetNumberField(TEXT("focusDamping"), State.FocusDampingSpeed);
	Obj->SetNumberField(TEXT("leftStickDeadZone"), State.LeftStickDeadZone);
	Obj->SetNumberField(TEXT("rightStickDeadZone"), State.RightStickDeadZone);
	Obj->SetNumberField(TEXT("followSmoothing"), State.FollowSmoothingSpeed);
	Obj->SetNumberField(TEXT("lookLockSmoothing"), State.LookLockSmoothingSpeed);

	const TSharedRef<FJsonObject> Limits = MakeShared<FJsonObject>();
	for (const TPair<ELogicalParam, const TCHAR*>& Axis : AxisNames)
	{
		if (const FConsoleAxisLimit* Limit = State.AxisLimits.Find(Axis.Key))
		{
			const TSharedRef<FJsonObject> L = MakeShared<FJsonObject>();
			L->SetBoolField(TEXT("enabled"), Limit->bEnabled);
			L->SetNumberField(TEXT("min"), Limit->Min);
			L->SetNumberField(TEXT("max"), Limit->Max);
			Limits->SetObjectField(Axis.Value, L);
		}
	}
	Obj->SetObjectField(TEXT("axisLimits"), Limits);

	Obj->SetNumberField(TEXT("overlayOpacity"), State.OverlayLookOpacity);
	Obj->SetNumberField(TEXT("overlayWeight"), State.OverlayLookWeight);
	Obj->SetArrayField(TEXT("overlayColor"), ColorToJson(State.OverlayLookColor));
	Obj->SetNumberField(TEXT("aspectOpacity"), State.AspectRatioOpacity);
	Obj->SetNumberField(TEXT("aspectWeight"), State.AspectRatioWeight);
	Obj->SetArrayField(TEXT("aspectColor"), ColorToJson(State.AspectRatioColor));
	Obj->SetNumberField(TEXT("aspectFillOpacity"), State.AspectRatioFillOpacity);
	Obj->SetBoolField(TEXT("asymmetricHyperfocal"), State.bUseAsymmetricHyperfocalFormula);

	return Serialize(Obj);
}

void ApplyOperatorSettingsJson(FCameraConsoleState& State, const FString& Json)
{
	const TSharedPtr<FJsonObject> Obj = Parse(Json);
	if (!Obj.IsValid())
	{
		return;
	}

	ReadFloat(*Obj, TEXT("movementSpeed"), State.MovementSpeedMultiplier);
	ReadFloat(*Obj, TEXT("rotationSpeed"), State.RotationSpeedMultiplier);
	ReadFloat(*Obj, TEXT("focusSpeed"), State.FocusSpeedMultiplier);
	ReadBool(*Obj, TEXT("localMovement"), State.bLocalMovement);
	ReadBool(*Obj, TEXT("smoothTranslation"), State.bSmoothTranslation);
	ReadBool(*Obj, TEXT("smoothRotation"), State.bSmoothRotation);
	ReadFloat(*Obj, TEXT("translationDamping"), State.TranslationDampingSpeed);
	ReadFloat(*Obj, TEXT("rotationDamping"), State.RotationDampingSpeed);
	ReadBool(*Obj, TEXT("smoothFocus"), State.bSmoothFocus);
	ReadFloat(*Obj, TEXT("focusDamping"), State.FocusDampingSpeed);
	ReadFloat(*Obj, TEXT("leftStickDeadZone"), State.LeftStickDeadZone);
	ReadFloat(*Obj, TEXT("rightStickDeadZone"), State.RightStickDeadZone);
	ReadFloat(*Obj, TEXT("followSmoothing"), State.FollowSmoothingSpeed);
	ReadFloat(*Obj, TEXT("lookLockSmoothing"), State.LookLockSmoothingSpeed);

	const TSharedPtr<FJsonObject>* Limits = nullptr;
	if (Obj->TryGetObjectField(TEXT("axisLimits"), Limits))
	{
		for (const TPair<ELogicalParam, const TCHAR*>& Axis : AxisNames)
		{
			const TSharedPtr<FJsonObject>* L = nullptr;
			if ((*Limits)->TryGetObjectField(Axis.Value, L))
			{
				FConsoleAxisLimit& Limit = State.AxisLimits.FindOrAdd(Axis.Key);
				ReadBool(**L, TEXT("enabled"), Limit.bEnabled);
				ReadFloat(**L, TEXT("min"), Limit.Min);
				ReadFloat(**L, TEXT("max"), Limit.Max);
			}
		}
	}

	ReadFloat(*Obj, TEXT("overlayOpacity"), State.OverlayLookOpacity);
	ReadFloat(*Obj, TEXT("overlayWeight"), State.OverlayLookWeight);
	ReadColor(*Obj, TEXT("overlayColor"), State.OverlayLookColor);
	ReadFloat(*Obj, TEXT("aspectOpacity"), State.AspectRatioOpacity);
	ReadFloat(*Obj, TEXT("aspectWeight"), State.AspectRatioWeight);
	ReadColor(*Obj, TEXT("aspectColor"), State.AspectRatioColor);
	ReadFloat(*Obj, TEXT("aspectFillOpacity"), State.AspectRatioFillOpacity);
	ReadBool(*Obj, TEXT("asymmetricHyperfocal"), State.bUseAsymmetricHyperfocalFormula);
}

FString LoadOperatorSettings()
{
	FString Json;
	if (GConfig)
	{
		GConfig->GetString(ConfigSection, ConfigKey, Json, GEditorPerProjectIni);
	}
	return Json;
}

void SaveOperatorSettings(const FString& Json)
{
	if (GConfig)
	{
		GConfig->SetString(ConfigSection, ConfigKey, *Json, GEditorPerProjectIni);
		GConfig->Flush(/*bRemoveFromCache*/ false, GEditorPerProjectIni);
	}
}

FString ReadCameraSettings(AUsdStageActor& StageActor, const FString& PrimPath)
{
	const UE::FUsdStage& Stage = StageActor.GetUsdStage();
	if (!Stage)
	{
		return FString();
	}
	const UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*PrimPath));
	FString Json;
	if (!Prim || !UsdUtils::GetAuthoredAttributeValue<FString>(Prim, CameraConsoleAttr, Json))
	{
		return FString();
	}
	return Json;
}

bool WriteCameraSettings(AUsdStageActor& StageActor, const FString& PrimPath, const FString& Json)
{
	const FString StagePath = StageActor.GetUsdStage() ? StageActor.GetUsdStage().GetRootLayer().GetRealPath() : FString();
	if (StagePath.IsEmpty())
	{
		return false;
	}
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(PrimPath));
	Args.Add(FPythonArg::From(Json));
	const FString Result = DispatchBlocked(StageActor, TEXT("set_camera_console_settings"), Args, TMap<FString, FPythonArg>());
	if (Result.IsEmpty())
	{
		UE_LOG(LogTheatreConsolePersistence, Warning, TEXT("Could not save the Camera Console settings of %s."), *PrimPath);
		return false;
	}
	UE_LOG(LogTheatreConsolePersistence, Verbose, TEXT("Saved the Camera Console settings of %s."), *PrimPath);
	return true;
}

bool WriteLens(AUsdStageActor& StageActor, const FString& PrimPath, const TMap<FString, float>& Intrinsics)
{
	if (Intrinsics.IsEmpty())
	{
		return true;
	}
	const FString StagePath = StageActor.GetUsdStage() ? StageActor.GetUsdStage().GetRootLayer().GetRealPath() : FString();
	if (StagePath.IsEmpty())
	{
		return false;
	}

	// Dispatched directly, not through FTheatreUsdStageVm::RequestSetCameraIntrinsics: inside a VM broadcast the
	// store defers the call, which would run it after the notice block below is gone.
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(PrimPath));
	TMap<FString, FPythonArg> KeyArgs;
	for (const TPair<FString, float>& Pair : Intrinsics)
	{
		KeyArgs.Add(Pair.Key, FPythonArg::From(Pair.Value));
	}
	const bool bOk = !DispatchBlocked(StageActor, TEXT("set_camera_intrinsics"), Args, KeyArgs).IsEmpty();

	// The session's remembered focus (UTheatreShots::FixUpDegenerateCameraFocusDistances' fallback) follows the
	// saved one, so a later sweep can never put back an older value.
	if (bOk && Intrinsics.Contains(TEXT("focus_distance_cm")))
	{
		if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
		{
			Timeline->RememberManualFocusDistance(PrimPath, Intrinsics[TEXT("focus_distance_cm")]);
		}
	}

	TArray<FString> Parts;
	for (const TPair<FString, float>& Pair : Intrinsics)
	{
		Parts.Add(FString::Printf(TEXT("%s=%.3f"), *Pair.Key, Pair.Value));
	}
	const FString EditTarget = StageActor.GetUsdStage() ? StageActor.GetUsdStage().GetEditTarget().GetRealPath() : FString();
	if (bOk)
	{
		UE_LOG(LogTheatreConsolePersistence, Display, TEXT("Saved lens of %s (%s) to %s."), *PrimPath, *FString::Join(Parts, TEXT(", ")), *FPaths::GetCleanFilename(EditTarget));
	}
	else
	{
		UE_LOG(LogTheatreConsolePersistence, Warning, TEXT("Could not save lens of %s (%s)."), *PrimPath, *FString::Join(Parts, TEXT(", ")));
	}
	return bOk;
}
}
