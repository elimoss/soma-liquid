#include "SomaLiquidWash.h"

float FSomaLiquidWash::At(const FVector& Place) const
{
	const FVector Down = To - From;
	const double Length = Down.Size();
	if (Takes <= 0.f || Length < UE_KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	const FVector Along = Down / Length;
	const FVector Off3 = Place - From;
	const double Far = Off3 | Along;
	// (asked of every place on a body: most of them are not in it)
	if (Far < 0.0 || Far >= Length + FMath::Max(Streaks, 0.f))
	{
		return 0.f;
	}
	const double Aside = (Off3 - Far * Along).Size();
	if (Aside >= Radius + Fades)
	{
		return 0.f;
	}
	// (Streaks stand in the world and not on the body: it is the water that runs in them. A hand's breadth from one to the next, and
	// no two of them alike.)
	const double X = Off3.X, Y = Off3.Y;
	const double Streak = Streaks > 0.f ? Streaks * (0.6 * FMath::Sin(0.43 * X + 1.3) * FMath::Sin(0.39 * Y + 0.7) + 0.4 * FMath::Sin(0.71 * X - 0.83 * Y + 2.1)) : 0.0;
	// (and its lower edge is not a line but a hand's breadth in which there is less and less of it)
	const double Come = FMath::Clamp((Length + Streak - Far) / 8.0, 0.0, 1.0);
	const double Reaches = Aside <= Radius ? 1.0 : 1.0 - FMath::SmoothStep(0.0, 1.0, (Aside - Radius) / FMath::Max(Fades, UE_KINDA_SMALL_NUMBER));
	return FMath::Min(Takes, 1.f) * float(Come * Reaches);
}

float FSomaLiquidWash::Leaves(TConstArrayView<FSomaLiquidWash> Washes, const FVector& Place)
{
	float Left = 1.f;
	for (const FSomaLiquidWash& Each : Washes)
	{
		Left *= 1.f - Each.At(Place);
	}
	return Left;
}

bool FSomaLiquidWash::TakesOff(FName Liquid) const
{
	const FName Is = OutOfPool(Liquid);
	return Off.Num() ? Off.ContainsByPredicate([Is](FName Each) { return OutOfPool(Each) == Is; }) : With.IsNone() || Is != OutOfPool(With);
}

static const TCHAR* const SomaLiquidWashOfPool = TEXT("_Pool");

FName FSomaLiquidWash::InPool(FName Liquid)
{
	return Liquid.IsNone() ? Liquid : FName(*(Liquid.ToString() + SomaLiquidWashOfPool));
}

FName FSomaLiquidWash::OutOfPool(FName Liquid)
{
	FString Is = Liquid.ToString();
	return Is.RemoveFromEnd(SomaLiquidWashOfPool) && !Is.IsEmpty() ? FName(*Is) : Liquid;
}
