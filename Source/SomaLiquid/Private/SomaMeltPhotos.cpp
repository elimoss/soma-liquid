#include "SomaMeltPhotos.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SomaLiquidLog.h"
#include "SomaMeltStands.h"
#include "TextureResource.h"

static TAutoConsoleVariable<int32> CVarSomaMeltPhotos(TEXT("soma.MeltPhotos"), 0,
	TEXT("1: whatever something that melts was photographed as (USomaMeltComponent) is written into the project's Saved/SomaMelt, with all its numbers (EXR), and the log says what each comes to on the average."));

/** For looking at them: each sheet in a file, and its mean in the log. */
static void SomaMeltTells(const FSomaMeltPhotos& Photos)
{
	static int32 Count = 0;
	++Count;
	const TPair<const TCHAR*, UTextureRenderTarget2D*> Each[] = { { TEXT("colour"), Photos.Colour }, { TEXT("relief"), Photos.Relief }, { TEXT("deep"), Photos.Deep }, { TEXT("rest"), Photos.Rest } };
	for (const TPair<const TCHAR*, UTextureRenderTarget2D*>& One : Each)
	{
		FImage As;
		if (!One.Value || !FImageUtils::GetRenderTargetImage(One.Value, As))
		{
			continue;
		}
		const FString Name = FPaths::ProjectSavedDir() / FString::Printf(TEXT("SomaMelt/%02d_%s.exr"), Count, One.Key);
		FImageUtils::SaveImageByExtension(*Name, As);
		FImage Numbers;
		As.CopyTo(Numbers, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		FVector4 Sum(0.0, 0.0, 0.0, 0.0);
		for (const FLinearColor& Texel : Numbers.AsRGBA32F())
		{
			Sum += FVector4(Texel.R, Texel.G, Texel.B, Texel.A);
		}
		Sum /= double(FMath::Max<int64>(Numbers.AsRGBA32F().Num(), 1));
		UE_LOG(LogSomaLiquid, Display, TEXT("photograph %s: %d by %d, on the average %.4f %.4f %.4f %.4f; %s"), One.Key, int32(As.SizeX), int32(As.SizeY), Sum.X, Sum.Y, Sum.Z, Sum.W, *Name);
	}
}

/** One of the sides that a thing is seen from: the way out of it, and what is up in its photograph. (SomaMeltedSide in SomaMelted.ush has the same.) */
static void SomaMeltSide(int32 Side, FVector& OutOut, FVector& OutUp)
{
	static const FVector Ways[3] = { FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector };
	OutOut = Side % 2 != 0 ? -Ways[Side / 2] : Ways[Side / 2];
	OutUp = Side < 2 ? FVector::XAxisVector : FVector::ZAxisVector;
}

static UTextureRenderTarget2D* SomaMeltSheet(UObject* Outer, const FIntPoint& Points, ETextureRenderTargetFormat Format, bool bMips)
{
	UTextureRenderTarget2D* Made = NewObject<UTextureRenderTarget2D>(Outer, NAME_None, RF_Transient);
	Made->RenderTargetFormat = Format;
	Made->ClearColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Made->AddressX = TA_Clamp;
	Made->AddressY = TA_Clamp;
	// (seen as finely, near and at a slant, as the textures are that the thing itself was drawn with)
	Made->bAutoGenerateMips = bMips;
	Made->LODGroup = TEXTUREGROUP_World;
	Made->Filter = bMips ? TF_Default : TF_Bilinear;
	Made->InitAutoFormat(Points.X, Points.Y);
	Made->UpdateResourceImmediate(true);
	return Made;
}

/** One side's photograph is laid on the sheet of all six, with its corner there. In its turn: what is drawn into it after this is another side's. */
static void SomaMeltPastes(UTextureRenderTarget2D* Side, UTextureRenderTarget2D* Sheet, const FIntPoint& At)
{
	const FTextureRenderTargetResource* Is = Side->GameThread_GetRenderTargetResource();
	const FTextureRenderTargetResource* Onto = Sheet->GameThread_GetRenderTargetResource();
	if (!Is || !Onto)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaMeltPastes)([Is, Onto, At, Size = FIntPoint(Side->SizeX, Side->SizeY)](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		FRHICopyTextureInfo What;
		What.Size = FIntVector(Size.X, Size.Y, 1);
		What.DestPosition = FIntVector(At.X, At.Y, 0);
		AddCopyTexturePass(GraphBuilder, RegisterExternalTexture(GraphBuilder, Is->GetRenderTargetTexture(), TEXT("SomaMeltSide")), RegisterExternalTexture(GraphBuilder, Onto->GetRenderTargetTexture(), TEXT("SomaMeltSheet")), What);
		GraphBuilder.Execute();
	});
}

