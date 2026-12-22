// Copyright Mihira Visual Labs Pvt Ltd.

// Ghost look for proposal stand-ins - see TheatreGhostLook.h. Moved out of the 2026-11-30 ghost-look spike
// (TheatreEditor/Private/Spike, deleted); kept: the three materials, the outline view extension, world-text label.
// Dropped: the spike's box stand-in spawner, stats sampler and view-mode switch.

#include "SetDesign/TheatreGhostLook.h"

#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/TextRenderComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGhostLook, Log, All);

namespace TheatreGhostLookImpl
{
	// The proposal hue (linear). Same cyan family as the waypoint / route ghosts (FTheatreGhostStyle default).
	const FLinearColor GHue(0.16f, 0.65f, 0.80f);
	// Outline colours in display space (the outline pass runs after tonemapping).
	const FLinearColor GOutline(0.35f, 0.90f, 1.0f);
	const FLinearColor GHotOutline(1.0f, 0.86f, 0.30f);

	// The ghost outline owns its OWN stencil band. Matte View (TheatreMatteView.cpp) stamps palette indices 1..N (the
	// shipped palette has ~20 colours; the cap is FTheatreTagPalette::MaxColours) and 255 = untagged on the same 8-bit
	// custom stencil, so the ghost band sits above any real palette: groups cycle 128..253, hover = 254. The outline
	// pass tests ONLY 128..254, so a Matte-stamped prim (<=127, or 255) never gets a ghost outline, and in Matte View a
	// ghost reads as an out-of-table index = the untagged grey (never a tag colour).
	constexpr int32 GhostStencilMin = 128;
	constexpr int32 GhostStencilMax = 253;
	constexpr int32 HoverStencil = 254;

	int32 GLook = 2;
	void OnLookChanged(IConsoleVariable* Var);

	FAutoConsoleVariableRef CVarLook(
		TEXT("Theatre.Ghost.Look"), GLook,
		TEXT("Proposal ghost look (debug switch): 0 = normal shading, 1 = (A) translucent tint, 2 = (B) opaque tint + outline ")
		TEXT("(default), 3 = (C) normal shading + outline. Affects only proposal ghost components."),
		FConsoleVariableDelegate::CreateStatic(&OnLookChanged));

	float GOutlineWidthPx = 2.0f;
	FAutoConsoleVariableRef CVarOutlineWidth(
		TEXT("Theatre.Ghost.OutlineWidth"), GOutlineWidthPx,
		TEXT("Proposal ghost outline half-width in pixels (looks 2 and 3)."),
		FConsoleVariableDelegate::CreateStatic(&OnLookChanged));

