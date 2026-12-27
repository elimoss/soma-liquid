#pragma once

#include "Components/PrimitiveComponent.h"
#include "SomaLiquidOutlineComponent.generated.h"

struct FSomaLiquidLook;

/**
 * What a pool and a spout show of themselves in the editor, where nothing has begun to play: lines, in the liquid's own colour. A pool shows its surface and how deep it is,
 * a spout its mouth and the way its stream takes. They make one for themselves in a world that is edited and in a Blueprint's own view; in a game there is none.
 */
UCLASS(NotBlueprintable, NotPlaceable, ClassGroup = Soma, meta = (DisplayName = "Soma Liquid Outline"))
class SOMALIQUID_API USomaLiquidOutlineComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	/** The lines there are, in the world. Faint: of what lies behind the rest, a pool's floor. */
	struct FLines
	{
		void Add(const FVector& From, const FVector& To, bool bFaint = false) { Each.Add({ From, To, bFaint }); }
		/** Through a row of places, and back to the first of them. */
		void Around(TConstArrayView<FVector> Places, bool bFaint = false);

		struct FLine
		{
			FVector From, To;
			bool bFaint = false;
		};
		TArray<FLine> Each;
	};
	/** Draws whoever it is, for where it stands. Asked for whenever that is moved: so it holds what it needs, and not whom it is of. */
	using FDraws = TFunction<void(const FTransform& Stands, FLines& Out)>;

	USomaLiquidOutlineComponent();

	/** Has a component show itself so, as it is now: makes it one of these if its world is one that is edited (Its: the one it has). Asked again when something of it has changed. */
	static void Shows(USceneComponent& Of, TObjectPtr<USomaLiquidOutlineComponent>& Its, const FSomaLiquidLook& Look, FDraws Draws);

	/** The lines as they are now. */
	FLines Drawn() const;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

protected:
	virtual void OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport = ETeleportType::None) override;

private:
	FDraws Draws;
	FLinearColor Colour = FLinearColor::White;
};
