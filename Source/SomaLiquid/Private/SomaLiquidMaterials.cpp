#include "SomaLiquidMaterials.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "RenderingThread.h"
#include "SomaFluidGpu.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaLiquidLog.h"
#include "SomaMeltPhotos.h"
#include "UObject/UnrealType.h"

UMaterialInterface* USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface Surface)
{
	static const TCHAR* const Paths[] =
	{
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidLoose.M_SomaLiquidLoose"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidFilm.M_SomaLiquidFilm"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidFilmOver.M_SomaLiquidFilmOver"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidPool.M_SomaLiquidPool"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidBead.M_SomaLiquidBead"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidFilmMap.M_SomaLiquidFilmMap"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidMixed.M_SomaLiquidMixed"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidTwin.M_SomaLiquidTwin"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidTwinMixed.M_SomaLiquidTwinMixed"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidTwinPool.M_SomaLiquidTwinPool"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidMelted.M_SomaLiquidMelted"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidIce.M_SomaLiquidIce"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidLayer.M_SomaLiquidLayer"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidWorn.M_SomaLiquidWorn"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidRime.M_SomaLiquidRime"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidMetal.M_SomaLiquidMetal"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidMetalPool.M_SomaLiquidMetalPool"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidWornMetal.M_SomaLiquidWornMetal"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidColumn.M_SomaLiquidColumn"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidBubble.M_SomaLiquidBubble"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidWithin.M_SomaLiquidWithin"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidThick.M_SomaLiquidThick"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidColumnTwoLooks.M_SomaLiquidColumnTwoLooks"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidCurrent.M_SomaLiquidCurrent"),
		TEXT("/SomaLiquid/Liquid/M_SomaLiquidCurrentIce.M_SomaLiquidCurrentIce"),
	};
	static TWeakObjectPtr<UMaterialInterface> Loaded[UE_ARRAY_COUNT(Paths)];
	const int32 Which = FMath::Clamp(int32(Surface), 0, int32(UE_ARRAY_COUNT(Paths)) - 1);
	// (in content from before these were there, what does it as well as it can)
	const ESomaLiquidSurface Instead = Surface == ESomaLiquidSurface::WornMetal ? ESomaLiquidSurface::Worn : Surface == ESomaLiquidSurface::Worn || Surface == ESomaLiquidSurface::Metal || Surface == ESomaLiquidSurface::Column ? ESomaLiquidSurface::Loose
		: Surface == ESomaLiquidSurface::MetalPool ? ESomaLiquidSurface::Pool : Surface == ESomaLiquidSurface::ColumnTwoLooks ? ESomaLiquidSurface::Column : Surface;
	if (Instead != Surface)
	{
		static TOptional<bool> Has[UE_ARRAY_COUNT(Paths)];
		if (!Has[Which].IsSet())
		{
			Has[Which] = FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(FString(Paths[Which])));
		}
		if (!Has[Which].GetValue())
		{
			return BaseMaterial(Instead);
		}
	}
	if (!Loaded[Which].IsValid())
	{
		Loaded[Which] = LoadObject<UMaterialInterface>(nullptr, Paths[Which], nullptr, LOAD_NoWarn);
		if (static bool bSaid = false; !Loaded[Which].IsValid() && !bSaid)
		{
			bSaid = true;
			UE_LOG(LogSomaLiquid, Warning, TEXT("The plugin's liquid material %s is not there (Plugins/SomaLiquid/Content/Liquid; made by -run=SomaLiquidLooks): liquid that has no material of the game's own is drawn in the engine's default."), Paths[Which]);
		}
	}
	return Loaded[Which].Get();
}

UMaterialInterface* USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface Surface, const FSomaLiquidLook& Look)
{
	if (Look.Metal > 0.5f)
	{
		Surface = Surface == ESomaLiquidSurface::Loose || Surface == ESomaLiquidSurface::Column || Surface == ESomaLiquidSurface::ColumnTwoLooks ? ESomaLiquidSurface::Metal : Surface == ESomaLiquidSurface::Pool ? ESomaLiquidSurface::MetalPool : Surface == ESomaLiquidSurface::Worn ? ESomaLiquidSurface::WornMetal : Surface;
	}
	return BaseMaterial(Surface);
}

/** Each number of a look is the parameter of its name, or of that with something before it. */
static void SomaLiquidMaterialsSets(UMaterialInstanceDynamic& To, const FSomaLiquidLook& Look, const TCHAR* Before)
{
	for (TFieldIterator<FProperty> It(FSomaLiquidLook::StaticStruct()); It; ++It)
	{
		const FName Name = *Before ? FName(*(FString(Before) + It->GetName())) : It->GetFName();
		if (const FFloatProperty* Number = CastField<FFloatProperty>(*It))
		{
			To.SetScalarParameterValue(Name, Number->GetPropertyValue_InContainer(&Look));
		}
		else if (const FStructProperty* Colour = CastField<FStructProperty>(*It); Colour && Colour->Struct == TBaseStructure<FLinearColor>::Get())
		{
			To.SetVectorParameterValue(Name, *Colour->ContainerPtrToValuePtr<FLinearColor>(&Look));
		}
	}
}