	struct FSavedComponent
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		TArray<TObjectPtr<UMaterialInterface>> OverrideMaterials;
		bool bIsMesh = false;
		bool bRenderCustomDepth = false;
		int32 CustomDepthStencilValue = 0;
	};

	struct FGroup
	{
		FString Label;
		int32 Stencil = GhostStencilMin;
		TArray<FSavedComponent> Components;
	};

	class FGhostOutlineViewExtension;

	struct FState
	{
		TMap<FString, FGroup> Groups;
		int32 NextStencil = GhostStencilMin;
		FString Hovered;
		TStrongObjectPtr<UMaterial> Translucent;
		TStrongObjectPtr<UMaterial> Opaque;
		TStrongObjectPtr<UMaterial> Outline;
		float BuiltWidth = -1.f;
		TSharedPtr<FGhostOutlineViewExtension, ESPMode::ThreadSafe> Extension;
		int32 AppliedLook = 0;
		bool bExitHooked = false;

		TWeakObjectPtr<AActor> LabelActor;
		TWeakObjectPtr<UTextRenderComponent> LabelText;
		TArray<TWeakObjectPtr<UTextRenderComponent>> LabelOutline; // dark copies round the label = its backing
		FTSTicker::FDelegateHandle LabelTicker;

		bool bRealtimeOverride = false;
		FEditorViewportClient* RealtimeClient = nullptr;
	};

	FState& State()
	{
		static FState S;
		return S;
	}

	/** Pushes the outline post-process material into every view while an outline look has something to outline. */
	class FGhostOutlineViewExtension : public FSceneViewExtensionBase
	{
	public:
		FGhostOutlineViewExtension(const FAutoRegister& AutoRegister) : FSceneViewExtensionBase(AutoRegister) {}

		virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
		virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override {}
		virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override
		{
			FState& S = State();
			if ((S.AppliedLook == 2 || S.AppliedLook == 3) && S.Outline.IsValid() && S.Groups.Num() > 0)
			{
				S.Outline->OverrideBlendableSettings(InView, 1.0f);
			}
		}
	};

	// ------------------------------------------------------------------------------------------- materials (in code)

	UMaterialExpressionCustom* AddCustom(UMaterial* M, ECustomMaterialOutputType Type, const FString& Code)
	{
		UMaterialExpressionCustom* E = NewObject<UMaterialExpressionCustom>(M);
		E->Material = M;
		E->OutputType = Type;
		E->Code = Code;
		E->Description = TEXT("TheatreGhostLook");
		E->Inputs.Reset();
		M->GetExpressionCollection().AddExpression(E);
		return E;
	}

	UMaterial* NewTransientMaterial(const TCHAR* Name)
	{
		UMaterial* M = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), FName(Name)), RF_Transient);
		M->SetUsageByFlag(MATUSAGE_SkeletalMesh, true);
		M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
		M->SetUsageByFlag(MATUSAGE_Nanite, true);
		return M;
	}

	void Compile(UMaterial* M)
	{
		M->PreEditChange(nullptr);
		M->PostEditChange();
		if (FMaterialResource* R = M->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			R->FinishCompilation();
		}
	}

	FString Float3(const FLinearColor& C, float Scale = 1.0f)
	{
		return FString::Printf(TEXT("float3(%.4f, %.4f, %.4f)"), C.R * Scale, C.G * Scale, C.B * Scale);
	}

	void BuildMaterials()
	{
		// No shaders without a renderer (-nullrhi automation, commandlets): stencils and the label still work.
		if (!FApp::CanEverRender())
		{
			return;
		}
		FState& S = State();
		const double LoF = GhostStencilMin - 0.5, HiF = HoverStencil + 0.5, HotF = HoverStencil - 0.5;
		const FString Fresnel = TEXT("float F = pow(1.0 - saturate(abs(dot(normalize(Parameters.WorldNormal), Parameters.CameraVector))), 3.0);\n");

		if (!S.Translucent.IsValid())
		{
			// (A) unlit translucent: a faint core plus a bright fresnel rim.
			UMaterial* M = NewTransientMaterial(TEXT("M_TheatreGhost_Translucent"));
			M->BlendMode = BLEND_Translucent;
			M->SetShadingModel(MSM_Unlit);
			M->TwoSided = true;
			UMaterialExpressionCustom* Emissive = AddCustom(M, CMOT_Float3,
				Fresnel + FString::Printf(TEXT("return %s * (0.45 + 1.6 * F);"), *Float3(GHue)));
			UMaterialExpressionCustom* Opacity = AddCustom(M, CMOT_Float1, Fresnel + TEXT("return saturate(0.22 + 0.55 * F);"));
			M->GetEditorOnlyData()->EmissiveColor.Connect(0, Emissive);
			M->GetEditorOnlyData()->Opacity.Connect(0, Opacity);
			Compile(M);
			S.Translucent.Reset(M);
		}
		if (!S.Opaque.IsValid())
		{
			// (B) opaque, lit, flat proposal hue; a small emissive floor + rim so it never goes black in shade. Two-sided:
			// a kit plane must read from below too, and an inward-wound kit mesh still shows.
			UMaterial* M = NewTransientMaterial(TEXT("M_TheatreGhost_Opaque"));
			M->BlendMode = BLEND_Opaque;
			M->SetShadingModel(MSM_DefaultLit);
			M->TwoSided = true;
			UMaterialExpressionCustom* Base = AddCustom(M, CMOT_Float3, FString::Printf(TEXT("return %s;"), *Float3(GHue)));
			UMaterialExpressionCustom* Emissive = AddCustom(M, CMOT_Float3,
				Fresnel + FString::Printf(TEXT("return %s * (0.12 + 0.35 * F);"), *Float3(GHue)));
			UMaterialExpressionCustom* Rough = AddCustom(M, CMOT_Float1, TEXT("return 0.85;"));
			M->GetEditorOnlyData()->BaseColor.Connect(0, Base);
			M->GetEditorOnlyData()->EmissiveColor.Connect(0, Emissive);
			M->GetEditorOnlyData()->Roughness.Connect(0, Rough);
			Compile(M);
			S.Opaque.Reset(M);
		}
		if (S.Outline.IsValid() && !FMath::IsNearlyEqual(S.BuiltWidth, GOutlineWidthPx))
		{
			S.Outline.Reset(); // the width is compiled in
		}
		if (!S.Outline.IsValid())
		{
			// Post-process outline from the custom STENCIL (one id per group, so neighbouring / overlapping groups each get
			// their own edge). An edge whose ghost side is behind opaque scene depth is drawn dimmer (see-through outline).
			// Stencil 254 = the hovered group: its edge is drawn in the hot colour and its visible interior is tinted.
			UMaterial* M = NewTransientMaterial(TEXT("M_TheatreGhost_Outline"));
			M->MaterialDomain = MD_PostProcess;
			M->BlendableLocation = BL_SceneColorAfterTonemapping;
			M->SetShadingModel(MSM_Unlit);
			UMaterialExpressionCustom* Edge = AddCustom(M, CMOT_Float3, FString::Printf(TEXT(
				// After tonemapping the output (and PostProcessInput0) can be at a different size / offset than the scene
				// textures (screen percentage, upscaling): work in VIEWPORT UV and convert per texture.
				"float2 VUV = GetViewportUV(Parameters);\n"
				"float2 T = View.ViewSizeAndInvSize.zw * Width;\n"
				"float3 Base = SceneTextureLookup(ViewportUVToSceneTextureUV(VUV, 14), 14, false).rgb;\n"
				"float2 UV = ViewportUVToSceneTextureUV(VUV, 25);\n"
				"float S0r = SceneTextureLookup(UV, 25, false).r;\n"
				// Only the ghost band counts as a ghost: anything else (Matte View stamps, 0) reads as no stencil.
				"float S0 = (S0r > %.1f && S0r < %.1f) ? S0r : 0;\n"
				"float SD = SceneTextureLookup(UV, 1, false).r;\n"
				"float GhostD = S0 > 0.5 ? SceneTextureLookup(UV, 13, false).r : 1e30;\n"
				"float Edge = 0;\n"
				"float Hot = S0 > %.1f ? 1 : 0;\n"
				"float2 O[8] = { float2(1,0), float2(-1,0), float2(0,1), float2(0,-1), float2(0.7,0.7), float2(-0.7,0.7), float2(0.7,-0.7), float2(-0.7,-0.7) };\n"
				"for (int i = 0; i < 8; ++i)\n"
				"{\n"
				"    float2 SUV = ViewportUVToSceneTextureUV(saturate(VUV + O[i] * T), 25);\n"
				"    float Sr = SceneTextureLookup(SUV, 25, false).r;\n"
				"    float S = (Sr > %.1f && Sr < %.1f) ? Sr : 0;\n"
				"    if (abs(S - S0) > 0.5)\n"
				"    {\n"
				"        Edge = 1;\n"
				"        if (S > 0.5) { GhostD = min(GhostD, SceneTextureLookup(SUV, 13, false).r); }\n"
				"        if (S > %.1f) { Hot = 1; }\n"
				"    }\n"
				"}\n"
				"float Visible = (GhostD <= SD * 1.002 + 5.0) ? 1.0 : 0.35;\n"
				"float3 Col = lerp(%s, %s, Hot);\n"
				"float3 Out = lerp(Base, Col, Edge * Visible);\n"
				"float Inside = (S0 > %.1f && Edge < 0.5 && GhostD <= SD * 1.002 + 5.0) ? 0.22 : 0.0;\n"
				"return lerp(Out, %s, Inside);"), LoF, HiF, HotF, LoF, HiF, HotF, *Float3(GOutline), *Float3(GHotOutline), HotF, *Float3(GHotOutline)));
			// Real SceneTexture nodes wired in so the compiler binds every scene texture the HLSL reads.
			const ESceneTextureId Ids[] = { PPI_PostProcessInput0, PPI_SceneDepth, PPI_CustomDepth, PPI_CustomStencil };
			int32 Pin = 0;
			for (ESceneTextureId Id : Ids)
			{
				UMaterialExpressionSceneTexture* Tex = NewObject<UMaterialExpressionSceneTexture>(M);
				Tex->Material = M;
				Tex->SceneTextureId = Id;
				M->GetExpressionCollection().AddExpression(Tex);
				FCustomInput& In = Edge->Inputs.AddDefaulted_GetRef();
				In.InputName = FName(*FString::Printf(TEXT("Unused%d"), Pin++));
				In.Input.Connect(0, Tex);
			}
			UMaterialExpressionCustom* Width = AddCustom(M, CMOT_Float1, FString::Printf(TEXT("return %.3f;"), FMath::Max(0.5f, GOutlineWidthPx)));
			FCustomInput& WidthIn = Edge->Inputs.AddDefaulted_GetRef();
			WidthIn.InputName = TEXT("Width");
			WidthIn.Input.Connect(0, Width);
			M->GetEditorOnlyData()->EmissiveColor.Connect(0, Edge);
			Compile(M);
			S.Outline.Reset(M);
			S.BuiltWidth = GOutlineWidthPx;
		}
	}

	void EnsureHooks()
	{
		FState& S = State();
		if (!S.Extension.IsValid())
		{
			S.Extension = FSceneViewExtensions::NewExtension<FGhostOutlineViewExtension>();
		}
		if (!S.bExitHooked)
		{
			S.bExitHooked = true;
			// Release the render-side hooks and the transient materials before static destruction.
			FCoreDelegates::OnPreExit.AddLambda([]()
			{
				FState& St = State();
				St.Extension.Reset();
				St.Translucent.Reset();
				St.Opaque.Reset();
				St.Outline.Reset();
			});
		}
	}

	void RaiseCustomDepthForStencil()
	{
		// Same rule as Matte View (TheatreMatteView.cpp): the stencil is only kept in custom depth mode 3. Raising it
		// re-registers every component once, so it is done on first use and left on.
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth")))
		{
			if (Var->GetInt() < 3)
			{
				Var->Set(3, ECVF_SetByCode);
			}
		}
	}

	// ------------------------------------------------------------------------------------------- apply / restore

	void RestoreGroup(FGroup& G)
	{
		for (FSavedComponent& Saved : G.Components)
		{
			UPrimitiveComponent* C = Saved.Component.Get();
			if (!C)
			{
				continue;
			}
			if (Saved.bIsMesh)
			{
				UMeshComponent* Mesh = CastChecked<UMeshComponent>(C);
				Mesh->EmptyOverrideMaterials();
				for (int32 Slot = 0; Slot < Saved.OverrideMaterials.Num(); ++Slot)
				{
					if (Saved.OverrideMaterials[Slot])
					{
						Mesh->SetMaterial(Slot, Saved.OverrideMaterials[Slot]);
					}
				}
			}
			C->SetRenderCustomDepth(Saved.bRenderCustomDepth);
			C->SetCustomDepthStencilValue(Saved.CustomDepthStencilValue);
		}
	}

	int32 StencilFor(const FString& Key, const FGroup& G)
	{
		return (!Key.IsEmpty() && Key == State().Hovered) ? HoverStencil : G.Stencil;
	}

	void ApplyGroup(const FString& Key, FGroup& G, int32 Look)
	{
		FState& S = State();
		UMaterialInterface* Override = Look == 1 ? S.Translucent.Get() : (Look == 2 ? S.Opaque.Get() : nullptr);
		const bool bOutline = (Look == 2 || Look == 3);
		for (FSavedComponent& Saved : G.Components)
		{
			UPrimitiveComponent* C = Saved.Component.Get();
			if (!C)
			{
				continue;
			}
			if (Override && Saved.bIsMesh)
			{
				UMeshComponent* Mesh = CastChecked<UMeshComponent>(C);
				for (int32 Slot = 0; Slot < FMath::Max(1, Mesh->GetNumMaterials()); ++Slot)
				{
					Mesh->SetMaterial(Slot, Override);
				}
			}
			if (bOutline)
			{
				C->SetRenderCustomDepth(true);
				C->SetCustomDepthStencilValue(StencilFor(Key, G));
			}
		}
	}

	void DestroyLabel()
	{
		FState& S = State();
		if (S.LabelTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(S.LabelTicker);
			S.LabelTicker.Reset();
		}
		if (AActor* A = S.LabelActor.Get())
		{
			A->Destroy();
		}
		S.LabelActor.Reset();
		S.LabelText.Reset();
		S.LabelOutline.Reset();
	}

	FBox GroupBox(const FGroup& G)
	{
		FBox Box(ForceInit);
		for (const FSavedComponent& Saved : G.Components)
		{
			if (const UPrimitiveComponent* C = Saved.Component.Get())
			{
				Box += C->Bounds.GetBox();
			}
		}
		return Box;
	}

	// Label look (lead 2026-11-30: the first version was tiny, faint white on a pale ghost). The size is a fraction of the
	// camera distance, so it keeps a roughly constant screen size (~3 % of the viewport height at a 90 degree FOV).
	constexpr double LabelScreenFraction = 0.060;
	constexpr double LabelMinWorldSize = 8.0;
	// Eight dark copies, 6 % of the text height away in the label plane, are the outline / backing; the white text is in front.
	constexpr int32 LabelOutlineCopies = 8;
	constexpr double LabelOutlineOffsetFrac = 0.06;

	void PlaceText(UTextRenderComponent* T, const FVector& Where, const FRotator& Facing, float WorldSize)
	{
		T->SetWorldSize(WorldSize);
		T->SetWorldLocation(Where);
		T->SetWorldRotation(Facing); // text faces +X of the component
	}

	/** Every frame: the label sits ABOVE the hovered group's top face, turned to the camera, sized ~constant on screen. */
	bool TickLabel(float)
	{
		FState& S = State();
		UTextRenderComponent* T = S.LabelText.Get();
		const FGroup* G = S.Groups.Find(S.Hovered);
		FEditorViewportClient* Client = TheatreGhostLook::FindViewportClient();
		if (!T || !G || !Client)
		{
			return true;
		}
		const FBox Box = GroupBox(*G);
		if (!Box.IsValid)
		{
			return true;
		}
		const FVector Cam = Client->GetViewLocation();
		const FVector TopCentre(Box.GetCenter().X, Box.GetCenter().Y, Box.Max.Z);
		const double Dist = FVector::Dist(Cam, TopCentre);
		const float WorldSize = float(FMath::Max(LabelMinWorldSize, Dist * LabelScreenFraction));
		// Bottom-aligned text: its baseline sits a quarter of a line above the top face, so no glyph dips into the ghost.
		const FVector Anchor = TopCentre + FVector(0, 0, WorldSize * 0.25);
		const FRotator Facing = (Cam - Anchor).Rotation();
		PlaceText(T, Anchor, Facing, WorldSize);
		const FVector Right = FRotationMatrix(Facing).GetScaledAxis(EAxis::Y);
		const FVector Up = FRotationMatrix(Facing).GetScaledAxis(EAxis::Z);
		const FVector Away = -FRotationMatrix(Facing).GetScaledAxis(EAxis::X);
		int32 Index = 0;
		for (const TWeakObjectPtr<UTextRenderComponent>& Weak : S.LabelOutline)
		{
			if (UTextRenderComponent* O = Weak.Get())
			{
				const double Angle = 2.0 * PI * double(Index++) / double(LabelOutlineCopies);
				const double D = WorldSize * LabelOutlineOffsetFrac;
				PlaceText(O, Anchor + Right * (FMath::Cos(Angle) * D) + Up * (FMath::Sin(Angle) * D) + Away * (WorldSize * 0.02), Facing, WorldSize);
			}
		}
		return true;
	}

	UTextRenderComponent* NewLabelText(AActor* Actor, USceneComponent* Root, const FColor& Colour)
	{
		UTextRenderComponent* T = NewObject<UTextRenderComponent>(Actor, NAME_None, RF_Transient);
		T->SetMobility(EComponentMobility::Movable);
		T->SetTextRenderColor(Colour);
		T->SetHorizontalAlignment(EHTA_Center);
		T->SetVerticalAlignment(EVRTA_TextBottom);
		T->SetCastShadow(false);
		T->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		T->bSelectable = false;
		T->SetupAttachment(Root);
		T->RegisterComponent();
		Actor->AddInstanceComponent(T);
		return T;
	}

	/** One label, for the hovered group only (lead 2026-11-30: never all at once). */
	void UpdateLabel()
	{
		FState& S = State();
		const FGroup* G = S.Groups.Find(S.Hovered);
		if (!G || S.AppliedLook == 0)
		{
			DestroyLabel();
			return;
		}
		UTextRenderComponent* T = S.LabelText.Get();
		if (!T)
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return;
			}
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.bHideFromSceneOutliner = true;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Params.Name = MakeUniqueObjectName(World->PersistentLevel, AActor::StaticClass(), TEXT("TheatreGhostLabel"));
			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
			if (!Actor)
			{
				return;
			}
			USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transient);
			Root->SetMobility(EComponentMobility::Movable);
			Actor->SetRootComponent(Root);
			Root->RegisterComponent();
			S.LabelOutline.Reset();
			for (int32 i = 0; i < LabelOutlineCopies; ++i)
			{
				S.LabelOutline.Add(NewLabelText(Actor, Root, FColor(8, 8, 10)));
			}
			T = NewLabelText(Actor, Root, FColor::White);
			S.LabelActor = Actor;
			S.LabelText = T;
			S.LabelTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickLabel));
		}
		const FText Text = FText::FromString(G->Label);
		T->SetText(Text);
		for (const TWeakObjectPtr<UTextRenderComponent>& Weak : S.LabelOutline)
		{
			if (UTextRenderComponent* O = Weak.Get())
			{
				O->SetText(Text);
			}
		}
		TickLabel(0.f);
	}

	void ApplyAll(int32 Look)
	{
		FState& S = State();
		Look = FMath::Clamp(Look, 0, 3);
		for (TPair<FString, FGroup>& Pair : S.Groups)
		{
			RestoreGroup(Pair.Value);
		}
		if (S.Groups.Num() > 0 && Look != 0)
		{
			BuildMaterials();
			EnsureHooks();
			if (Look == 2 || Look == 3)
			{
				RaiseCustomDepthForStencil();
			}
		}
		S.AppliedLook = S.Groups.Num() > 0 ? Look : 0;
		for (TPair<FString, FGroup>& Pair : S.Groups)
		{
			ApplyGroup(Pair.Key, Pair.Value, S.AppliedLook);
		}
		UpdateLabel();
	}

	void OnLookChanged(IConsoleVariable*)
	{
		ApplyAll(GLook);
		UE_LOG(LogTheatreGhostLook, Log, TEXT("ghost look %d applied to %d group(s)"), State().AppliedLook, State().Groups.Num());
	}
}

