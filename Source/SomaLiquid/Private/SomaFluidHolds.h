#pragma once

#include "SomaFluidSolver.h"

/**
 * Which pull has hold of each of a liquid's particles: what FSomaFluidSolver::HeldBy says, sooner, for whoever goes through all of them. That one holds each particle against every rod of
 * every pull, and an animal made of liquid has dozens. But a rod reaches several times as far as it is wide, so nearly all that a pull holds is within reach of nearly any of its rods: the
 * one that had the last particle is asked first, and as good as always has this one too. And what no rod reaches lies outside of the box round them all, as a rule.
 *
 * Goes by the pulls as they are when it is made. Remembers which rod it was: one of these for each thread.
 */
class FSomaFluidHolds
{
public:
	explicit FSomaFluidHolds(const FSomaFluidSolver& Of) : Sim(Of)
	{
		for (const FSomaFluidPull& Pull : Sim.Pulls)
		{
			FEach& Each = Pulls.AddDefaulted_GetRef();
			for (const FSomaFluidPull::FRod& Rod : Pull.Rods)
			{
				// (a little more than they reach, so that what is outside of it is so however it is rounded)
				const float Far = 1.001f * FMath::Max(Pull.Loses, 0.f) * FMath::Max3(Rod.WideA, Rod.WideB, 0.1f) + 0.1f;
				Each.Round += FBox3f(FVector3f::Min(Rod.A, Rod.B) - Far, FVector3f::Max(Rod.A, Rod.B) + Far);
			}
		}
	}

	/** The first pull that holds this one, or INDEX_NONE. */
	int32 By(int32 Index)
	{
		const FVector3f& At = Sim.At[Index];
		for (int32 n = 0; n < Pulls.Num(); ++n)
		{
			const FSomaFluidPull& Pull = Sim.Pulls[n];
			FEach& Its = Pulls[n];
			if (!Pull.bHolds || !Pull.IsOn(Sim.Kind[Index]) || !Its.Round.IsInsideOrOn(At))
			{
				continue;
			}
			if (Pull.Rods.IsValidIndex(Its.Last) && IsIn(Pull.Rods[Its.Last], At, Pull.Loses))
			{
				return n;
			}
			for (int32 r = 0; r < Pull.Rods.Num(); ++r)
			{
				if (r != Its.Last && IsIn(Pull.Rods[r], At, Pull.Loses))
				{
					Its.Last = r;
					return n;
				}
			}
		}
		return INDEX_NONE;
	}

private:
	/** As FSomaFluidPull::ShareAt reckons it, step by step: so that both say the same to the last digit. */
	static bool IsIn(const FSomaFluidPull::FRod& Rod, const FVector3f& P, float Loses)
	{
		const FVector3f Along = Rod.B - Rod.A;
		const float Long = Along.SizeSquared(), T = Long > 1.e-6f ? FMath::Clamp(((P - Rod.A) | Along) / Long, 0.f, 1.f) : 0.f;
		const float Wide = FMath::Max(FMath::Lerp(Rod.WideA, Rod.WideB, T), 0.1f);
		const FVector3f Off = P - (Rod.A + Along * T);
		return FMath::Sqrt(Off.SizeSquared() / FMath::Square(Wide)) < Loses;
	}

	struct FEach
	{
		FBox3f Round = FBox3f(ForceInit);
		int32 Last = 0;
	};
	const FSomaFluidSolver& Sim;
	TArray<FEach, TInlineAllocator<4>> Pulls;
};
