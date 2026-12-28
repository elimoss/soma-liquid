#include "SomaLiquidColumnDrops.h"

#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidMaterials.h"

namespace
{
	/** A drop that is on its way back to no column dries up within so long (s). */
	constexpr float SomaColumnDries = 1.3f;
	/** So many drops at a time for all columns that share them: a column of 4 m and 2 cm radius that lets go is some 3000 of 1.2 cm. */
	constexpr int32 SomaColumnMostDrops = 9000;
}

void SomaColumnLit(UMaterialInstanceDynamic& Is, const FLinearColor& Glow, float GlowDeep)
{
	Is.SetVectorParameterValue(TEXT("LitIn"), Glow);
	Is.SetScalarParameterValue(TEXT("LitDeep"), GlowDeep);
}

UMaterialInstanceDynamic* SomaColumnLooks(UObject* Outer, ESomaLiquidSurface Surface, const FSomaLiquidLook& Look, const FLinearColor& Glow, float GlowDeep)
{
	UMaterialInstanceDynamic* const Made = USomaLiquidMaterials::MakeMaterial(Outer, Surface, Look);
	if (Made)
	{
		SomaColumnLit(*Made, Glow, GlowDeep);
	}
	return Made;
}

float SomaColumnLively(const FSomaLiquidBehaviour& Is)
{
	// (half at 4 cm2/s; the plugin's water has 0.01, its oil 2.5, its honey 200)
	return 1.f / (1.f + FMath::Max(Is.Viscosity, 0.f) / 4.f);
}

FSomaLiquid SomaColumnLeavesNothing(FSomaLiquid Is, UMaterialInterface* DrawnIn)
{
	Is.Material = DrawnIn;
	Is.bLeavesFilm = false;
	// (How it Wets stays: that is only how a drop is drawn on a floor. With none of it each stands there as a small cone.)
	Is.Behaviour.Clings = Is.Behaviour.Drags = Is.Behaviour.Pins = Is.Behaviour.Stays = 0.f;
	return Is;
}

USomaLiquidColumnDrops* USomaLiquidColumnDrops::Of(const UObject* In)
{
	const UWorld* const World = In ? In->GetWorld() : nullptr;
	return World && World->IsGameWorld() ? World->GetSubsystem<USomaLiquidColumnDrops>() : nullptr;
}

bool USomaLiquidColumnDrops::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void USomaLiquidColumnDrops::Deinitialize()
{
	Shared.Reset();
	Skins.Reset();
	SkinsOf.Reset();
	Super::Deinitialize();
}

UMaterialInterface* USomaLiquidColumnDrops::Wears(UActorComponent& Column, const FSomaLiquid& Liquid, const FLinearColor& Glow, float GlowDeep)
{
	for (FWorn& Each : SkinsOf)
	{
		Each.By.RemoveAllSwap([&Column](const TWeakObjectPtr<UActorComponent>& By) { return !By.IsValid() || By == &Column; });
	}
	int32 Which = SkinsOf.IndexOfByPredicate([&](const FWorn& Each) { return Each.Glow == Glow && Each.GlowDeep == GlowDeep && USomaLiquids::Same(Each.Is, Liquid); });
	if (Which == INDEX_NONE)
	{
		// (a light that changes all the time stays one material)
		Which = SkinsOf.IndexOfByPredicate([&](const FWorn& Each) { return Each.By.Num() == 0 && USomaLiquids::Same(Each.Is, Liquid); });
		if (Which != INDEX_NONE && Skins[Which])
		{
			SkinsOf[Which].Glow = Glow;
			SkinsOf[Which].GlowDeep = GlowDeep;
			SomaColumnLit(*Skins[Which], Glow, GlowDeep);
		}
		else
		{
			// (An entry that no column wears any more is used for the new look, with a new material. Otherwise a game that changes a column's look all the time would add one material after another.)
			Which = SkinsOf.IndexOfByPredicate([](const FWorn& Each) { return Each.By.Num() == 0; });
			if (Which == INDEX_NONE)
			{
				Which = SkinsOf.AddDefaulted();
				Skins.AddDefaulted();
			}
			SkinsOf[Which] = { Liquid, Glow, GlowDeep };
			Skins[Which] = SomaColumnLooks(this, ESomaLiquidSurface::Loose, Liquid.Look, Glow, GlowDeep);
		}
	}
	SkinsOf[Which].By.Add(&Column);
	return Skins[Which];
}