namespace TheatreGhostLook
{
	using namespace TheatreGhostLookImpl;

	void SetGroup(const FString& Key, const FString& Label, const TArray<UPrimitiveComponent*>& Components)
	{
		FState& S = State();
		if (FGroup* Existing = S.Groups.Find(Key))
		{
			RestoreGroup(*Existing);
		}
		FGroup& G = S.Groups.FindOrAdd(Key);
		if (G.Components.Num() == 0 && G.Label.IsEmpty())
		{
			G.Stencil = S.NextStencil;
			S.NextStencil = GhostStencilMin + ((S.NextStencil - GhostStencilMin + 1) % (GhostStencilMax - GhostStencilMin + 1));
		}
		G.Label = Label;
		G.Components.Reset();
		for (UPrimitiveComponent* C : Components)
		{
			if (!C)
			{
				continue;
			}
			FSavedComponent& Saved = G.Components.AddDefaulted_GetRef();
			Saved.Component = C;
			Saved.bRenderCustomDepth = C->bRenderCustomDepth;
			Saved.CustomDepthStencilValue = C->CustomDepthStencilValue;
			if (UMeshComponent* Mesh = Cast<UMeshComponent>(C))
			{
				Saved.bIsMesh = true;
				Saved.OverrideMaterials = Mesh->OverrideMaterials;
			}
		}
		if (S.AppliedLook == 0 && GLook != 0)
		{
			ApplyAll(GLook); // first group: builds materials and hooks
		}
		else
		{
			ApplyGroup(Key, G, S.AppliedLook);
			if (Key == S.Hovered)
			{
				UpdateLabel();
			}
		}
	}

