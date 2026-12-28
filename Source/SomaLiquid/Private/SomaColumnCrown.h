#pragma once

#include "CoreMinimal.h"
#include "SomaSplashSheet.h"

/**
 * The crown that a surface throws up about whatever breaks through it: a thin sheet that leaves a ring on the surface for a moment, its first drops the fastest, and is torn as all liquid is that flies (FSomaSplashTears). It goes on
 * for about as long as what does it takes to go through by half of its own width.
 */
struct FSomaColumnCrown
{
	/** The middle of the ring, and the way that the crown goes, of length 1. */
	FVector At = FVector::ZeroVector;
	FVector Way = FVector::UpVector;
	/** Velocity of what does it, along the surface (cm/s): the ring and all that leaves it go along with that. */
	FVector Along = FVector::ZeroVector;
	/** The ring's radius (cm), the speed of the first drops (cm/s), and how far off its way they go (radians). */
	double Ring = 18.0;
	double Pace = 260.0;
	double Opens = 1.0;
	/** How much of the sheet there is, as a multiple of what there is as it comes, which is a good third of a full one. */
	double Much = 1.0;
	/** When it began (s): no two are torn alike. */
	double Began = 0.0;

	double Lasts() const { return 1.3 * Ring / FMath::Max(Pace, 1.0); }

	/**
	 * What of it leaves in so long a time (s), as drops of a width (cm) in a liquid that is drawn back so hard (cm/s2). Chance(): a number from 0 to 1. Says(where it leaves the ring, its velocity, how long before the end of that
	 * time: s). False: that was the last of it.
	 */
	template <typename FChance, typename FSays>
	bool Throws(double Dt, double Size, double Falls, FChance&& Chance, FSays&& Says)
	{
		const double All = Lasts(), Until = FMath::Min(Age + Dt, All), Over = Dt - (Until - Age);
		const FSomaSplashTears Tears(Size, FMath::Max(Falls, 50.0));
		const FVector Aside = ((FMath::Abs(Way.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector) ^ Way).GetSafeNormal(), Beside = Way ^ Aside;
		const int32 Strips = FMath::Clamp(FMath::CeilToInt32(UE_DOUBLE_TWO_PI * Ring / (1.1 * Size)), 6, 240);
		const double Share = 0.5 * (Age + Until) / All, Fast = Pace * (1.0 - 0.65 * Share);
		Owes += Fast * (Until - Age) / Size;
		for (; Owes >= 1.0; Owes -= 1.0)
		{
			const double Since = (Owes - 1.0) * Size / Fast, When = Began + Until - Since;
			for (int32 k = 0; k < Strips; ++k)
			{
				const double Angle = UE_DOUBLE_TWO_PI * (double(k) + 0.35 + 0.3 * Chance()) / double(Strips), C = FMath::Cos(Angle), S = FMath::Sin(Angle);
				const FVector Out = Aside * C + Beside * S, From = At + Along * (Until - Since) + Out * Ring;
				if (Tears.IsIn(FVector(Ring * C, Ring * S, 0.0), When, 0.42 * Much * (1.0 - 0.45 * Share)))
				{
					// (in fingers, some nine about the ring, that stay where they are)
					const double Strong = 0.62 + 0.62 * FSomaSplashTears::Hills(91u, 3.0 * C + 40.0, 3.0 * S + 40.0, 7.0 * Began), Off = Opens * (1.12 - 0.24 * Share);
					Says(From, (Way * FMath::Cos(Off) + Out * FMath::Sin(Off)) * (Fast * Strong) + Tears.Stirs(FVector(Ring * C, Ring * S, 0.0), When, Fast) + Along, Since + Over);
				}
				else if (Chance() < 0.012 * Much)
				{
					// (and spray between them)
					const double Off = Opens * 1.2 * FMath::Sqrt(Chance());
					Says(From, (Way * FMath::Cos(Off) + Out * FMath::Sin(Off)) * (Fast * (0.6 + 0.85 * Chance())) + Along, Since + Over);
				}
			}
		}
		Age = Until;
		return Age < All;
	}

private:
	double Age = 0.0;
	/** How much of the next row there is already. */
	double Owes = 0.999;
};
