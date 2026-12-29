#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "Engine/EngineBaseTypes.h"

#include "SomaFilmCopy.generated.h"

class FSomaThickTurns;
class UMaterialInstanceDynamic;
class USkinnedAsset;
class USkinnedMeshComponent;
class UTextureRenderTarget2D;
class UTextureRenderTargetVolume;
struct FSomaLiquidLook;

/**
 * Experimental. The film that liquid has left on a mesh, as it was at one moment: how wet each place was, and with what. It can be drawn on another mesh that shows the same asset, and stays there as it is: on a likeness of somebody who goes on without it, say.
 *
 *     if (USomaFilmCopy* Film = USomaFilmCopy::Take(Body))
 *     {
 *         Film->ShowOn(Likeness);
 *     }
 *
 * It is a picture as large as the film itself has: about 16 MB for all of a body's skin, however many meshes it is shown on, and some 20 MB more where a viscous liquid had left a thick coat (FSomaLiquidLook::CoatThick). It goes with the last of them.
 */
UCLASS(BlueprintType)
class SOMALIQUID_API USomaFilmCopy : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** Of what lies on that mesh now; or, where a copy is shown on it, that one. Null: there is nothing on it, or nothing is drawn in this run. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static USomaFilmCopy* Take(USkinnedMeshComponent* From);

	/** It is seen on that mesh from now on, in place of another that was. False: that one draws another asset than the one it is of. Not for a mesh that liquid comes to by itself. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	bool ShowOn(USkinnedMeshComponent* Mesh);

	/** Nothing of a copy is seen on that mesh any more. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void TakeOff(USkinnedMeshComponent* Mesh);

	/** Whether that mesh shows what this was taken of. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	bool Fits(const USkinnedMeshComponent* Mesh) const;

	/** How wet each place is with each of up to four liquids (red, green, blue, alpha), over the texture of the mesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Soma")
	TObjectPtr<UTextureRenderTarget2D> Picture;

	/** The thickness of the coat that a viscous liquid had left on top of the film (red, cm), and how much of its thickness it may have at each place (green, 0 to 1), over the mesh's reference pose. Null: there was none. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Soma")
	TObjectPtr<UTextureRenderTargetVolume> Volume;

	/** How long each of the four takes to dry (s). 0: it does not; under 0: there is none of it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Soma")
	TArray<float> DriesIn;

	virtual void BeginDestroy() override;

private:
	friend class FSomaWetMap;

	/** Where the mesh goes with its bones and has creases, its coat goes by how the bones of the one mesh stand that this is shown on (On, Turns; none: nothing in it goes by bones, and it is shown on as many as are wanted). For the next mesh there is another copy with the same picture and volume. */
	USomaFilmCopy* Another() const;
	void Follows(UWorld* World, ELevelTick Kind, float DeltaTime);
	TSharedPtr<FSomaThickTurns> Turns;
	TWeakObjectPtr<USkinnedMeshComponent> On;
	FDelegateHandle EachTick;

	UPROPERTY(Transient)
	TObjectPtr<const USkinnedAsset> Of;
	/** What it is drawn with, and which of these goes over which of the mesh's materials (x: the material; y: which of these). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Coats;
	UPROPERTY(Transient)
	TArray<FIntPoint> Slots;
	/** Three for each of the four: its colour, its coat and its tint, as the material has them. And for each the look of a liquid that leaves a thick coat. */
	TArray<FLinearColor> Looks;
	TArray<TSharedPtr<const FSomaLiquidLook>> Thick;
};