	void RemoveGroup(const FString& Key)
	{
		FState& S = State();
		if (FGroup* G = S.Groups.Find(Key))
		{
			RestoreGroup(*G);
			S.Groups.Remove(Key);
		}
		if (S.Hovered == Key)
		{
			S.Hovered.Reset();
			UpdateLabel();
		}
		if (S.Groups.Num() == 0)
		{
			S.AppliedLook = 0;
			DestroyLabel();
		}
	}

	void ClearAll()
	{
		FState& S = State();
		for (TPair<FString, FGroup>& Pair : S.Groups)
		{
			RestoreGroup(Pair.Value);
		}
		S.Groups.Reset();
		S.Hovered.Reset();
		S.AppliedLook = 0;
		DestroyLabel();
	}

	bool HasGroup(const FString& Key)
	{
		return State().Groups.Contains(Key);
	}

	int32 NumGroups()
	{
		return State().Groups.Num();
	}

	void SetHovered(const FString& Key)
	{
		FState& S = State();
		const FString Next = S.Groups.Contains(Key) ? Key : FString();
		if (Next == S.Hovered)
		{
			return;
		}
		const FString Prev = S.Hovered;
		S.Hovered = Next;
		for (const FString& Touched : {Prev, Next})
		{
			if (FGroup* G = S.Groups.Find(Touched))
			{
				ApplyGroup(Touched, *G, S.AppliedLook);
			}
		}
		UpdateLabel();
	}

