#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaLiquidLooksCommandlet.generated.h"

/**
 * Makes the plugin's liquid materials and saves them in the plugin's content (/Soma/Liquid): one for each surface
 * of a liquid (ESomaLiquidSurface), with every number of FSomaLiquidLook that the surface goes by as a parameter of
 * the same name. A liquid's look is then set on an instance of them (USomaLiquidMaterials::MakeMaterial), so every liquid
 * of every colour is drawn by the same five materials.
 *
 * Run again whenever a look number is added or what a material does with one changes:
 *   -run=SomaLiquidLooks
 */
UCLASS()
class USomaLiquidLooksCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