void USomaLiquidMaterials::ApplySecondLook(UMaterialInstanceDynamic* To, const FSomaLiquidLook& Look)
{
	if (To)
	{
		SomaLiquidMaterialsSets(*To, Look, TEXT("Second"));
	}
}

void USomaLiquidMaterials::ApplyLook(UMaterialInstanceDynamic* To, const FSomaLiquidLook& Look, bool bLeft, bool bShallow)
{
	if (!To)
	{
		return;
	}
	SomaLiquidMaterialsSets(*To, Look, TEXT(""));
	if (bLeft)
	{
		To->SetScalarParameterValue(TEXT("CoatShows"), Look.CoatShowsLeft);
	}
	// (a floor that is barely covered: a ring a few millimetres high shows on it as a wader's wave does on a pool)
	To->SetScalarParameterValue(TEXT("RidesShow"), bShallow ? 14.f : 1.f);
	if (bShallow)
	{
		To->SetScalarParameterValue(TEXT("PoolCovers"), Look.PoolCoversShallow);
		To->SetScalarParameterValue(TEXT("PoolCoversBroken"), Look.PoolCoversBrokenShallow);
		To->SetScalarParameterValue(TEXT("PoolSeenInto"), Look.PoolSeenIntoShallow);
	}
	if (Look.Metal > 0.5f && To->Parent == BaseMaterial(ESomaLiquidSurface::Ice) && BaseMaterial(ESomaLiquidSurface::MetalPool) != BaseMaterial(ESomaLiquidSurface::Pool))
	{
		// (the ice on a solid pool lies right on that, and nothing is thrown back by it but the light of lamps: so it is only the frost and the cracks, and what the pool mirrors is seen through it wherever there are none)
		for (const TCHAR* const Each : { TEXT("Metal"), TEXT("PoolCovers"), TEXT("PoolCoversBroken") })
		{
			To->SetScalarParameterValue(Each, 0.f);
		}
		To->SetVectorParameterValue(TEXT("PoolTakes"), FLinearColor(0.f, 0.f, 0.f));
	}
}

UMaterialInstanceDynamic* USomaLiquidMaterials::MakeMaterial(UObject* Outer, ESomaLiquidSurface Surface, const FSomaLiquidLook& Look, bool bLeft, bool bShallow)
{
	UMaterialInterface* Base = MaterialFor(Surface, Look);
	UMaterialInstanceDynamic* Made = Base ? UMaterialInstanceDynamic::Create(Base, Outer) : nullptr;
	ApplyLook(Made, Look, bLeft, bShallow);
	return Made;
}

void USomaLiquidMaterials::MakesReady(USceneComponent* On, const FVector& At, bool bMelted, TConstArrayView<UPrimitiveComponent*> Melts)
{
	if (!On || !On->GetOwner() || !FApp::CanEverRender())
	{
		return;
	}
	for (UPrimitiveComponent* const Each : Melts)
	{
		if (!IsValid(Each))
		{
			continue;
		}
		// (in the editor its material is made in full for them, and all that it is drawn with anew after that)
		FSomaMeltPhotos::IsAllThere(*Each, true);
		// (all of its photographs in this frame, with a camera for them alone, and nobody looks at them)
		FSomaMeltPhotos Photos;
		FSomaMeltPhotos::FWhat Asks;
		Asks.Where = FTransform(Each->Bounds.Origin);
		Asks.Half = FVector3f(Each->Bounds.BoxExtent);
		Asks.MostPoints = 64;
		Asks.Of.Add(Each);
		TObjectPtr<USceneCaptureComponent2D> Camera;
		if (Photos.Begin(On, Asks, Camera))
		{
			Photos.Takes(Camera);
		}
	}
	// (which program it is goes by how a skin's corners lie in memory as well, and those say more where it is over several liquids, and where one of them has veins)
	for (const ESomaLiquidSurface As : { ESomaLiquidSurface::Loose, ESomaLiquidSurface::Metal, ESomaLiquidSurface::Mixed, ESomaLiquidSurface::Melted })
	{
		const bool bOfEvery = As == ESomaLiquidSurface::Mixed, bCut = As == ESomaLiquidSurface::Melted;
		UMaterialInterface* const Look = bCut && !bMelted ? nullptr : BaseMaterial(As);
		for (const bool bVeined : { false, true })
		{
			// (what has melted has no veins, and says of each of its points where that was in the solid thing)
			if (bCut && (bVeined || !Look))
			{
				continue;
			}
			const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Skin = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(1u, 1u, 3u, 1u, bOfEvery, bVeined, bCut);
			ENQUEUE_RENDER_COMMAND(SomaFluidSkinEmpty)([Skin](FRHICommandListImmediate& RHICmdList) { Skin->MakeEmpty_RenderThread(RHICmdList); });
			USomaFluidSurfaceComponent* const Made = NewObject<USomaFluidSurfaceComponent>(On->GetOwner());
			Made->SetMobility(EComponentMobility::Movable);
			Made->SetupAttachment(On);
			Made->SetRelativeLocation(At);
			Made->SetMaterial(0, Look);
			Made->SetLooksSolid(bCut);
			Made->SetChipSkin(Skin, FBox(FVector(-5.0), FVector(5.0)));
			Made->RegisterComponent();
		}
	}
}