UMaterialInterface* FSomaMeltPhotos::Hands()
{
	static TWeakObjectPtr<UMaterialInterface> Loaded;
	if (!Loaded.IsValid())
	{
		Loaded = LoadObject<UMaterialInterface>(nullptr, TEXT("/SomaLiquid/Liquid/M_SomaLiquidPhotoRest.M_SomaLiquidPhotoRest"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Loaded.IsValid())
		{
			// (It is drawn through once only. In the editor, where materials are made ready as they are first drawn, that once would come out without it.)
			Loaded->EnsureIsComplete();
		}
	}
	return Loaded.Get();
}

bool FSomaMeltPhotos::IsAllThere(UPrimitiveComponent& Of, bool bNow)
{
	const bool bTells = CVarSomaMeltPhotos.GetValueOnGameThread() != 0;
	bool bAll = !Of.IsPSOPrecaching();
	if (!bAll && bTells)
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("photographs wait for the pipelines of %s"), *Of.GetName());
	}
	TArray<UMaterialInterface*> Materials;
	Of.GetUsedMaterials(Materials);
	for (UMaterialInterface* Each : Materials)
	{
		if (!Each)
		{
			continue;
		}
#if WITH_EDITOR
		// (An instance says that it is ready while the material that it is one of is not: so what both are drawn with is asked.)
		if (FMaterialResource* Its = Each->GetMaterialResource(GMaxRHIShaderPlatform); Its && !Its->IsGameThreadShaderMapComplete())
		{
			if (bNow)
			{
				Each->EnsureIsComplete();
			}
			else
			{
				if (bTells)
				{
					UE_LOG(LogSomaLiquid, Display, TEXT("photographs wait for %s to be made (%s)"), *Each->GetName(), Its->IsCompilationFinished() ? TEXT("nobody makes it") : TEXT("it is being made"));
				}
				// (In the editor one is made as it is first drawn, and by nobody before that. What it lacks is asked for, and it stays the one that it is: told to be made ready anew, UMaterialInterface::CacheShaders, it is
				// another one from then on, and what already stands in the level is drawn once more by what has gone with the one before. That ends the program.)
				if (Its->IsCompilationFinished())
				{
					Its->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
				}
				bAll = false;
			}
		}
#endif
		TArray<UTexture*> Pictures;
		Each->GetUsedTextures(Pictures);
		for (UTexture* Picture : Pictures)
		{
			if (Picture && Picture->IsStreamable() && !Picture->IsFullyStreamedIn())
			{
				if (bTells)
				{
					UE_LOG(LogSomaLiquid, Display, TEXT("photographs wait for the picture %s of %s"), *Picture->GetName(), *Each->GetName());
				}
				Picture->SetForceMipLevelsToBeResident(5.f);
				bAll = false;
			}
		}
	}
	return bAll;
}

/** Whether its material says of its points that they lie further off than its mesh does. */
static bool SomaMeltDrawsDeeper(const UPrimitiveComponent& Of)
{
	TArray<UMaterialInterface*> Materials;
	Of.GetUsedMaterials(Materials);
	return Materials.ContainsByPredicate([](const UMaterialInterface* Each)
	{
		const FMaterialResource* Its = Each ? Each->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
		return Its && Its->MaterialUsesPixelDepthOffset_GameThread();
	});
}

