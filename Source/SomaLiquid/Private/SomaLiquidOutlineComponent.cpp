#include "SomaLiquidOutlineComponent.h"

#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "PrimitiveDrawingUtils.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneManagement.h"
#include "SomaLiquids.h"

namespace SomaLiquidOutline
{
	/** A liquid's colour as a thin line can wear it, seen on a pale floor and on a dark one: much more of it than the liquid has (water is blue), and not as dark as oil. */
	FLinearColor ColourOf(const FSomaLiquidLook& Look)
	{
		FLinearColor Is = Look.Colour.LinearRGBToHSV();
		// (what has hardly any colour, such as pearl, has none to make more of)
		Is.G = Is.G < 0.06f ? Is.G : FMath::Clamp(3.f * Is.G, 0.85f, 1.f);
		Is.B = FMath::Max(Is.B, 0.3f);
		return Is.HSVToLinearRGB();
	}

	class FProxy final : public FPrimitiveSceneProxy
	{
	public:
		FProxy(const USomaLiquidOutlineComponent& Of, const FLinearColor& Colour) : FPrimitiveSceneProxy(&Of), Lines(Of.Drawn()), Bright(Colour), Faint(Colour * 0.4f)
		{
			bWillEverBeLit = false;
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t Unique;
			return reinterpret_cast<size_t>(&Unique);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& Family, uint32 Visible, FMeshElementCollector& Collector) const override
		{
			for (int32 Which = 0; Which < Views.Num(); ++Which)
			{
				if (!(Visible & (1 << Which)))
				{
					continue;
				}
				const FSceneView& View = *Views[Which];
				FPrimitiveDrawInterface* Draws = Collector.GetPDI(Which);
				// (the engine darkens the colour of what is neither picked nor pointed at to a fifth. What is picked is orange, as honey is as well: so it is wider too.)
				const float Wide = IsSelected() ? 4.f : 2.f;
				const FLinearColor Is = IsSelected() || IsHovered() ? GetViewSelectionColor(Bright, View, IsSelected(), IsHovered(), false, IsIndividuallySelected()) : Bright;
				for (const USomaLiquidOutlineComponent::FLines::FLine& Line : Lines.Each)
				{
					Draws->DrawLine(Line.From, Line.To, Line.bFaint ? Faint : Is, GetDepthPriorityGroup(&View), Line.bFaint ? 1.f : Wide, 0.f, true);
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Is;
			Is.bDrawRelevance = IsShown(View);
			Is.bDynamicRelevance = true;
			Is.bEditorPrimitiveRelevance = UseEditorCompositing(View);
			return Is;
		}

		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }
		uint32 GetAllocatedSize() const { return FPrimitiveSceneProxy::GetAllocatedSize() + Lines.Each.GetAllocatedSize(); }

	private:
		const USomaLiquidOutlineComponent::FLines Lines;
		const FLinearColor Bright, Faint;
	};
}

void USomaLiquidOutlineComponent::FLines::Around(TConstArrayView<FVector> Places, bool bFaint)
{
	for (int32 i = 0; i < Places.Num(); ++i)
	{
		Add(Places[i], Places[(i + 1) % Places.Num()], bFaint);
	}
}

USomaLiquidOutlineComponent::USomaLiquidOutlineComponent()
{
	SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	CastShadow = false;
	bUseEditorCompositing = true;
	bHiddenInGame = true;
}

void USomaLiquidOutlineComponent::Shows(USceneComponent& Of, TObjectPtr<USomaLiquidOutlineComponent>& Its, const FSomaLiquidLook& Look, FDraws Draws)
{
#if WITH_EDITORONLY_DATA
	AActor* Holds = Of.GetOwner();
	UWorld* World = Of.GetWorld();
	if (!Holds || !World || World->IsGameWorld() || Of.IsTemplate() || IsRunningCookCommandlet())
	{
		return;
	}
	const bool bNew = !IsValid(Its);
	if (bNew)
	{
		// (as the engine's camera makes its frustum: it is no part of what is saved, and comes and goes with the component)
		Its = NewObject<USomaLiquidOutlineComponent>(Holds, NAME_None, RF_Transactional | RF_TextExportTransient);
		Its->SetupAttachment(&Of);
		Its->SetIsVisualizationComponent(true);
		Its->CreationMethod = Of.CreationMethod;
	}
	Its->Draws = MoveTemp(Draws);
	Its->Colour = SomaLiquidOutline::ColourOf(Look);
	if (!Its->IsRegistered())
	{
		Its->RegisterComponentWithWorld(World);
	}
	else
	{
		Its->UpdateBounds();
		Its->MarkRenderStateDirty();
	}
#endif
}

USomaLiquidOutlineComponent::FLines USomaLiquidOutlineComponent::Drawn() const
{
	FLines Lines;
	if (Draws)
	{
		Draws(GetComponentTransform(), Lines);
	}
	return Lines;
}

FPrimitiveSceneProxy* USomaLiquidOutlineComponent::CreateSceneProxy()
{
	return Draws ? new SomaLiquidOutline::FProxy(*this, Colour) : nullptr;
}

FBoxSphereBounds USomaLiquidOutlineComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FLines Lines;
	if (Draws)
	{
		Draws(LocalToWorld, Lines);
	}
	FBox Box(ForceInit);
	for (const FLines::FLine& Line : Lines.Each)
	{
		Box += Line.From;
		Box += Line.To;
	}
	return Box.IsValid ? FBoxSphereBounds(Box.ExpandBy(1.0)) : FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(1.0), 1.0);
}

void USomaLiquidOutlineComponent::OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(Flags, Teleport);
	// (the lines are places in the world, and a pool's stay level however it is tipped)
	MarkRenderStateDirty();
}