/** The names of each joint's two numbers in the material: where it is, and by how much it is somewhere else. */
static const TArray<TPair<FName, FName>>& SomaLiquidMaterialsJoints()
{
	static const TArray<TPair<FName, FName>> Names = []
	{
		TArray<TPair<FName, FName>> Of;
		for (int32 k = 0; k < USomaLiquidMaterials::WornJoints; ++k)
		{
			Of.Emplace(*FString::Printf(TEXT("Joint%d"), k), *FString::Printf(TEXT("JointGoes%d"), k));
		}
		return Of;
	}();
	return Names;
}

void USomaLiquidMaterials::PushWorn(UMaterialInstanceDynamic* To, const TArray<FSomaWornJoint>& Joints)
{
	if (!To)
	{
		return;
	}
	const TArray<TPair<FName, FName>>& Names = SomaLiquidMaterialsJoints();
	// How far from a piece of a limb between two joints the skin can be that it moves (cm): by the shader's own sums (SomaWornAdds in SomaLiquidWorn.ush), and a finger's width more, for it looks at what is that near to a corner as well. 0: it moves nothing.
	const auto Reaches = [](const FSomaWornJoint& First, const FSomaWornJoint& Second) -> double
	{
		const double Far = FMath::Sqrt(FMath::Max(First.Goes.SizeSquared(), Second.Goes.SizeSquared()));
		const double Wide = double(FMath::Max(First.Radius, Second.Radius)) + 3.0, Edge = Wide + 4.0 + 0.5 * Far;
		return Far < 0.01 ? 0.0 : FMath::Max3(Far + Wide, FMath::Sqrt(Far * Far + Edge * Edge), 1.05 * Edge) + 1.5;
	};
	// (told are only the pieces that push, for each corner of the mesh asks each of them: a joint is told that one of those begins or ends at)
	int32 Num = 0;
	bool bCame = false;
	for (int32 k = 0; k < Joints.Num() && Num < WornJoints; ++k)
	{
		const FSomaWornJoint& Each = Joints[k];
		const double Reach = Each.bGoesOn && Joints.IsValidIndex(k + 1) ? Reaches(Each, Joints[k + 1]) : 0.0;
		if (Reach > 0.0 || bCame)
		{
			To->SetVectorParameterValue(Names[Num].Key, FLinearColor(float(Each.Is.X), float(Each.Is.Y), float(Each.Is.Z), Each.Radius));
			To->SetVectorParameterValue(Names[Num].Value, FLinearColor(float(Each.Goes.X), float(Each.Goes.Y), float(Each.Goes.Z), float(Reach * Reach)));
			++Num;
		}
		bCame = Reach > 0.0;
	}
	To->SetScalarParameterValue(TEXT("JointsNum"), float(Num));
}

void USomaLiquidMaterials::CutWorn(UMaterialInstanceDynamic* To, const FPlane& Wall)
{
	if (To)
	{
		To->SetVectorParameterValue(TEXT("WornCut"), FLinearColor(float(Wall.X), float(Wall.Y), float(Wall.Z), float(Wall.W)));
	}
}

void USomaLiquidMaterials::CutWornNothing(UMaterialInstanceDynamic* To)
{
	CutWorn(To, FPlane(0.0, 0.0, 0.0, -1000.0));
}