bool FSomaMeltPhotos::Begin(USceneComponent* By, const FWhat& InWhat, TObjectPtr<USceneCaptureComponent2D>& Camera)
{
	AActor* Owner = By ? By->GetOwner() : nullptr;
	if (!Owner || !FApp::CanEverRender() || InWhat.Of.Num() == 0)
	{
		return false;
	}
	What = InWhat;
	Next = 0;
	if (!Camera)
	{
		Camera = NewObject<USceneCaptureComponent2D>(Owner, NAME_None, RF_Transient);
		Camera->bCaptureEveryFrame = false;
		Camera->bCaptureOnMovement = false;
		// (without a state of its own a camera passes over the material that the last of the photographs is taken through: UMaterialInterface::OverrideBlendableSettings)
		Camera->bAlwaysPersistRenderingState = true;
		Camera->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Camera->ProjectionType = ECameraProjectionMode::Orthographic;
		Camera->bAutoCalculateOrthoPlanes = false;
		Camera->bUpdateOrthoPlanes = false;
		// (as fine as it is made, however far off the camera thinks it is)
		Camera->LODDistanceFactor = 0.01f;
		// Its colour and its relief are all that is wanted: nothing that has to do with light, air or a lens.
		FEngineShowFlags& Shows = Camera->ShowFlags;
		Shows.SetAntiAliasing(false);
		Shows.SetMotionBlur(false);
		Shows.SetBloom(false);
		Shows.SetFog(false);
		Shows.SetVolumetricFog(false);
		Shows.SetAtmosphere(false);
		Shows.SetDynamicShadows(false);
		Shows.SetSkyLighting(false);
		Shows.SetAmbientOcclusion(false);
		Shows.SetLumenGlobalIllumination(false);
		Shows.SetLumenReflections(false);
		Shows.SetReflectionEnvironment(false);
		Shows.SetTranslucency(false);
		Shows.SetParticles(false);
		Shows.SetDeferredLighting(false);
		Shows.SetDepthOfField(false);
		Shows.SetEyeAdaptation(false);
		Camera->SetUsingAbsoluteLocation(true);
		Camera->SetUsingAbsoluteRotation(true);
		Camera->SetUsingAbsoluteScale(true);
		Camera->RegisterComponent();
	}
	// From above it is a sheet as long and as wide as the thing. Its six sides are squares of one size, three of them across and two down, and what is beside a side in its square stays empty.
	Sides = What.bFromAbove ? 1 : 6;
	What.Half = What.Half.ComponentMax(FVector3f(Least));
	const FVector Half(What.Half);
	const double Points = FMath::Min(double(What.PointsACm), 0.5 * double(What.MostPoints) / (Sides > 1 ? Half.GetMax() : FMath::Max(Half.X, Half.Y)));
	const auto Across = [Points](double Broad) { return FMath::Max(FMath::RoundToInt32(2.0 * Broad * Points), 16); };
	Size = Sides > 1 ? FIntPoint(Across(Half.GetMax())) : FIntPoint(Across(Half.Y), Across(Half.X));
	const FIntPoint Sheet = Sides > 1 ? FIntPoint(3 * Size.X, 2 * Size.Y) : Size;
	// (What a material says of its colour, and of the rest, the engine itself keeps in eight bits a number, the colour finer where it is dark: in as many nothing of it is lost. The way that it faces goes below nought.)
	const auto Lays = [&](int32 Kind, ETextureRenderTargetFormat Format, bool bMips)
	{
		First[Kind] = Sides > 1 ? SomaMeltSheet(By, Size, Format, false) : nullptr;
		return SomaMeltSheet(By, Sheet, Format, bMips);
	};
	Colour = Lays(0, RTF_RGBA8_SRGB, true);
	Relief = Lays(1, RTF_RGBA16f, true);
	Deep = Lays(2, RTF_R16f, false);
	// (What else the thing's material says isn't among what a camera can be asked for. A material of the plugin's lets it through, in place of what would make a picture of the light.)
	Rest = Hands() ? Lays(3, RTF_RGBA8, true) : nullptr;
	Stands.Reset();
	if (const UPrimitiveComponent* Of = What.Of[0].Get(); Of && SomaMeltDrawsDeeper(*Of))
	{
		Stands = MakeShared<FSomaMeltStands, ESPMode::ThreadSafe>();
		Stands->Most = What.Deepest;
		for (int32 k = 0; k < 3; ++k)
		{
			Tries[k] = SomaMeltSheet(By, FIntPoint(Stands->Points), k < 2 ? RTF_RGBA16f : RTF_R32f, false);
		}
	}
	return true;
}

