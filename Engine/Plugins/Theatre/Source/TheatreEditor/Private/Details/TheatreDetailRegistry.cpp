// Copyright Mihira Visual Labs Pvt Ltd.

#include "Details/TheatreDetailRegistry.h"

#include "Details/TheatreDetailsContext.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/LocalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyLightComponent.h"
#include "TheatreSky.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"
#include "Widgets/SWindow.h"
#include "USDStageActor.h"
#include "USDMemory.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdLux/shadowAPI.h"
#include "USDIncludesEnd.h"
#include "Components/SpotLightComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Scene.h"
#include "GameFramework/Actor.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "TheatreDetails"

void FTheatreDetailRegistry::Register(UStruct* Type, TArray<FTheatreDetailProperty>&& Properties)
{
	if (!Type)
	{
		return;
	}

	TArray<TSharedRef<FTheatreDetailProperty>>& Rows = RowsByType.FindOrAdd(Type);
	Rows.Reserve(Rows.Num() + Properties.Num());

	for (FTheatreDetailProperty& Property : Properties)
	{
		Rows.Add(MakeShared<FTheatreDetailProperty>(MoveTemp(Property)));
	}
}

void FTheatreDetailRegistry::CollectFor(UStruct* Type, TArray<const FTheatreDetailProperty*>& OutRows) const
{
	OutRows.Reset();

	if (!Type)
	{
		return;
	}

	// Collect derived-first, then reverse, so the base-most rows are drawn at the top - transform
	// above light, rather than a light's cone angles above the transform it is positioned by.
	TArray<UStruct*> Chain;
	for (UStruct* Current = Type; Current; Current = Current->GetSuperStruct())
	{
		Chain.Add(Current);
	}

	for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
	{
		if (const TArray<TSharedRef<FTheatreDetailProperty>>* Rows = RowsByType.Find(Chain[Index]))
		{
			for (const TSharedRef<FTheatreDetailProperty>& Row : *Rows)
			{
				OutRows.Add(&Row.Get());
			}
		}
	}
}

namespace TheatreDetailRows
{
	enum class ETransformChannel : uint8
	{
		Location,
		Rotation,
		Scale
	};

	float GetTransformAxis(const AActor& Actor, ETransformChannel Channel, int32 Axis)
	{
		switch (Channel)
		{
			case ETransformChannel::Rotation:
			{
				const FRotator Rotation = Actor.GetActorRotation();
				return static_cast<float>(Axis == 0 ? Rotation.Roll : (Axis == 1 ? Rotation.Pitch : Rotation.Yaw));
			}
			case ETransformChannel::Scale:
				return static_cast<float>(Actor.GetActorScale3D()[Axis]);
			default:
				return static_cast<float>(Actor.GetActorLocation()[Axis]);
		}
	}

	void SetTransformAxis(AActor& Actor, ETransformChannel Channel, int32 Axis, float Value)
	{
		switch (Channel)
		{
			case ETransformChannel::Rotation:
			{
				FRotator Rotation = Actor.GetActorRotation();
				(Axis == 0 ? Rotation.Roll : (Axis == 1 ? Rotation.Pitch : Rotation.Yaw)) = Value;
				Actor.SetActorRotation(Rotation);
				break;
			}
			case ETransformChannel::Scale:
			{
				FVector Scale = Actor.GetActorScale3D();
				Scale[Axis] = Value;
				Actor.SetActorScale3D(Scale);
				break;
			}
			default:
			{
				FVector Location = Actor.GetActorLocation();
				Location[Axis] = Value;
				Actor.SetActorLocation(Location);
				break;
			}
		}
	}

	/**
	 * Publishes a transform edit the same way the gizmo does when a manipulation stops.
	 *
	 * The setters only touch the UE side. AUsdStageActor writes the prim back out from
	 * FCoreUObjectDelegates::OnObjectPropertyChanged, so without this broadcast the edit never
	 * reaches USD and is lost on the next stage load. The write is whole-transform, so one
	 * broadcast carries location, rotation and scale regardless of which channel is named.
	 */
	void NotifyTransformChanged(AActor* Actor, ETransformChannel Channel)
	{
		if (!Actor)
		{
			return;
		}

		FName PropertyName;
		switch (Channel)
		{
			case ETransformChannel::Rotation:
				PropertyName = USceneComponent::GetRelativeRotationPropertyName();
				break;
			case ETransformChannel::Scale:
				PropertyName = USceneComponent::GetRelativeScale3DPropertyName();
				break;
			default:
				PropertyName = USceneComponent::GetRelativeLocationPropertyName();
				break;
		}

		if (FProperty* TransformProperty = USceneComponent::StaticClass()->FindPropertyByName(PropertyName))
		{
			FPropertyChangedEvent PropertyChangedEvent(TransformProperty, EPropertyChangeType::ValueSet);
			FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Actor, PropertyChangedEvent);
		}

		Actor->PostEditMove(true);
	}

	FTheatreDetailProperty MakeTransformRow(
		FName Id, FText Label, ETheatreDetailRow RowKind, ETransformChannel Channel, FText TransactionName)
	{
		FTheatreDetailProperty Row;
		Row.Id = Id;
		Row.Label = MoveTemp(Label);
		Row.Group = TEXT("TRANSFORM");
		Row.Row = RowKind;
		Row.TransactionName = MoveTemp(TransactionName);

		Row.ReadChannel = [Channel](const FResolvedSubject& Subject, int32 Axis, float& OutValue)
		{
			const AActor* Actor = FTheatreDetailsContext::TransformActorFor(Subject);
			if (!Actor)
			{
				return false;
			}

			OutValue = GetTransformAxis(*Actor, Channel, Axis);
			return true;
		};

		Row.WriteChannel = [Channel](const FResolvedSubject& Subject, int32 Axis, float Value)
		{
			if (AActor* Actor = FTheatreDetailsContext::TransformActorFor(Subject))
			{
				SetTransformAxis(*Actor, Channel, Axis, Value);
			}
		};

		Row.GetUndoTarget = [](const FResolvedSubject& Subject) -> UObject*
		{
			return FTheatreDetailsContext::TransformActorFor(Subject);
		};

		Row.PostWrite = [Channel](const FResolvedSubject& Subject)
		{
			NotifyTransformChanged(FTheatreDetailsContext::TransformActorFor(Subject), Channel);
		};

		return Row;
	}

	/**
	 * Announces a component-property edit so AUsdStageActor authors it back out to USD.
	 *
	 * The broadcast must name the COMPONENT. AUsdStageActor::OnObjectPropertyChanged drops
	 * actor-level events for everything except transform changes, so an actor-shaped broadcast -
	 * which is what the transform rows above deliberately send - would silently write nothing here.
	 */
	void NotifyComponentPropertyChanged(UObject* Component, UClass* OwnerClass, FName PropertyName)
	{
		if (!Component || !OwnerClass)
		{
			return;
		}

		if (FProperty* ChangedProperty = OwnerClass->FindPropertyByName(PropertyName))
		{
			FPropertyChangedEvent PropertyChangedEvent(ChangedProperty, EPropertyChangeType::ValueSet);
			FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Component, PropertyChangedEvent);
		}
	}

	/**
	 * A numeric row's bounds, read off the property being edited.
	 *
	 * Every one of these values is already declared on the UPROPERTY. Transcribing them here by hand
	 * is how a row ends up capped somewhere the engine never asked for, so rows take these from the
	 * property and only state a range of their own when they deliberately want a different one.
	 *
	 * The rules mirror the engine's own reader (FMathStructCustomization::ExtractNumericMetadata):
	 * UIMin/UIMax fall back to ClampMin/ClampMax when absent, the slider is then narrowed by the
	 * clamps, and anything the property does not declare stays unset rather than defaulting.
	 */