void USomaLiquidMaterials::GoesWithWorn(UMaterialInstanceDynamic* Over, UMaterialInstanceDynamic* Worn)
{
	if (!Over)
	{
		return;
	}
	const FLinearColor Cut = Worn ? Worn->K2_GetVectorParameterValue(TEXT("WornCut")) : FLinearColor(0.f, 0.f, 0.f, -1000.f);
	const float Num = Worn ? Worn->K2_GetScalarParameterValue(TEXT("JointsNum")) : 0.f;
	Over->SetVectorParameterValue(TEXT("WornCut"), Cut);
	Over->SetScalarParameterValue(TEXT("JointsNum"), Num);
	const TArray<TPair<FName, FName>>& Names = SomaLiquidMaterialsJoints();
	for (int32 k = 0; k < FMath::Min(FMath::RoundToInt32(Num), Names.Num()); ++k)
	{
		Over->SetVectorParameterValue(Names[k].Key, Worn->K2_GetVectorParameterValue(Names[k].Key));
		Over->SetVectorParameterValue(Names[k].Value, Worn->K2_GetVectorParameterValue(Names[k].Value));
	}
}

UMaterialInstanceDynamic* USomaLiquidMaterials::MakeMixed(UObject* Outer, TConstArrayView<FSomaLiquidLook> Looks)
{
	UMaterialInterface* Base = BaseMaterial(ESomaLiquidSurface::Mixed);
	constexpr int32 Most = 8;
	const int32 Row = LooksRow();
	UTexture2D* Table = Base ? UTexture2D::CreateTransient(Row, Most, PF_A32B32G32R32F) : nullptr;
	if (!Table || !Table->GetPlatformData() || Table->GetPlatformData()->Mips.Num() == 0)
	{
		return nullptr;
	}
	Table->SRGB = false;
	Table->Filter = TF_Nearest;
	Table->NeverStream = true;
	FByteBulkData& Bulk = Table->GetPlatformData()->Mips[0].BulkData;
	if (FLinearColor* To = static_cast<FLinearColor*>(Bulk.Lock(LOCK_READ_WRITE)))
	{
		for (int32 n = 0; n < Row * Most; ++n)
		{
			To[n] = FLinearColor(0.f, 0.f, 0.f, 0.f);
		}
		for (int32 n = 0; n < FMath::Min(Looks.Num(), Most); ++n)
		{
			LooksOf(Looks[n], TArrayView<FLinearColor>(To + n * Row, Row));
		}
	}
	Bulk.Unlock();
	Table->UpdateResource();
	UMaterialInstanceDynamic* Made = UMaterialInstanceDynamic::Create(Base, Outer);
	Made->SetTextureParameterValue(TEXT("Looks"), Table);
	return Made;
}

/** Where each number of a look is in a row of the looks: a colour has a texel of its own, and the other numbers fill others four by four, in the order the look has them. */
struct FSomaLiquidPlaces
{
	TMap<FName, FIntPoint> Of;
	int32 Texels = 0;

	FSomaLiquidPlaces()
	{
		int32 Filling = INDEX_NONE, Next = 4;
		for (TFieldIterator<FProperty> It(FSomaLiquidLook::StaticStruct()); It; ++It)
		{
			if (CastField<FFloatProperty>(*It))
			{
				if (Next == 4)
				{
					Filling = Texels++;
					Next = 0;
				}
				Of.Add(It->GetFName(), FIntPoint(Filling, Next++));
			}
			else if (const FStructProperty* Colour = CastField<FStructProperty>(*It); Colour && Colour->Struct == TBaseStructure<FLinearColor>::Get())
			{
				Of.Add(It->GetFName(), FIntPoint(Texels++, 0));
			}
		}
	}

	static const FSomaLiquidPlaces& Get()
	{
		static const FSomaLiquidPlaces Is;
		return Is;
	}
};

int32 USomaLiquidMaterials::LooksRow()
{
	return FSomaLiquidPlaces::Get().Texels;
}

bool USomaLiquidMaterials::PlaceOf(FName Number, int32& OutTexel, int32& OutPart)
{
	const FIntPoint* Found = FSomaLiquidPlaces::Get().Of.Find(Number);
	OutTexel = Found ? Found->X : 0;
	OutPart = Found ? Found->Y : 0;
	return Found != nullptr;
}

void USomaLiquidMaterials::LooksOf(const FSomaLiquidLook& Look, TArrayView<FLinearColor> OutRow)
{
	for (TFieldIterator<FProperty> It(FSomaLiquidLook::StaticStruct()); It; ++It)
	{
		int32 Texel = 0, Part = 0;
		if (!PlaceOf(It->GetFName(), Texel, Part) || !OutRow.IsValidIndex(Texel))
		{
			continue;
		}
		if (const FFloatProperty* Number = CastField<FFloatProperty>(*It))
		{
			OutRow[Texel].Component(Part) = Number->GetPropertyValue_InContainer(&Look);
		}
		else if (const FStructProperty* Colour = CastField<FStructProperty>(*It))
		{
			OutRow[Texel] = *Colour->ContainerPtrToValuePtr<FLinearColor>(&Look);
		}
	}
}