	FString GetHovered()
	{
		return State().Hovered;
	}

	FString GetVisibleLabel()
	{
		const UTextRenderComponent* T = State().LabelText.Get();
		return T ? T->Text.ToString() : FString();
	}

	int32 GetAppliedLook()
	{
		return State().AppliedLook;
	}

	bool EnsureMaterials()
	{
		BuildMaterials();
		EnsureHooks();
		FState& S = State();
		bool bReady = true;
		for (UMaterial* M : {S.Translucent.Get(), S.Opaque.Get(), S.Outline.Get()})
		{
			bReady &= M && !M->IsCompilingOrHadCompileError(GMaxRHIShaderPlatform);
		}
		return bReady;
	}

	FBox GetGroupBounds(const FString& Key)
	{
		const FGroup* G = State().Groups.Find(Key);
		return G ? GroupBox(*G) : FBox(ForceInit);
	}

	int32 GetGroupStencil(const FString& Key)
	{
		const FGroup* G = State().Groups.Find(Key);
		if (!G)
		{
			return -1;
		}
		for (const FSavedComponent& Saved : G->Components)
		{
			if (const UPrimitiveComponent* C = Saved.Component.Get())
			{
				return C->CustomDepthStencilValue;
			}
		}
		return -1;
	}

	FEditorViewportClient* FindViewportClient()
	{
		if (!GEditor)
		{
			return nullptr;
		}
		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		const FViewport* Active = GEditor->GetActiveViewport();
		FEditorViewportClient* Best = nullptr;
		int64 BestArea = 0;
		for (FEditorViewportClient* C : GEditor->GetAllViewportClients())
		{
			if (!C || !C->Viewport || !C->IsPerspective() || C->GetWorld() != EditorWorld)
			{
				continue;
			}
			const FIntPoint Size = C->Viewport->GetSizeXY();
			const int64 Area = int64(Size.X) * Size.Y;
			if (Area <= 0)
			{
				continue;
			}
			if (C->Viewport == Active)
			{
				return C;
			}
			if (Area > BestArea)
			{
				Best = C;
				BestArea = Area;
			}
		}
		return Best;
	}
}

