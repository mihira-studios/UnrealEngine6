// Copyright Mihira Visual Labs Pvt Ltd.

#include "CameraSensorDB.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogCameraSensorDB, Log, All);

namespace
{
	TOptional<FString> GetOptionalString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Field);
		if (!Value.IsValid() || Value->IsNull())
		{
			return TOptional<FString>();
		}
		FString Out;
		if (Value->TryGetString(Out))
		{
			return Out;
		}
		return TOptional<FString>();
	}

	TOptional<int32> GetOptionalInt(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Field);
		if (!Value.IsValid() || Value->IsNull())
		{
			return TOptional<int32>();
		}
		double Out = 0.0;
		if (Value->TryGetNumber(Out))
		{
			return static_cast<int32>(Out);
		}
		return TOptional<int32>();
	}
}

void FCameraSensorDB::Load()
{
	Bodies.Reset();

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LogCameraSensorDB, Warning, TEXT("CameraSensorDB: could not resolve the Theatre plugin -- catalog left empty."));
		return;
	}

	const FString JsonPath = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Content/Resources/CameraSensorDB.json"));
	if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*JsonPath))
	{
		// Expected when Task D's extraction script hasn't run yet in this checkout -- parallel-task
		// load order is not guaranteed. Degrade gracefully, not a crash/assert.
		UE_LOG(LogCameraSensorDB, Warning, TEXT("CameraSensorDB: %s not found -- catalog left empty."), *JsonPath);
		return;
	}

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *JsonPath))
	{
		UE_LOG(LogCameraSensorDB, Warning, TEXT("CameraSensorDB: failed to read %s -- catalog left empty."), *JsonPath);
		return;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogCameraSensorDB, Warning, TEXT("CameraSensorDB: %s is not valid JSON -- catalog left empty."), *JsonPath);
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* BodiesArray = nullptr;
	if (!Root->TryGetArrayField(TEXT("bodies"), BodiesArray) || !BodiesArray)
	{
		UE_LOG(LogCameraSensorDB, Warning, TEXT("CameraSensorDB: %s has no 'bodies' array -- catalog left empty."), *JsonPath);
		return;
	}

	for (const TSharedPtr<FJsonValue>& BodyValue : *BodiesArray)
	{
		const TSharedPtr<FJsonObject>* BodyObjPtr = nullptr;
		if (!BodyValue->TryGetObject(BodyObjPtr) || !BodyObjPtr)
		{
			continue;
		}
		const TSharedPtr<FJsonObject> BodyObj = *BodyObjPtr;

		FCameraBodyEntry Body;
		BodyObj->TryGetStringField(TEXT("id"), Body.Id);
		BodyObj->TryGetStringField(TEXT("manufacturer"), Body.Manufacturer);
		BodyObj->TryGetStringField(TEXT("model"), Body.Model);
		BodyObj->TryGetStringField(TEXT("sensorName"), Body.SensorName);
		BodyObj->TryGetNumberField(TEXT("maxSensorWidthMm"), Body.MaxSensorWidthMm);
		BodyObj->TryGetNumberField(TEXT("maxSensorHeightMm"), Body.MaxSensorHeightMm);
		BodyObj->TryGetStringField(TEXT("nativeAspectRatio"), Body.NativeAspectRatio);

		const TArray<TSharedPtr<FJsonValue>>* ModesArray = nullptr;
		if (BodyObj->TryGetArrayField(TEXT("modes"), ModesArray) && ModesArray)
		{
			for (const TSharedPtr<FJsonValue>& ModeValue : *ModesArray)
			{
				const TSharedPtr<FJsonObject>* ModeObjPtr = nullptr;
				if (!ModeValue->TryGetObject(ModeObjPtr) || !ModeObjPtr)
				{
					continue;
				}
				const TSharedPtr<FJsonObject> ModeObj = *ModeObjPtr;

				FCameraModeEntry Mode;
				ModeObj->TryGetStringField(TEXT("name"), Mode.Name);
				ModeObj->TryGetNumberField(TEXT("gateWidthMm"), Mode.GateWidthMm);
				ModeObj->TryGetNumberField(TEXT("gateHeightMm"), Mode.GateHeightMm);
				Mode.AspectRatio = GetOptionalString(ModeObj, TEXT("aspectRatio"));
				Mode.RecordingWidthPx = GetOptionalInt(ModeObj, TEXT("recordingWidthPx"));
				Mode.RecordingHeightPx = GetOptionalInt(ModeObj, TEXT("recordingHeightPx"));
				ModeObj->TryGetStringField(TEXT("provenance"), Mode.Provenance);

				const TArray<TSharedPtr<FJsonValue>>* CodecsArray = nullptr;
				if (ModeObj->TryGetArrayField(TEXT("codecs"), CodecsArray) && CodecsArray)
				{
					for (const TSharedPtr<FJsonValue>& CodecValue : *CodecsArray)
					{
						FString Codec;
						if (CodecValue->TryGetString(Codec))
						{
							Mode.Codecs.Add(Codec);
						}
					}
				}

				Body.Modes.Add(MoveTemp(Mode));
			}
		}

		Bodies.Add(MoveTemp(Body));
	}

	UE_LOG(LogCameraSensorDB, Log, TEXT("CameraSensorDB: loaded %d bodies from %s"), Bodies.Num(), *JsonPath);
}
