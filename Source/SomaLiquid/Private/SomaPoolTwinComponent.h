#pragma once

#include "CoreMinimal.h"
#include "SomaLiquidCardMeshComponent.h"
#include "SomaPoolTwinComponent.generated.h"

class UMaterialInstanceDynamic;
class USomaLiquidComponent;

/**
 * A pool's surface once more, for the rays (USomaLiquidMirrors, which makes one and takes it away): on no screen, and in a solid look of
 * the pool's own numbers. The surface itself, which they find black, is kept from them for as long as there is this.
 */
UCLASS(NotBlueprintable, NotPlaceable, Transient)
class USomaPoolTwinComponent : public USomaLiquidCardMeshComponent
{
	GENERATED_BODY()

public:
	USomaPoolTwinComponent(const FObjectInitializer& ObjectInitializer);

	/** Its look from the pool's, as that is now. */
	void Dress();
	/** Its shape from the pool's, where that has changed. */
	void Take();

	virtual void OnUnregister() override;

	/** The pool. */
	TWeakObjectPtr<USomaLiquidComponent> Of;

private:
	/** The pool's own surface, while it is kept from the rays. */
	TWeakObjectPtr<UProceduralMeshComponent> Kept;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Solid;
	/** The pool's count of changes that this has the shape of. */
	uint32 Stamp = 0;
};