// ----------------------------------------------------------------------------------------------- test support

bool UTheatreGhostLookLibrary::SetViewportCamera(const FVector& Location, const FRotator& Rotation)
{
	FEditorViewportClient* Client = TheatreGhostLook::FindViewportClient();
	if (!Client)
	{
		return false;
	}
	TheatreGhostLookImpl::FState& S = TheatreGhostLookImpl::State();
	if (!S.bRealtimeOverride)
	{
		Client->AddRealtimeOverride(true, NSLOCTEXT("TheatreGhostLook", "Realtime", "Theatre ghost capture"));
		S.bRealtimeOverride = true;
		S.RealtimeClient = Client;
	}
	Client->SetViewLocation(Location);
	Client->SetViewRotation(Rotation);
	Client->Invalidate();
	return true;
}

void UTheatreGhostLookLibrary::ReleaseViewportCamera()
{
	TheatreGhostLookImpl::FState& S = TheatreGhostLookImpl::State();
	if (S.bRealtimeOverride && S.RealtimeClient && TheatreGhostLook::FindViewportClient() == S.RealtimeClient)
	{
		S.RealtimeClient->RemoveRealtimeOverride(NSLOCTEXT("TheatreGhostLook", "Realtime", "Theatre ghost capture"), false);
	}
	S.bRealtimeOverride = false;
	S.RealtimeClient = nullptr;
}