#if WITH_METADATA
	FTheatreDetailRange PropertyRange(const UStruct* Owner, FName PropertyName)
	{
		FTheatreDetailRange Range;

		const FProperty* Property = Owner ? Owner->FindPropertyByName(PropertyName) : nullptr;
		if (!Property)
		{
			return Range;
		}

		static const FName ClampMinKey(TEXT("ClampMin"));
		static const FName ClampMaxKey(TEXT("ClampMax"));
		static const FName UIMinKey(TEXT("UIMin"));
		static const FName UIMaxKey(TEXT("UIMax"));
		static const FName SliderExponentKey(TEXT("SliderExponent"));

		if (Property->HasMetaData(ClampMinKey))
		{
			Range.ClampMin = Property->GetFloatMetaData(ClampMinKey);
		}
		if (Property->HasMetaData(ClampMaxKey))
		{
			Range.ClampMax = Property->GetFloatMetaData(ClampMaxKey);
		}

		// A property that clamps but states no UI bound wants its slider to span the clamp; where it
		// states both, the slider cannot run past the clamp.
		if (Property->HasMetaData(UIMinKey))
		{
			const float UIMin = Property->GetFloatMetaData(UIMinKey);
			Range.UIMin = Range.ClampMin.IsSet() ? FMath::Max(UIMin, Range.ClampMin.GetValue()) : UIMin;
		}
		else
		{
			Range.UIMin = Range.ClampMin;
		}

		if (Property->HasMetaData(UIMaxKey))
		{
			const float UIMax = Property->GetFloatMetaData(UIMaxKey);
			Range.UIMax = Range.ClampMax.IsSet() ? FMath::Min(UIMax, Range.ClampMax.GetValue()) : UIMax;
		}
		else
		{
			Range.UIMax = Range.ClampMax;
		}

		if (Property->HasMetaData(SliderExponentKey))
		{
			Range.SliderExponent = Property->GetFloatMetaData(SliderExponentKey);
		}

		return Range;
	}
#else
	FTheatreDetailRange PropertyRange(const UStruct*, FName)
	{
		return FTheatreDetailRange();
	}