void FSomaMeltPhotos::TakesTry(USceneCaptureComponent2D& Camera, int32 Which)
{
	// Its widest side, or the upper one; and of that a square in the middle.
	const FVector Half(What.Half);
	const FVector Wide3(Half.Y * Half.Z, Half.X * Half.Z, Half.X * Half.Y);
	const int32 Side = Sides == 1 || Wide3.Z >= FMath::Max(Wide3.X, Wide3.Y) ? 0 : Wide3.X >= Wide3.Y ? 2 : 4;
	FVector Way, Up;
	SomaMeltSide(Side, Way, Up);
	const FVector Right = FVector::CrossProduct(Up, -Way);
	const double Rises = Half.Dot(Way.GetAbs()) + double(What.Beyond);
	Stands->Half = float(FMath::Min3(Half.Dot(Right.GetAbs()), Half.Dot(Up.GetAbs()), 60.0));
	Stands->Off = Stands->Half + float(UE_DOUBLE_SQRT_2 * Rises) + 5.f;
	const bool bAslant = Which > 0;
	const FVector From = bAslant ? (Way + Up) * UE_DOUBLE_INV_SQRT_2 : Way, Upward = bAslant ? (Up - Way) * UE_DOUBLE_INV_SQRT_2 : Up;
	const double Off = bAslant ? double(Stands->Off) : Rises;
	const FQuat Turn = What.Where.GetRotation();
	Camera.SetWorldLocationAndRotation(What.Where.GetLocation() + Turn.RotateVector(From) * Off, FRotationMatrix::MakeFromXZ(Turn.RotateVector(-From), Turn.RotateVector(Upward)).ToQuat());
	Camera.OrthoWidth = 2.f * Stands->Half;
	Camera.MaxViewDistanceOverride = float(2.0 * Off);
	Camera.TextureTarget = Tries[Which];
	Camera.CaptureSource = Which < 2 ? SCS_BaseColor : SCS_SceneDepth;
	Camera.CaptureScene();
	if (Which == 2)
	{
		Stands->Asks(Tries);
	}
}

bool FSomaMeltPhotos::Takes(USceneCaptureComponent2D* Camera, int32 Many)
{
	if (!Camera || !Colour)
	{
		return true;
	}
	struct FEach
	{
		UTextureRenderTarget2D* Sheet;
		UTextureRenderTarget2D* First;
		ESceneCaptureSource Source;
	};
	const FEach Each[] = { { Colour, First[0], SCS_BaseColor }, { Relief, First[1], SCS_Normal }, { Deep, First[2], SCS_SceneDepth }, { Rest, First[3], SCS_FinalColorHDR } };
	constexpr int32 Kinds = UE_ARRAY_COUNT(Each);
	const FVector Half(What.Half);
	const FQuat Turn = What.Where.GetRotation();
	Camera->ShowOnlyComponents.Reset();
	for (const TWeakObjectPtr<UPrimitiveComponent>& One : What.Of)
	{
		if (One.IsValid())
		{
			Camera->ShowOnlyComponents.Add(One);
		}
	}
	const int32 Square = Sides * Kinds, All = Square + (Stands ? 3 : 0);
	for (; Next < All && Many > 0; ++Next)
	{
		if (Next >= Square)
		{
			--Many;
			TakesTry(*Camera, Next - Square);
			continue;
		}
		const int32 Side = Next / Kinds;
		const FEach& Now = Each[Next % Kinds];
		if (!Now.Sheet)
		{
			continue;
		}
		--Many;
		FVector Way, Up;
		SomaMeltSide(Side, Way, Up);
		const FVector Right = FVector::CrossProduct(Up, -Way);
		const double Off = Half.Dot(Way.GetAbs()) + double(What.Beyond);
		Camera->SetWorldLocationAndRotation(What.Where.GetLocation() + Turn.RotateVector(Way) * Off, FRotationMatrix::MakeFromXZ(Turn.RotateVector(-Way), Turn.RotateVector(Up)).ToQuat());
		Camera->OrthoWidth = float(2.0 * (Sides > 1 ? FMath::Max(Half.Dot(Right.GetAbs()), Half.Dot(Up.GetAbs())) : Half.Dot(Right.GetAbs())));
		Camera->MaxViewDistanceOverride = float(2.0 * Off);
		Camera->TextureTarget = Sides > 1 ? Now.First : Now.Sheet;
		Camera->CaptureSource = Now.Source;
		const bool bThrough = Now.Sheet == Rest;
		if (bThrough)
		{
			Camera->PostProcessSettings.AddBlendable(Hands(), 1.f);
		}
		Camera->CaptureScene();
		if (bThrough)
		{
			Camera->PostProcessSettings.WeightedBlendables.Array.Reset();
		}
		if (Sides > 1)
		{
			SomaMeltPastes(Now.First, Now.Sheet, FIntPoint((Side % 3) * Size.X, (Side / 3) * Size.Y));
		}
	}
	Camera->TextureTarget = nullptr;
	Camera->ShowOnlyComponents.Reset();
	if (Next < All)
	{
		return false;
	}
	if (Sides > 1)
	{
		// (and the smaller sizes of a sheet, for when it is seen from afar, once all of it is there)
		for (UTextureRenderTarget2D* One : { Colour, Relief, Rest })
		{
			if (One)
			{
				One->UpdateResourceImmediate(false);
			}
		}
	}
	if (CVarSomaMeltPhotos.GetValueOnGameThread() != 0)
	{
		SomaMeltTells(*this);
	}
	return true;
}