FString UTheatreGhostLookLibrary::CaptureViewport(const FString& PngPath)
{
	FEditorViewportClient* Client = TheatreGhostLook::FindViewportClient();
	if (!Client || !Client->Viewport)
	{
		return TEXT("FAIL no perspective editor viewport on the editor world");
	}
	TArray<FColor> Pixels;
	const FIntPoint Size = Client->Viewport->GetSizeXY();
	if (!Client->Viewport->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y)
	{
		return FString::Printf(TEXT("FAIL ReadPixels (%d pixels for %dx%d)"), Pixels.Num(), Size.X, Size.Y);
	}
	for (FColor& P : Pixels)
	{
		P.A = 255;
	}
	TArray64<uint8> Png;
	FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PngPath), true);
	if (!FFileHelper::SaveArrayToFile(Png, *PngPath))
	{
		return FString::Printf(TEXT("FAIL could not write %s"), *PngPath);
	}
	return FString::Printf(TEXT("OK %dx%d frame %llu look %d hovered '%s'"), Size.X, Size.Y, (unsigned long long)GFrameCounter,
		TheatreGhostLook::GetAppliedLook(), *TheatreGhostLook::GetHovered());
}

bool UTheatreGhostLookLibrary::EnsureGhostMaterials()
{
	return TheatreGhostLook::EnsureMaterials();
}