#endif

	/**
	 * An explicit range, for the rows that deliberately differ from their property.
	 *
	 * Only three do: a row whose value is not the property (Edge Softness is the gap between two
	 * cone angles), a row that scales rather than sets (Shape Size), and a row whose property
	 * declares a bound the component then refuses to honour (Barn Door Angle).
	 */
	FTheatreDetailRange SliderRange(float UIMin, TOptional<float> UIMax, float SliderExponent = 1.f)
	{
		FTheatreDetailRange Range;
		Range.UIMin = UIMin;
		Range.UIMax = UIMax;
		Range.SliderExponent = SliderExponent;
		return Range;
	}

	/** One editable float on the subject's own component. */
	template <typename ComponentType>
	FTheatreDetailProperty MakeComponentScalarRow(
		FName Id, FText Label, FName Group, FText TransactionName, FName PropertyName,
		TFunction<float(const ComponentType&)> Get,
		TFunction<void(ComponentType&, float)> Set)
	{
		FTheatreDetailProperty Row;
		Row.Id = Id;
		Row.Label = MoveTemp(Label);
		Row.Group = Group;
		Row.Row = ETheatreDetailRow::Scalar;
		Row.TransactionName = MoveTemp(TransactionName);
		Row.Range = PropertyRange(ComponentType::StaticClass(), PropertyName);

		Row.ReadChannel = [Get](const FResolvedSubject& Subject, int32, float& OutValue)
		{
			const ComponentType* Component = Cast<ComponentType>(Subject.ValueSource.Get());
			if (!Component)
			{
				return false;
			}

			OutValue = Get(*Component);
			return true;
		};

		Row.WriteChannel = [Set](const FResolvedSubject& Subject, int32, float Value)
		{
			if (ComponentType* Component = Cast<ComponentType>(Subject.ValueSource.Get()))
			{
				Set(*Component, Value);
			}
		};

		Row.PostWrite = [PropertyName](const FResolvedSubject& Subject)
		{
			NotifyComponentPropertyChanged(
				Subject.ValueSource.Get(), ComponentType::StaticClass(), PropertyName);
		};

		return Row;
	}

	FTheatreDetailProperty MakeLightColorRow()
	{
		FTheatreDetailProperty Row;
		Row.Id = TEXT("Light.Color");
		Row.Label = LOCTEXT("TheatreDetailLightColor", "Light Color");
		Row.Group = TEXT("LIGHT");
		Row.Row = ETheatreDetailRow::Color;
		Row.TransactionName = LOCTEXT("TheatreDetailSetLightColor", "Set Light Color");

		Row.ReadChannel = [](const FResolvedSubject& Subject, int32 Channel, float& OutValue)
		{
			const ULightComponentBase* Component = Cast<ULightComponentBase>(Subject.ValueSource.Get());
			if (!Component)
			{
				return false;
			}

			OutValue = Component->GetLightColor().Component(Channel);
			return true;
		};

		Row.WriteChannel = [](const FResolvedSubject& Subject, int32 Channel, float Value)
		{
			if (ULightComponentBase* Component = Cast<ULightComponentBase>(Subject.ValueSource.Get()))
			{
				FLinearColor Color = Component->GetLightColor();
				Color.Component(Channel) = Value;

				// Mirrors ULightComponent::SetLightColor, which is not reachable from the base:
				// GetLightColor is FLinearColor(LightColor), so the write has to go back through
				// ToFColor(sRGB) to round-trip.
				const bool bSRGB = true;
				Component->LightColor = Color.ToFColor(bSRGB);
				Component->MarkRenderStateDirty();
			}
		};

		Row.PostWrite = [](const FResolvedSubject& Subject)
		{
			NotifyComponentPropertyChanged(
				Subject.ValueSource.Get(), ULightComponentBase::StaticClass(),
				GET_MEMBER_NAME_CHECKED(ULightComponentBase, LightColor));
		};

		return Row;
	}

	/** The short unit shown after an intensity value, or empty when the light has no unit. */
	FText IntensityUnitSuffix(const FResolvedSubject& Subject)
	{
		// Only local lights carry IntensityUnits. A directional light's intensity is lux and a sky
		// light's is unitless, and neither stores a unit to read, so both draw no suffix.
		const ULocalLightComponent* Component = Cast<ULocalLightComponent>(Subject.ValueSource.Get());
		if (!Component)
		{
			return FText::GetEmpty();
		}

		switch (Component->IntensityUnits)
		{
			case ELightUnits::Candelas: return LOCTEXT("TheatreUnitCandelas", "cd");
			case ELightUnits::Lumens:   return LOCTEXT("TheatreUnitLumens", "lm");
			case ELightUnits::EV:       return LOCTEXT("TheatreUnitEV", "EV");
			case ELightUnits::Nits:     return LOCTEXT("TheatreUnitNits", "nt");
			default:                    return FText::GetEmpty();
		}
	}

	bool IsDiskLightPrim(const FResolvedSubject& Subject)
	{
		static const FName DiskLightType(TEXT("DiskLight"));
		return Subject.PrimTypeName == DiskLightType;
	}

	bool IsNotDiskLightPrim(const FResolvedSubject& Subject)
	{
		return !IsDiskLightPrim(Subject);
	}

	/** A rect light specifically - not a disk, and not the point/spot lights that share Reach. */
	bool IsRectLightPrim(const FResolvedSubject& Subject)
	{
		return Cast<URectLightComponent>(Subject.ValueSource.Get()) != nullptr && !IsDiskLightPrim(Subject);
	}

	// ── Rect light shapes ────────────────────────────────────────────────────────────────────
	//
	// A rect light is described by a SHAPE - the character of the fixture - and a SHAPE SIZE that
	// scales it. Every shape is written down at Shape Size 1, where the source is ShapeBaseWidth
	// wide; everything length-like is multiplied by the size, and the barn-door ANGLE is not, because
	// an angle does not change when a fixture is built bigger.
	//
	// Nothing about the choice is stored on the prim. The shape is recognised by the RATIOS between
	// the properties, which the size cannot alter, and the size is recovered from the source width.
	// So a scene authored anywhere - by hand, by the agent, by a script - reports its shape correctly,
	// and editing any one property in Advanced drops it to Custom without anything having to watch.
	constexpr float ShapeBaseWidth = 64.f;

	struct FRectShape
	{
		const TCHAR* Name;
		float Height;      // at Shape Size 1
		float Reach;
		float BarnDoorAngle;   // scale-invariant
		float BarnDoorLength;
	};

	// 88 is fully open - the component clamps the angle there, so a larger number would be written
	// down, read back as 88, and report Custom straight after being applied.
	const FRectShape RectShapes[] = {
		// Open and soft, through to tightly cut.
		{TEXT("Soft Box"),   64.f,  512.f, 88.f, 10.f},
		{TEXT("Book Light"), 96.f,  256.f, 88.f,  1.f},
		{TEXT("Wall Wash"),  24.f, 1280.f, 88.f,  6.f},
		{TEXT("Flagged"),    64.f,  512.f, 55.f, 32.f},
		{TEXT("Hard Cut"),   48.f,  640.f, 25.f, 64.f},
	};

	/** Shape Size is simply how many times wider the source is than a shape at rest. */
	float GetShapeSize(const URectLightComponent& Component)
	{
		return Component.SourceWidth / ShapeBaseWidth;
	}

	bool NearlyEqualRatio(float Value, float Expected)
	{
		// Proportional tolerance, so a big fixture is not judged more harshly than a small one.
		return FMath::Abs(Value - Expected) <= FMath::Max(0.5f, FMath::Abs(Expected) * 0.02f);
	}

	/** Index into RectShapes, or INDEX_NONE for Custom. */
	int32 FindRectShape(const URectLightComponent& Component)
	{
		const float Size = GetShapeSize(Component);
		if (Size <= KINDA_SMALL_NUMBER)
		{
			return INDEX_NONE;
		}

		for (int32 Index = 0; Index < (int32)UE_ARRAY_COUNT(RectShapes); ++Index)
		{
			const FRectShape& Shape = RectShapes[Index];
			if (NearlyEqualRatio(Component.SourceHeight, Shape.Height * Size)
				&& NearlyEqualRatio(Component.AttenuationRadius, Shape.Reach * Size)
				&& NearlyEqualRatio(Component.BarnDoorLength, Shape.BarnDoorLength * Size)
				&& NearlyEqualRatio(Component.BarnDoorAngle, Shape.BarnDoorAngle))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	bool IsValidRectShape(int32 ShapeIndex)
	{
		return ShapeIndex >= 0 && ShapeIndex < (int32)UE_ARRAY_COUNT(RectShapes);
	}

	void ApplyRectShape(URectLightComponent& Component, int32 ShapeIndex, float Size)
	{
		if (!IsValidRectShape(ShapeIndex) || Size <= KINDA_SMALL_NUMBER)
		{
			return;
		}

		const FRectShape& Shape = RectShapes[ShapeIndex];
		Component.SetSourceWidth(ShapeBaseWidth * Size);
		Component.SetSourceHeight(Shape.Height * Size);
		Component.SetBarnDoorAngle(Shape.BarnDoorAngle);
		Component.SetBarnDoorLength(Shape.BarnDoorLength * Size);

		// Reach is assigned rather than set - see the stationary-light note on the Reach row.
		Component.AttenuationRadius = Shape.Reach * Size;
		Component.MarkRenderStateDirty();
	}

	/** Rescale everything length-like by the same factor, so the shape survives the resize. */
	void ScaleRectShape(URectLightComponent& Component, float NewSize)
	{
		const float CurrentSize = GetShapeSize(Component);
		if (CurrentSize <= KINDA_SMALL_NUMBER || NewSize <= KINDA_SMALL_NUMBER)
		{
			return;
		}

		const float Factor = NewSize / CurrentSize;
		Component.SetSourceWidth(Component.SourceWidth * Factor);
		Component.SetSourceHeight(Component.SourceHeight * Factor);
		Component.SetBarnDoorLength(Component.BarnDoorLength * Factor);
		Component.AttenuationRadius = Component.AttenuationRadius * Factor;
		Component.MarkRenderStateDirty();
	}

	/** The stage actor that generated a subject's component. */
	AUsdStageActor* SkyStageActor(const FResolvedSubject& Subject)
	{
		const UObject* Source = Subject.ValueSource.Get();
		return Source ? TheatreSky::FindStageActor(Source->GetWorld()) : nullptr;
	}

	/**
	 * A write that adds a property (or an API schema) to a prim is a resync, and AUsdStageActor rebuilds the prim's actor
	 * when the transaction ends: the selected actor is destroyed and the new one is not selected, so the details panel
	 * empties. Call after such a write: on the next tick, if the subject's actor was selected and has been rebuilt, the
	 * new one is selected.
	 */
	void ReselectIfRebuilt(const FResolvedSubject& Subject, AUsdStageActor* StageActor)
	{
		const UActorComponent* Component = Cast<UActorComponent>(Subject.ValueSource.Get());
		const AActor* Owner = Component ? Component->GetOwner() : nullptr;
		if (!StageActor || !Owner || !Owner->IsSelected())
		{
			return;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakStageActor = TWeakObjectPtr<AUsdStageActor>(StageActor), WeakOwner = TWeakObjectPtr<const AActor>(Owner),
				Path = Subject.Path](float)
			{
				if (WeakOwner.IsValid() || !WeakStageActor.IsValid() || !GEditor)
				{
					return false;	// not rebuilt: still selected
				}
				const USceneComponent* Generated = WeakStageActor->GetGeneratedComponent(Path);
				if (AActor* Rebuilt = Generated ? Generated->GetOwner() : nullptr; Rebuilt && !Rebuilt->IsSelected())
				{
					GEditor->SelectActor(Rebuilt, /*bInSelected*/ true, /*bNotify*/ true);
				}
				return false;
			}));
	}

	bool ReadSkyGradient(const FResolvedSubject& Subject, FTheatreSkyGradient& OutGradient)
	{
		const AUsdStageActor* StageActor = SkyStageActor(Subject);
		return StageActor && TheatreSky::ReadGradient(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), OutGradient);
	}

	void WriteSkyGradient(const FResolvedSubject& Subject, TFunctionRef<void(FTheatreSkyGradient&)> Change)
	{
		const AUsdStageActor* StageActor = SkyStageActor(Subject);
		FTheatreSkyGradient Gradient;
		if (StageActor && TheatreSky::ReadGradient(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), Gradient))
		{
			Change(Gradient);
			TheatreSky::WriteGradient(StageActor->GetUsdStage(), Subject.Path, Gradient);
		}
	}

	/** Asks for an HDRI; empty if cancelled. Starts in the folder of the current one, else master's lights folder. */
	FString PickHdri(const FString& Current)
	{
		IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
		if (!Desktop)
		{
			return FString();
		}
		void* ParentWindow = nullptr;
		if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().GetActiveTopLevelWindow())
		{
			ParentWindow = Window->GetNativeWindow() ? Window->GetNativeWindow()->GetOSWindowHandle() : nullptr;
		}
		TArray<FString> Files;
		const bool bPicked = Desktop->OpenFileDialog(ParentWindow, TEXT("Choose an HDRI (lat-long)"),
			Current.IsEmpty() ? FString() : FPaths::GetPath(Current), FString(),
			TEXT("HDR images (*.exr, *.hdr)|*.exr;*.hdr|All files (*.*)|*.*"), EFileDialogFlags::None, Files);
		return bPicked && Files.Num() > 0 ? FPaths::ConvertRelativePathToFull(Files[0]) : FString();
	}

	bool ReadSkyState(const FResolvedSubject& Subject, TheatreSky::FState& OutState)
	{
		const AUsdStageActor* StageActor = SkyStageActor(Subject);
		return StageActor && TheatreSky::ReadState(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), OutState);
	}

	TArray<FTheatreDetailProperty> MakeSkyRows()
	{
		static const FName SkyGroup(TEXT("SKY"));
		TArray<FTheatreDetailProperty> Rows;

		// Sky: what the sky shows and lights with. HDRI with no image yet asks for one first.
		FTheatreDetailProperty Mode;
		Mode.Id = TEXT("Sky.Mode");
		Mode.Label = LOCTEXT("TheatreDetailSkyMode", "Sky");
		Mode.Group = SkyGroup;
		Mode.Row = ETheatreDetailRow::Choice;
		Mode.TransactionName = LOCTEXT("TheatreDetailSetSkyMode", "Set Sky");
		// In this order; ModeChoices maps an index to its mode. Gradient is hidden for now (not removed): a sky that is
		// already a gradient still reads "Gradient", but it is not offered.
		static const TheatreSky::EMode ModeChoices[] = {TheatreSky::EMode::Hdri, TheatreSky::EMode::TimeOfDay, TheatreSky::EMode::Gradient};
		Mode.ChoiceOptions = {LOCTEXT("TheatreDetailSkyHdri", "HDRI"), LOCTEXT("TheatreDetailSkyTimeOfDay", "Time of Day"),
			LOCTEXT("TheatreDetailSkyGradient", "Gradient")};
		Mode.ReadoutChoiceIndex = 2;
		Mode.GetChoiceIndex = [](const FResolvedSubject& Subject)
		{
			TheatreSky::FState State;
			if (!ReadSkyState(Subject, State))
			{
				return int32(INDEX_NONE);
			}
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(ModeChoices); ++Index)
			{
				if (ModeChoices[Index] == State.Mode)
				{
					return Index;
				}
			}
			return int32(INDEX_NONE);
		};
		Mode.SetChoiceIndex = [](const FResolvedSubject& Subject, int32 Index)
		{
			AUsdStageActor* StageActor = SkyStageActor(Subject);
			TheatreSky::FState State;
			if (!StageActor || !TheatreSky::ReadState(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), State)
				|| Index < 0 || Index >= UE_ARRAY_COUNT(ModeChoices))
			{
				return;
			}
			const TheatreSky::EMode NewMode = ModeChoices[Index];
			if (NewMode == TheatreSky::EMode::Hdri && State.HdriFile.IsEmpty())
			{
				const FString File = PickHdri(FString());
				if (File.IsEmpty())
				{
					return;	  // no image, no HDRI
				}
				TheatreSky::WriteHdri(StageActor->GetUsdStage(), Subject.Path, File);
			}
			if (NewMode == TheatreSky::EMode::TimeOfDay && !TheatreSky::HasTimeOfDay(StageActor->GetUsdStage(), Subject.Path))
			{
				// A first time of day: today, with the default place and hour, so the sun has something to follow.
				TheatreSky::FTimeOfDay TimeOfDay;
				const FDateTime Today = FDateTime::Now();
				TimeOfDay.Year = Today.GetYear();
				TimeOfDay.Month = Today.GetMonth();
				TimeOfDay.Day = Today.GetDay();
				TheatreSky::WriteTimeOfDay(StageActor->GetUsdStage(), Subject.Path, TimeOfDay);
			}
			TheatreSky::WriteMode(StageActor->GetUsdStage(), Subject.Path, NewMode);
		};
		Mode.PostWrite = [](const FResolvedSubject& Subject)
		{
			TheatreSky::ScheduleBake(SkyStageActor(Subject), Subject.Path);
		};
		Rows.Add(MoveTemp(Mode));

		// Image: the HDRI (one for every shot - see TheatreSky.h). Choosing one also switches the sky to HDRI.
		FTheatreDetailProperty Image;
		Image.Id = TEXT("Sky.Image");
		Image.Label = LOCTEXT("TheatreDetailSkyImage", "Image");
		Image.Group = SkyGroup;
		Image.Row = ETheatreDetailRow::Choice;
		// Only when the sky is HDRI; choosing HDRI with no image already asks for one (the Sky row).
		Image.bDynamicApplies = true;
		Image.Applies = [](const FResolvedSubject& Subject)
		{
			TheatreSky::FState State;
			return ReadSkyState(Subject, State) && State.Mode == TheatreSky::EMode::Hdri;
		};
		Image.TransactionName = LOCTEXT("TheatreDetailSetSkyImage", "Set Sky Image");
		Image.ChoiceOptions = {LOCTEXT("TheatreDetailSkyChooseImage", "Choose image..."), LOCTEXT("TheatreDetailSkyClearImage", "Clear image")};
		Image.GetChoiceText = [](const FResolvedSubject& Subject)
		{
			TheatreSky::FState State;
			if (!ReadSkyState(Subject, State) || State.HdriFile.IsEmpty())
			{
				return LOCTEXT("TheatreDetailSkyNoImage", "None");
			}
			return FText::FromString(FPaths::GetCleanFilename(State.HdriFile));
		};
		Image.SetChoiceIndex = [](const FResolvedSubject& Subject, int32 Index)
		{
			AUsdStageActor* StageActor = SkyStageActor(Subject);
			TheatreSky::FState State;
			if (!StageActor || !TheatreSky::ReadState(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), State))
			{
				return;
			}
			if (Index == 0)
			{
				const FString File = PickHdri(State.HdriFile);
				if (File.IsEmpty())
				{
					return;
				}
				TheatreSky::WriteHdri(StageActor->GetUsdStage(), Subject.Path, File);
				TheatreSky::WriteMode(StageActor->GetUsdStage(), Subject.Path, TheatreSky::EMode::Hdri);
			}
			else
			{
				TheatreSky::WriteHdri(StageActor->GetUsdStage(), Subject.Path, FString());
				TheatreSky::WriteMode(StageActor->GetUsdStage(), Subject.Path, TheatreSky::EMode::Gradient);
			}
		};
		Image.PostWrite = [](const FResolvedSubject& Subject)
		{
			TheatreSky::ScheduleBake(SkyStageActor(Subject), Subject.Path);
		};
		Rows.Add(MoveTemp(Image));

		// The gradient's colours and blend: only when the sky is Gradient (an HDRI sky shows its image instead).
		auto IsGradient = [](const FResolvedSubject& Subject)
		{
			TheatreSky::FState State;
			return ReadSkyState(Subject, State) && State.Mode == TheatreSky::EMode::Gradient;
		};

		auto ColorRow = [IsGradient](FName Id, FText Label, FText TransactionName, FLinearColor FTheatreSkyGradient::*Member)
		{
			FTheatreDetailProperty Row;
			Row.Id = Id;
			Row.Label = MoveTemp(Label);
			Row.Group = SkyGroup;
			Row.Row = ETheatreDetailRow::Color;
			Row.bDynamicApplies = true;
			Row.Applies = IsGradient;
			Row.TransactionName = MoveTemp(TransactionName);
			Row.ReadChannel = [Member](const FResolvedSubject& Subject, int32 Channel, float& OutValue)
			{
				FTheatreSkyGradient Gradient;
				if (!ReadSkyGradient(Subject, Gradient))
				{
					return false;
				}
				OutValue = Channel == 3 ? 1.f : (Gradient.*Member).Component(Channel);
				return true;
			};
			Row.WriteChannel = [Member](const FResolvedSubject& Subject, int32 Channel, float Value)
			{
				if (Channel < 3)
				{
					WriteSkyGradient(Subject, [Member, Channel, Value](FTheatreSkyGradient& Gradient)
					{
						(Gradient.*Member).Component(Channel) = FMath::Max(Value, 0.f);
					});
				}
			};
			Row.PostWrite = [](const FResolvedSubject& Subject)
			{
				TheatreSky::ScheduleBake(SkyStageActor(Subject), Subject.Path);
			};
			return Row;
		};

		Rows.Add(ColorRow(TEXT("Sky.Zenith"), LOCTEXT("TheatreDetailSkyZenith", "Zenith"),
			LOCTEXT("TheatreDetailSetSkyZenith", "Set Sky Zenith"), &FTheatreSkyGradient::Zenith));
		Rows.Add(ColorRow(TEXT("Sky.Horizon"), LOCTEXT("TheatreDetailSkyHorizon", "Horizon"),
			LOCTEXT("TheatreDetailSetSkyHorizon", "Set Sky Horizon"), &FTheatreSkyGradient::Horizon));
		Rows.Add(ColorRow(TEXT("Sky.Ground"), LOCTEXT("TheatreDetailSkyGround", "Ground"),
			LOCTEXT("TheatreDetailSetSkyGround", "Set Sky Ground"), &FTheatreSkyGradient::Ground));

		FTheatreDetailProperty Blend;
		Blend.Id = TEXT("Sky.Blend");
		Blend.Label = LOCTEXT("TheatreDetailSkyBlend", "Horizon Blend");
		Blend.Group = SkyGroup;
		Blend.Row = ETheatreDetailRow::Scalar;
		Blend.bDynamicApplies = true;
		Blend.Applies = IsGradient;
		Blend.TransactionName = LOCTEXT("TheatreDetailSetSkyBlend", "Set Sky Horizon Blend");
		Blend.Range.ClampMin = 0.05f;
		Blend.Range.ClampMax = 8.f;
		Blend.Range.UIMin = 0.1f;
		Blend.Range.UIMax = 3.f;
		Blend.ReadChannel = [](const FResolvedSubject& Subject, int32, float& OutValue)
		{
			FTheatreSkyGradient Gradient;
			if (!ReadSkyGradient(Subject, Gradient))
			{
				return false;
			}
			OutValue = Gradient.Blend;
			return true;
		};
		Blend.WriteChannel = [](const FResolvedSubject& Subject, int32, float Value)
		{
			WriteSkyGradient(Subject, [Value](FTheatreSkyGradient& Gradient) { Gradient.Blend = FMath::Clamp(Value, 0.05f, 8.f); });
		};
		Blend.PostWrite = [](const FResolvedSubject& Subject)
		{
			TheatreSky::ScheduleBake(SkyStageActor(Subject), Subject.Path);
		};
		Rows.Add(MoveTemp(Blend));

		// The time of day: only when the sky is Time of Day. The sun follows by itself (TheatreLevelEnvironment::DriveSun).
		auto IsTimeOfDay = [](const FResolvedSubject& Subject)
		{
			TheatreSky::FState State;
			return ReadSkyState(Subject, State) && State.Mode == TheatreSky::EMode::TimeOfDay;
		};
		using FTimeOfDay = TheatreSky::FTimeOfDay;
		auto TimeOfDayRow = [IsTimeOfDay](FName Id, FText Label, FText TransactionName, float Min, float Max,
			TFunction<float(const FTimeOfDay&)> Get, TFunction<void(FTimeOfDay&, float)> Set)
		{
			FTheatreDetailProperty Row;
			Row.Id = Id;
			Row.Label = MoveTemp(Label);
			Row.Group = SkyGroup;
			Row.Row = ETheatreDetailRow::Scalar;
			Row.bDynamicApplies = true;
			Row.Applies = IsTimeOfDay;
			Row.bLiveWhileDragging = true;	// the sun follows the slider, not just its release
			Row.TransactionName = MoveTemp(TransactionName);
			Row.Range.ClampMin = Min;
			Row.Range.ClampMax = Max;
			Row.Range.UIMin = Min;
			Row.Range.UIMax = Max;
			Row.ReadChannel = [Get](const FResolvedSubject& Subject, int32, float& OutValue)
			{
				const AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (!StageActor || !TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay))
				{
					return false;
				}
				OutValue = Get(TimeOfDay);
				return true;
			};
			Row.WriteChannel = [Set, Min, Max](const FResolvedSubject& Subject, int32, float Value)
			{
				AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (StageActor && TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay))
				{
					Set(TimeOfDay, FMath::Clamp(Value, Min, Max));
					TheatreSky::WriteTimeOfDay(StageActor->GetUsdStage(), Subject.Path, TimeOfDay);
					ReselectIfRebuilt(Subject, StageActor);	// a scene made before an input existed gains it on this write
				}
			};
			return Row;
		};
		Rows.Add(TimeOfDayRow(TEXT("Sky.Time"), LOCTEXT("TheatreDetailSkyTime", "Time (24h)"), LOCTEXT("TheatreDetailSetSkyTime", "Set Time of Day"),
			0.f, 24.f, [](const FTimeOfDay& T) { return T.Hour; }, [](FTimeOfDay& T, float V) { T.Hour = V; }));
		// Date: a calendar. At one of the places the clock follows its daylight saving for the new date.
		{
			FTheatreDetailProperty Date;
			Date.Id = TEXT("Sky.Date");
			Date.Label = LOCTEXT("TheatreDetailSkyDate", "Date");
			Date.Group = SkyGroup;
			Date.Row = ETheatreDetailRow::Date;
			Date.bDynamicApplies = true;
			Date.Applies = IsTimeOfDay;
			Date.TransactionName = LOCTEXT("TheatreDetailSetSkyDate", "Set Date");
			Date.GetDate = [](const FResolvedSubject& Subject, FDateTime& OutDate)
			{
				const AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (!StageActor || !TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay)
					|| !FDateTime::Validate(TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day, 0, 0, 0, 0))
				{
					return false;
				}
				OutDate = FDateTime(TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day);
				return true;
			};
			Date.SetDate = [](const FResolvedSubject& Subject, const FDateTime& NewDate)
			{
				AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (StageActor && TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay))
				{
					TimeOfDay.Year = NewDate.GetYear();
					TimeOfDay.Month = NewDate.GetMonth();
					TimeOfDay.Day = NewDate.GetDay();
					if (const int32 Place = TheatreSky::FindPlace(TimeOfDay.Latitude, TimeOfDay.Longitude); Place != INDEX_NONE)
					{
						TimeOfDay.UtcOffset = TheatreSky::PlaceUtcOffset(TheatreSky::GetPlaces()[Place], TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day);
					}
					TheatreSky::WriteTimeOfDay(StageActor->GetUsdStage(), Subject.Path, TimeOfDay);
					ReselectIfRebuilt(Subject, StageActor);
				}
			};
			Rows.Add(MoveTemp(Date));
		}

		// Place: sets the latitude, the longitude and the place's real clock (with its daylight saving), and puts Sun
		// Turn back to 0. "Custom" (a readout) when the coordinates are not one of the places.
		{
			FTheatreDetailProperty Place;
			Place.Id = TEXT("Sky.Place");
			Place.Label = LOCTEXT("TheatreDetailSkyPlace", "Place");
			Place.Group = SkyGroup;
			Place.Row = ETheatreDetailRow::Choice;
			Place.bDynamicApplies = true;
			Place.Applies = IsTimeOfDay;
			Place.TransactionName = LOCTEXT("TheatreDetailSetSkyPlace", "Set Place");
			for (const TheatreSky::FPlace& Entry : TheatreSky::GetPlaces())
			{
				Place.ChoiceOptions.Add(FText::FromString(Entry.Name));
			}
			Place.ReadoutChoiceIndex = Place.ChoiceOptions.Num();
			Place.ChoiceOptions.Add(LOCTEXT("TheatreDetailSkyPlaceCustom", "Custom"));
			Place.GetChoiceIndex = [Custom = Place.ReadoutChoiceIndex](const FResolvedSubject& Subject)
			{
				const AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (!StageActor || !TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay))
				{
					return int32(INDEX_NONE);
				}
				const int32 Found = TheatreSky::FindPlace(TimeOfDay.Latitude, TimeOfDay.Longitude);
				return Found == INDEX_NONE ? Custom : Found;
			};
			Place.SetChoiceIndex = [](const FResolvedSubject& Subject, int32 Index)
			{
				AUsdStageActor* StageActor = SkyStageActor(Subject);
				FTimeOfDay TimeOfDay;
				if (!TheatreSky::GetPlaces().IsValidIndex(Index) || !StageActor
					|| !TheatreSky::ReadTimeOfDay(StageActor->GetUsdStage(), Subject.Path, StageActor->GetTime(), TimeOfDay))
				{
					return;
				}
				const TheatreSky::FPlace& Entry = TheatreSky::GetPlaces()[Index];
				TimeOfDay.Latitude = Entry.Latitude;
				TimeOfDay.Longitude = Entry.Longitude;
				TimeOfDay.UtcOffset = TheatreSky::PlaceUtcOffset(Entry, TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day);
				TimeOfDay.North = 0.f;
				TheatreSky::WriteTimeOfDay(StageActor->GetUsdStage(), Subject.Path, TimeOfDay);
				ReselectIfRebuilt(Subject, StageActor);
			};
			Rows.Add(MoveTemp(Place));
		}
		Rows.Add(TimeOfDayRow(TEXT("Sky.Clouds"), LOCTEXT("TheatreDetailSkyClouds", "Clouds"), LOCTEXT("TheatreDetailSetSkyClouds", "Set Clouds"),
			0.f, 1.f, [](const FTimeOfDay& T) { return T.Clouds; }, [](FTimeOfDay& T, float V) { T.Clouds = V; }));

		// Fog, haze, dust and the clear-sun intensity are fixed at Unreal's defaults (FTimeOfDay), so have no rows.
		// Latitude, Longitude and Sun Turn are hidden: Place sets them (the agent's set_time_of_day still can).
		return Rows;
	}

	void RegisterLightRows(FTheatreDetailRegistry& Registry)
	{
		static const FName LightGroup(TEXT("LIGHT"));
		static const FName ShapeGroup(TEXT("SHAPE"));

		// ── LIGHT: identical on every kind ───────────────────────────────────────────────────
		//
		// Registered on ULightComponentBase, which declares both fields, NOT on ULightComponent.
		// A dome light becomes a USkyLightComponent, and that derives straight from
		// ULightComponentBase - registering one level lower would leave dome lights with nothing but
		// their transform.
		//
		// Both are assigned directly rather than through SetIntensity/SetLightColor, because those
		// live on ULightComponent and USkyLightComponent declares its own unrelated pair; there is
		// no setter reachable from the base that serves every light.
		TArray<FTheatreDetailProperty> LightRows;
		{
			FTheatreDetailProperty Intensity = MakeComponentScalarRow<ULightComponentBase>(
				TEXT("Light.Intensity"), LOCTEXT("TheatreDetailIntensity", "Intensity"), LightGroup,
				LOCTEXT("TheatreDetailSetIntensity", "Set Intensity"),
				GET_MEMBER_NAME_CHECKED(ULightComponentBase, Intensity),
				[](const ULightComponentBase& Component) { return Component.Intensity; },
				[](ULightComponentBase& Component, float Value)
				{
					Component.Intensity = Value;
					Component.MarkRenderStateDirty();
				});
			Intensity.UnitSuffix = &IntensityUnitSuffix;
			LightRows.Add(MoveTemp(Intensity));
		}
		LightRows.Add(MakeLightColorRow());

		// Cast Shadows: USD's inputs:shadow:enable (UsdLuxShadowAPI; Houdini, Karma and Blender read it too), written
		// straight to the stage's edit target like the sky rows - a per-shot override inside a shot. The engine's USD
		// translator neither reads nor writes it, so the component follows through FTheatreLuxLightTranslator.
		{
			FTheatreDetailProperty CastShadows;
			CastShadows.Id = TEXT("Light.CastShadows");
			CastShadows.Label = LOCTEXT("TheatreDetailCastShadows", "Cast Shadows");
			CastShadows.Group = LightGroup;
			CastShadows.Row = ETheatreDetailRow::Toggle;
			CastShadows.TransactionName = LOCTEXT("TheatreDetailSetCastShadows", "Set Cast Shadows");
			// A sky light's shadows are not the light's to toggle (the translator leaves them alone too).
			CastShadows.Applies = [](const FResolvedSubject& Subject)
			{
				return !Cast<USkyLightComponent>(Subject.ValueSource.Get());
			};
			CastShadows.GetChoiceIndex = [](const FResolvedSubject& Subject)
			{
				const AUsdStageActor* StageActor = SkyStageActor(Subject);
				if (!StageActor)
				{
					return int32(INDEX_NONE);
				}
				FScopedUsdAllocs UsdAllocs;
				pxr::UsdStageRefPtr Stage{StageActor->GetUsdStage()};
				const pxr::UsdPrim Prim = Stage ? Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*Subject.Path))) : pxr::UsdPrim();
				if (!Prim)
				{
					return int32(INDEX_NONE);
				}
				bool bEnable = true;	// USD's default: unauthored casts shadows
				if (const pxr::UsdAttribute Attr = pxr::UsdLuxShadowAPI(Prim).GetShadowEnableAttr())
				{
					Attr.Get(&bEnable, pxr::UsdTimeCode(StageActor->GetTime()));
				}
				return int32(bEnable ? 1 : 0);
			};
			CastShadows.SetChoiceIndex = [](const FResolvedSubject& Subject, int32 Index)
			{
				AUsdStageActor* StageActor = SkyStageActor(Subject);
				if (!StageActor)
				{
					return;
				}
				{
					FScopedUsdAllocs UsdAllocs;
					pxr::UsdStageRefPtr Stage{StageActor->GetUsdStage()};
					const pxr::UsdPrim Prim = Stage ? Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*Subject.Path))) : pxr::UsdPrim();
					if (!Prim)
					{
						return;
					}
					// Applying the schema (and the attribute's first spec) is a resync, so only when it is missing.
					pxr::UsdLuxShadowAPI Shadow = Prim.HasAPI<pxr::UsdLuxShadowAPI>() ? pxr::UsdLuxShadowAPI(Prim) : pxr::UsdLuxShadowAPI::Apply(Prim);
					Shadow.CreateShadowEnableAttr().Set(Index != 0);
				}

				ReselectIfRebuilt(Subject, StageActor);
			};
			LightRows.Add(MoveTemp(CastShadows));
		}
		Registry.Register(ULightComponentBase::StaticClass(), MoveTemp(LightRows));

		// ── SKY: the dome's gradient (TheatreSky) ────────────────────────────────────────────
		//
		// Stored as light inputs on the dome prim, not on the component: written straight to the stage's edit target
		// (master in Set Design, the shot's edits inside a shot - a per-shot sky), read back at the stage's time. The
		// sky mesh and the sky light follow through the stage's change notices (TheatreLevelEnvironment::SyncSky). A
		// committed edit re-bakes master's gradient image for other apps (TheatreSky::ScheduleBake).
		Registry.Register(USkyLightComponent::StaticClass(), MakeSkyRows());

		// ── SHAPE: what makes this light this kind of light ──────────────────────────────────
		//
		// Reach is a local-light concept; directional and dome lights have no falloff to bound,
		// which is why they end up with no SHAPE band at all.
		//
		// Assigned directly rather than through SetAttenuationRadius: that setter guards on
		// AreDynamicDataChangesAllowed(false), which rejects STATIONARY components as well as
		// static ones, and the lights the USD translator generates are stationary. The setter is
		// therefore a silent no-op on them. Writing the field and marking the render state dirty is
		// what the engine's own details panel ends up doing via PostEditChangeProperty, which does
		// not consult that guard. Same reasoning for the cone angles below.
		TArray<FTheatreDetailProperty> LocalLightRows;
		LocalLightRows.Add(MakeComponentScalarRow<ULocalLightComponent>(
			TEXT("Light.Reach"), LOCTEXT("TheatreDetailReach", "Reach"), ShapeGroup,
			LOCTEXT("TheatreDetailSetReach", "Set Reach"),
			GET_MEMBER_NAME_CHECKED(ULocalLightComponent, AttenuationRadius),
			[](const ULocalLightComponent& Component) { return Component.AttenuationRadius; },
			[](ULocalLightComponent& Component, float Value)
			{
				Component.AttenuationRadius = Value;
				Component.MarkRenderStateDirty();
			}));
		LocalLightRows.Last().IsAdvanced = &IsRectLightPrim;
		Registry.Register(ULocalLightComponent::StaticClass(), MoveTemp(LocalLightRows));

		// Source size is what makes a shadow hard or soft. SetSourceRadius carries no stationary
		// guard, so the setter is usable here.
		TArray<FTheatreDetailProperty> PointLightRows;
		PointLightRows.Add(MakeComponentScalarRow<UPointLightComponent>(
			TEXT("Light.SourceSize"), LOCTEXT("TheatreDetailSourceSize", "Source Size"), ShapeGroup,
			LOCTEXT("TheatreDetailSetSourceSize", "Set Source Size"),
			GET_MEMBER_NAME_CHECKED(UPointLightComponent, SourceRadius),
			[](const UPointLightComponent& Component) { return Component.SourceRadius; },
			[](UPointLightComponent& Component, float Value) { Component.SetSourceRadius(Value); }));
		Registry.Register(UPointLightComponent::StaticClass(), MoveTemp(PointLightRows));

		// Spread and Edge Softness stand in for the pair of nested cone angles: Spread IS the outer
		// angle, and Softness is the gap back to the inner one. Writing either has to keep the inner
		// angle from overtaking the outer, which is why both writers touch both fields.
		TArray<FTheatreDetailProperty> SpotLightRows;
		SpotLightRows.Add(MakeComponentScalarRow<USpotLightComponent>(
			TEXT("Light.Spread"), LOCTEXT("TheatreDetailSpread", "Spread"), ShapeGroup,
			LOCTEXT("TheatreDetailSetSpread", "Set Spread"),
			GET_MEMBER_NAME_CHECKED(USpotLightComponent, OuterConeAngle),
			[](const USpotLightComponent& Component) { return Component.OuterConeAngle; },
			[](USpotLightComponent& Component, float Value)
			{
				Component.OuterConeAngle = Value;
				Component.InnerConeAngle = FMath::Min(Component.InnerConeAngle, Value);
				Component.MarkRenderStateDirty();
			}));
		FTheatreDetailProperty EdgeSoftness = MakeComponentScalarRow<USpotLightComponent>(
			TEXT("Light.EdgeSoftness"), LOCTEXT("TheatreDetailEdgeSoftness", "Edge Softness"), ShapeGroup,
			LOCTEXT("TheatreDetailSetEdgeSoftness", "Set Edge Softness"),
			GET_MEMBER_NAME_CHECKED(USpotLightComponent, InnerConeAngle),
			[](const USpotLightComponent& Component)
			{
				return Component.OuterConeAngle - Component.InnerConeAngle;
			},
			[](USpotLightComponent& Component, float Value)
			{
				Component.InnerConeAngle = FMath::Clamp(
					Component.OuterConeAngle - Value, 0.f, Component.OuterConeAngle);
				Component.MarkRenderStateDirty();
			});
		// The inner angle's own floor of 1 belongs to an angle, and this row is a gap between two
		// of them - 0 is a hard edge and has to stay reachable.
		EdgeSoftness.Range = SliderRange(0.f, 80.f);
		SpotLightRows.Add(MoveTemp(EdgeSoftness));
		Registry.Register(USpotLightComponent::StaticClass(), MoveTemp(SpotLightRows));

		// Rect and disk arrive as the SAME component, so the prim type is the only thing that can
		// separate them - hence the applies-to tests rather than two registrations.
		TArray<FTheatreDetailProperty> RectLightRows;
		{
			FTheatreDetailProperty Shape;
			Shape.Id = TEXT("Light.Shape");
			Shape.Label = LOCTEXT("TheatreDetailShape", "Shape");
			Shape.Group = ShapeGroup;
			Shape.Row = ETheatreDetailRow::Choice;
			Shape.TransactionName = LOCTEXT("TheatreDetailSetShape", "Set Shape");
			Shape.Applies = &IsNotDiskLightPrim;

			for (const FRectShape& Entry : RectShapes)
			{
				Shape.ChoiceOptions.Add(FText::FromString(Entry.Name));
			}
			// Last, and never chosen directly - it is what "none of the above" looks like.
			Shape.ReadoutChoiceIndex = Shape.ChoiceOptions.Num();
			Shape.ChoiceOptions.Add(LOCTEXT("TheatreDetailShapeCustom", "Custom"));

			Shape.GetChoiceIndex = [](const FResolvedSubject& Subject) -> int32
			{
				const URectLightComponent* Component = Cast<URectLightComponent>(Subject.ValueSource.Get());
				if (!Component)
				{
					return INDEX_NONE;
				}

				const int32 Found = FindRectShape(*Component);
				return Found == INDEX_NONE ? (int32)UE_ARRAY_COUNT(RectShapes) : Found;
			};

			Shape.SetChoiceIndex = [](const FResolvedSubject& Subject, int32 Index)
			{
				URectLightComponent* Component = Cast<URectLightComponent>(Subject.ValueSource.Get());
				// Custom is a readout, not a destination: picking it would have nothing to apply.
				if (!Component || !IsValidRectShape(Index))
				{
					return;
				}

				ApplyRectShape(*Component, Index, GetShapeSize(*Component));
			};

			Shape.PostWrite = [](const FResolvedSubject& Subject)
			{
				NotifyComponentPropertyChanged(
					Subject.ValueSource.Get(), URectLightComponent::StaticClass(),
					GET_MEMBER_NAME_CHECKED(URectLightComponent, SourceWidth));
			};
			RectLightRows.Add(MoveTemp(Shape));

			FTheatreDetailProperty ShapeSize = MakeComponentScalarRow<URectLightComponent>(
				TEXT("Light.ShapeSize"), LOCTEXT("TheatreDetailShapeSize", "Shape Size"), ShapeGroup,
				LOCTEXT("TheatreDetailSetShapeSize", "Set Shape Size"),
				GET_MEMBER_NAME_CHECKED(URectLightComponent, SourceWidth),
				[](const URectLightComponent& Component) { return GetShapeSize(Component); },
				[](URectLightComponent& Component, float Value) { ScaleRectShape(Component, Value); });
			// A multiple of the shape at rest, not the centimetres SourceWidth is measured in.
			ShapeSize.Range = SliderRange(0.1f, 10.f);
			ShapeSize.Applies = &IsNotDiskLightPrim;
			RectLightRows.Add(MoveTemp(ShapeSize));
		}

		{
			FTheatreDetailProperty Size;
			Size.Id = TEXT("Light.Size");
			Size.Label = LOCTEXT("TheatreDetailSourceSize", "Source Size");
			Size.Group = ShapeGroup;
			Size.Row = ETheatreDetailRow::Vector2;
			Size.TransactionName = LOCTEXT("TheatreDetailSetSize", "Set Size");
			Size.Range = PropertyRange(URectLightComponent::StaticClass(),
				GET_MEMBER_NAME_CHECKED(URectLightComponent, SourceWidth));
			Size.ChannelLabels = {
				LOCTEXT("TheatreDetailSizeWidth", "W"),
				LOCTEXT("TheatreDetailSizeHeight", "H")};
			Size.Applies = &IsNotDiskLightPrim;
			Size.IsAdvanced = &IsNotDiskLightPrim;
			Size.ReadChannel = [](const FResolvedSubject& Subject, int32 Channel, float& OutValue)
			{
				const URectLightComponent* Component = Cast<URectLightComponent>(Subject.ValueSource.Get());
				if (!Component)
				{
					return false;
				}

				OutValue = Channel == 0 ? Component->SourceWidth : Component->SourceHeight;
				return true;
			};
			Size.WriteChannel = [](const FResolvedSubject& Subject, int32 Channel, float Value)
			{
				if (URectLightComponent* Component = Cast<URectLightComponent>(Subject.ValueSource.Get()))
				{
					if (Channel == 0)
					{
						Component->SetSourceWidth(Value);
					}
					else
					{
						Component->SetSourceHeight(Value);
					}
				}
			};
			Size.PostWrite = [](const FResolvedSubject& Subject)
			{
				NotifyComponentPropertyChanged(
					Subject.ValueSource.Get(), URectLightComponent::StaticClass(),
					GET_MEMBER_NAME_CHECKED(URectLightComponent, SourceWidth));
			};
			RectLightRows.Add(MoveTemp(Size));
		}

		// A disk has one dimension, not two, and USD stores it as a radius. Width and height are
		// written together so the component stays square, matching what the disk translator does.
		{
			FTheatreDetailProperty Diameter = MakeComponentScalarRow<URectLightComponent>(
				TEXT("Light.Diameter"), LOCTEXT("TheatreDetailDiameter", "Size"), ShapeGroup,
				LOCTEXT("TheatreDetailSetDiameter", "Set Size"),
				GET_MEMBER_NAME_CHECKED(URectLightComponent, SourceWidth),
				[](const URectLightComponent& Component) { return Component.SourceWidth; },
				[](URectLightComponent& Component, float Value)
				{
					Component.SetSourceWidth(Value);
					Component.SetSourceHeight(Value);
				});
			Diameter.Applies = &IsDiskLightPrim;
			RectLightRows.Add(MoveTemp(Diameter));
		}

		// Barn doors are flags on a rectangular fixture and mean nothing on a disk. Kept as two rows
		// rather than one because the two carry different units and different bounds.
		{
			FTheatreDetailProperty BarnDoorAngle = MakeComponentScalarRow<URectLightComponent>(
				TEXT("Light.BarnDoorAngle"), LOCTEXT("TheatreDetailBarnDoorAngle", "Barn Door Angle"),
				ShapeGroup, LOCTEXT("TheatreDetailSetBarnDoorAngle", "Set Barn Door Angle"),
				GET_MEMBER_NAME_CHECKED(URectLightComponent, BarnDoorAngle),
				[](const URectLightComponent& Component) { return Component.BarnDoorAngle; },
				[](URectLightComponent& Component, float Value) { Component.SetBarnDoorAngle(Value); });
			// The property advertises 90, but SetBarnDoorAngle clamps to
			// GetRectLightBarnDoorMaxAngle() - a slider that went further would only spring back.
			BarnDoorAngle.Range = SliderRange(0.f, 88.f);
			BarnDoorAngle.Applies = &IsNotDiskLightPrim;
			BarnDoorAngle.IsAdvanced = &IsNotDiskLightPrim;
			RectLightRows.Add(MoveTemp(BarnDoorAngle));

			FTheatreDetailProperty BarnDoorLength = MakeComponentScalarRow<URectLightComponent>(
				TEXT("Light.BarnDoorLength"), LOCTEXT("TheatreDetailBarnDoorLength", "Barn Door Length"),
				ShapeGroup, LOCTEXT("TheatreDetailSetBarnDoorLength", "Set Barn Door Length"),
				GET_MEMBER_NAME_CHECKED(URectLightComponent, BarnDoorLength),
				[](const URectLightComponent& Component) { return Component.BarnDoorLength; },
				[](URectLightComponent& Component, float Value) { Component.SetBarnDoorLength(Value); });
			BarnDoorLength.Applies = &IsNotDiskLightPrim;
			BarnDoorLength.IsAdvanced = &IsNotDiskLightPrim;
			RectLightRows.Add(MoveTemp(BarnDoorLength));
		}

		Registry.Register(URectLightComponent::StaticClass(), MoveTemp(RectLightRows));
	}

	/** The rig's sun while the sky drives it (Time of Day, HDRI): its rotation is the sky's, not the user's. */
	bool IsSkyDrivenSun(const FResolvedSubject& Subject)
	{
		if (!Cast<UDirectionalLightComponent>(Subject.ValueSource.Get()))
		{
			return false;
		}
		const AUsdStageActor* StageActor = SkyStageActor(Subject);
		if (!StageActor || Subject.Path != TheatreSky::FindRigSun(StageActor->GetUsdStage()))
		{
			return false;
		}
		TheatreSky::FState State;
		const FString DomePath = TheatreSky::FindRigDome(StageActor->GetUsdStage());
		return TheatreSky::ReadState(StageActor->GetUsdStage(), DomePath, StageActor->GetTime(), State)
			&& (State.Mode == TheatreSky::EMode::TimeOfDay || State.Mode == TheatreSky::EMode::Hdri);
	}

	void RegisterBuiltins(FTheatreDetailRegistry& Registry)
	{
		TArray<FTheatreDetailProperty> SceneComponentRows;
		SceneComponentRows.Add(MakeTransformRow(
			TEXT("Transform.Location"), LOCTEXT("TheatreDetailLocation", "Location"),
			ETheatreDetailRow::Vector3, ETransformChannel::Location,
			LOCTEXT("TheatreDetailSetLocation", "Set Location")));
		SceneComponentRows.Add(MakeTransformRow(
			TEXT("Transform.Rotation"), LOCTEXT("TheatreDetailRotation", "Rotation"),
			ETheatreDetailRow::Rotator, ETransformChannel::Rotation,
			LOCTEXT("TheatreDetailSetRotation", "Set Rotation")));
		// The sky turns the sun (Sun Turn, the dome's rotation); a hand turn would only snap back.
		SceneComponentRows.Last().bDynamicApplies = true;
		SceneComponentRows.Last().Applies = [](const FResolvedSubject& Subject) { return !IsSkyDrivenSun(Subject); };
		SceneComponentRows.Add(MakeTransformRow(
			TEXT("Transform.Scale"), LOCTEXT("TheatreDetailScale", "Scale"),
			ETheatreDetailRow::Vector3, ETransformChannel::Scale,
			LOCTEXT("TheatreDetailSetScale", "Set Scale")));

		Registry.Register(USceneComponent::StaticClass(), MoveTemp(SceneComponentRows));

		RegisterLightRows(Registry);
	}
}

#undef LOCTEXT_NAMESPACE
