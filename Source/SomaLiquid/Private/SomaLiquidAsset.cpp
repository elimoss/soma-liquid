#include "SomaLiquidAsset.h"

FSomaLiquid USomaLiquidAsset::GetLiquid() const
{
	FSomaLiquid Is = Liquid;
	if (Is.Name.IsNone())
	{
		Is.Name = GetFName();
	}
	return Is;
}

#if WITH_EDITOR
void USomaLiquidAsset::TakeItsNumbers()
{
	Modify();
	Liquid = USomaLiquids::Preset(StartFrom);
	// (under the plugin's name it would be the plugin's liquid, and its numbers those of all of that)
	Liquid.Name = NAME_None;
}
#endif