USomaFluidComponent* USomaLiquidColumnDrops::Joins(UActorComponent& Column, float DropSize)
{
	int32 Which = Shared.IndexOfByPredicate([DropSize](const FShared& Each) { return FMath::IsNearlyEqual(Each.DropSize, DropSize, 0.01f); });
	if (Which == INDEX_NONE)
	{
		Which = Shared.AddDefaulted();
		Shared[Which].DropSize = DropSize;
	}
	USomaFluidComponent* Drops = Shared[Which].Drops.Get();
	if (!Drops || !Drops->IsRegistered())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		AActor* const Carries = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!Carries)
		{
			return nullptr;
		}
		Drops = NewObject<USomaFluidComponent>(Carries, USomaFluidComponent::ClassToMake(), NAME_None, RF_Transient);
		Drops->bByItself = true;
		Drops->ParticleSize = DropSize;
		Drops->SkinCell = 0.7f;
		Drops->MostParticles = SomaColumnMostDrops;
		Drops->bOldestMakesRoom = true;
		// (spray and thin strands: hardly any of it presses on any other)
		Drops->MostPressRounds = 10;
		Drops->MostSteps = 2;
		Drops->bRestsSeen = Drops->bRestsUnseen = false;
		Drops->bPushes = false;
		Drops->DriesIn = SomaColumnDries;
		Drops->RegisterComponent();
		Drops->SetComponentTickEnabled(false);
		Drops->OnBeforeSteps.AddWeakLambda(this, [this, Which](float Dt) { TakesBack(Which, Dt); });
		Shared[Which].Drops = Drops;
		Shared[Which].Of.Reset();
	}
	// (what leaves a column in this frame is stepped in this frame)
	Drops->AddTickPrerequisiteComponent(&Column);
	return Drops;
}

void USomaLiquidColumnDrops::Tells(UActorComponent& Column, USomaFluidComponent& Drops, int32 Kind, FCatches Catches)
{
	FShared* const Its = Shared.FindByPredicate([&Drops](const FShared& Each) { return Each.Drops == &Drops; });
	if (!Its)
	{
		return;
	}
	for (FOwn& Each : Its->Of)
	{
		if (Each.Column == &Column)
		{
			Each = FOwn();
		}
	}
	if (Kind != INDEX_NONE)
	{
		if (Its->Of.Num() <= Kind)
		{
			Its->Of.SetNum(Kind + 1);
		}
		Its->Of[Kind].Column = &Column;
		Its->Of[Kind].Catches = MoveTemp(Catches);
	}
}

void USomaLiquidColumnDrops::TakesBack(int32 Which, float Dt)
{
	if (!Shared.IsValidIndex(Which))
	{
		return;
	}
	USomaFluidComponent* const Drops = Shared[Which].Drops.Get();
	if (!Drops)
	{
		return;
	}
	if (Drops->GetNumParticles() == 0)
	{
		// (a column that throws some switches it on again)
		Drops->SetComponentTickEnabled(false);
		return;
	}
	TArray<const FCatches*, TInlineAllocator<32>> Of;
	for (const FOwn& Each : Shared[Which].Of)
	{
		Of.Add(Each.Column.IsValid() && Each.Catches ? &Each.Catches : nullptr);
	}
	Drops->TakeWhere([&Of, Dt](int32 Kind, const FVector& At, const FVector& Going, bool bOnBody)
	{
		return !bOnBody && Of.IsValidIndex(Kind) && Of[Kind] && (*Of[Kind])(At, Going, double(Dt));
	}, Dt);
}
