#include "SomaUprightSheet.h"

#include "SomaLiquids.h"

namespace
{
	/** A rod is as good as a row of balls that lie so close (of its radius). */
	constexpr double SomaUprightBalls = 0.35;
	/** Who is this far inside already as they are first seen stands in it, and hasn't pressed it out (cm). */
	constexpr double SomaUprightDeep = 6.0;
	/** Who goes out through its plane faster than this presses it out, wherever they are in it (cm/s). */
	constexpr double SomaUprightOut = 30.0;
	/** Over how far to every side of a place it counts what else of it is held, and over half as far what of it is open (cm). */
	constexpr double SomaUprightRound = 9.0;
	/** What gives no further than this parts as soon as it is touched (cm). */
	constexpr double SomaUprightTouch = 2.5;
	/** Whatever of somebody first touches it strikes a patch of it, from whose middle to its edge it is so many times the root of how stout they are there (cm): the stouter, the longer the waves that go out from it. */
	constexpr double SomaUprightPatch = 7.0;
	/** Where they have come through it already it gives way so far beyond them (cm). */
	constexpr double SomaUprightBy = 25.0;
	/** What goes along with whoever stands in it does so at least so far to every side of them (cm). */
	constexpr double SomaUprightAside = 5.0;
	/** How hard its skin draws, for each of its Coheres (cm4/s2). That is a few times what a real one does: the small rings that run ahead of a splash are a hand wide for it and not a finger, for its places are too far apart to show finer ones. */
	constexpr double SomaUprightSkin = 1000.0;
	/** Whoever moves in it is a row of balls, one so far from the next (of their radius): so many move as much of it aside as they do. */
	constexpr double SomaUprightRow = 1.0;
	/** Nobody is nearer to the surface for that than this (of their radius): right over somebody who comes straight up it goes as fast as they do then, and no faster. And further off than this they are nothing to it. */
	constexpr double SomaUprightLeast = 1.26, SomaUprightReaches = 4.5;
	/** What their parts do to it together is evened out over so far (cm), and that much stronger for it: all of somebody make one round hollow, or one hill, and no cast of themselves. */
	constexpr double SomaUprightOne = 14.0;
	constexpr float SomaUprightOneIs = 1.8f;
	/** What is thin breaks so fast (cm2/s) where it stands steeper than this (squared; cm for each cm). */
	constexpr double SomaUprightTopples = 60.0, SomaUprightSteep = 0.25;
	/** Of somebody who is so far out of it already nothing moves it any more, and all of them does who is so deep in it (from their middle to the surface, of their radius). */
	constexpr double SomaUprightOutOfIt = -1.0, SomaUprightAllIn = 2.0;
	/** Its edge slides as easily as water's up to about this thickness, and sticks to the stone from there on (cm2/s). */
	constexpr double SomaUprightSticks = 15.0;
	/** With an edge that slides all of it swings that much more slowly as a whole (of how hard its weight draws all of it level). */
	constexpr double SomaUprightWhole = 0.5;
	/** So far below somebody's skin its edge has to have sunk until it counts as open there (cm). */
	constexpr double SomaUprightSunk = 2.5;
	/** How thick its rim is rolled up beside an opening, times the film elsewhere. */
	constexpr double SomaUprightRolls = 2.5;
	/** At most so many strings, and no nearer to each other than this (cm). */
	constexpr int32 SomaUprightStrings = 28;
	constexpr double SomaUprightApart = 6.0;
	/** Laid over somebody it is given so long to settle on them (s). */
	constexpr double SomaUprightDrapes = 0.12;
	/** What is thick lies round over whoever presses it, as round as a ball of SomaUprightRounds * sqrt(its thickness / what pulls it into its plane) cm. */
	constexpr double SomaUprightRounds = 17.0;
	/** And it runs out at its foot: from so much of that down it is a bell rather than a ball. */
	constexpr double SomaUprightFoot = 0.5;
	/** Beside the stone it can stand out by so much of what it is from it (cm for each cm). */
	constexpr float SomaUprightLeans = 1.2f;
	/** Where nobody holds it any more it draws itself even over half as far as it is round, at such a rate (1/s): no edge and no cast of anybody stays in it. */
	constexpr double SomaUprightEven = 20.0;
	/** From so deep on there is enough of it behind its surface to go along with somebody as far as it can (cm). */
	constexpr double SomaUprightEnough = 30.0;
	/** Its surface holds together up to so many times the pace of its waves. What is thrown out faster is drops (FSomaSplashes): what it goes too fast by, it loses at such a rate (1/s). */
	constexpr double SomaUprightFlies = 2.5, SomaUprightBreaks = 25.0;
	/**
	 * Whoever goes into a shallow one has a collar come up round them: so many times what they push aside in one that has next to nothing behind its surface (once is what there is of it, and from across a room that is hardly seen),
	 * at so many times the pace of its waves at the most. It is the lower the less of them is within SomaUprightRound of a place, and as high as it gets where that is so much (of 1).
	 */
	constexpr double SomaUprightCollar = 2.0, SomaUprightCollarGoes = 8.0, SomaUprightCollarBy = 0.35;
	/**
	 * What climbs out along somebody lies so thick on them (cm), and has a foot that runs out into the surface so far to every side (cm), so much of its height. It takes hold of what is no further before it than this (cm), and rises
	 * at such a rate (cm/s): what it has reached first is covered first.
	 */
	constexpr double SomaUprightCoat = 2.6, SomaUprightClimbFoot = 11.0, SomaUprightClimbShare = 0.24, SomaUprightClimbNear = 7.0, SomaUprightClimbGoes = 260.0;
	/** Below these it counts as still (cm, cm/s). */
	constexpr float SomaUprightStands = 0.05f, SomaUprightStill = 0.2f;
	/** How deep its upper edge hangs through in the middle while it is being filled (of its width). */
	constexpr double SomaUprightBowl = 0.2;

	/** Chance by a place: the same each time it is asked, evenly from 0 to 1. */
	double SomaUprightGrain(int32 I, int32 J)
	{
		uint32 N = uint32(I) * 374761393u + uint32(J) * 668265263u;
		N = (N ^ (N >> 13)) * 1274126177u;
		return double((N ^ (N >> 16)) & 0xFFFFu) / 65535.0;
	}
}

FSomaUprightSheet::FHow FSomaUprightSheet::FHow::Of(const FSomaLiquidBehaviour& Is, double Pulls, double Deep)
{
	const double Nu = FMath::Max(double(Is.Viscosity), 0.001), G = FMath::Max(Pulls, 1.0);
	// (between water, which lets go of everything at once, and what is as thick as honey and more)
	const double Shear = Nu / (Nu + 15.0), Springy = FMath::Min(double(Is.Springs), 4000.0);
	FHow How;
	How.Pulls = G;
	How.Springs = Springy;
	// (those of a pool some nine cm deep, and of a deeper one those half a meter long)
	How.Runs = FMath::Sqrt(9.0 * G + Springy);
	How.Skin = SomaUprightSkin * double(Is.Coheres);
	How.Calms = 0.9 + Nu / 40.0;
	How.Smooths = FMath::Clamp(Nu, 1.5, 80.0);
	// (in a frame on a wall there is hardly more of it than a coat of paint)
	How.Flows = FMath::Clamp((Deep - 10.0) / 30.0, 0.0, 1.0);
	How.Slips = SomaUprightSticks / (Nu + SomaUprightSticks);
	How.Breaks = SomaUprightTopples * How.Slips;
	How.Holds = 0.3 + 15.2 * Shear;
	// (what is drawn out has to come from somewhere: where there is no more than a hand's depth of it behind its surface, it tears that much sooner)
	How.Gives = 15.5 * Shear * (1.0 + Springy / 2000.0) * FMath::Clamp(Deep / SomaUprightEnough, 0.1, 1.0);
	How.Film = 0.2 + 1.2 * Shear;
	// (as thick as what somebody draws along with them out of it: its own weight in that pull draws no more than that off again meanwhile. And no more than there is of it)
	How.Rounds = FMath::Min(SomaUprightRounds * FMath::Sqrt(Nu / G), 40.0) * FMath::Clamp(Deep / SomaUprightEnough, 0.1, 1.0);
	How.Draws = FMath::Lerp(200.0, 35.0, Shear);
	How.Neck = 1.0 + 8.0 * Shear;
	How.Collars = SomaUprightCollar * (1.0 - FMath::Clamp(Deep / SomaUprightEnough, 0.0, 1.0));
	How.Strings = Nu < 1.0 ? 0.0 : 0.0075 * Shear;
	How.Reaches = 8.0 + 60.0 * Shear * (1.0 + Springy / 800.0);
	How.Stout = 0.6 + 1.6 * Shear;
	return How;
}

void FSomaUprightSheet::Lays(double InWide, double InHigh, double InCell, TFunctionRef<double(double Aside, double Up)> InWithin)
{
	Wide = FMath::Max(InWide, 1.0);
	HighIs = FMath::Max(InHigh, 1.0);
	const double Cell = FMath::Max(InCell, 0.5);
	NumY = FMath::Clamp(FMath::RoundToInt32(Wide / Cell) + 1, 4, 400);
	NumZ = FMath::Clamp(FMath::RoundToInt32(HighIs / Cell) + 1, 4, 400);
	StepY = Wide / double(NumY - 1);
	StepZ = HighIs / double(NumZ - 1);
	const int32 Num = NumY * NumZ;
	There.Reset();
	There.SetNumZeroed(Num);
	Room.Reset();
	Room.SetNumZeroed(Num);
	for (int32 j = 0; j < NumZ; ++j)
	{
		for (int32 i = 0; i < NumY; ++i)
		{
			// (what lies on the edge itself is the stone's: it is held fast there. So are the outermost places, for the opening is just as wide and as high as all of them, however little a rounded one's outline leaves them outside it)
			const bool bOutermost = i == 0 || i == NumY - 1 || j == 0 || j == NumZ - 1;
			const double In = bOutermost ? 0.0 : InWithin(double(i) * StepY - 0.5 * Wide, double(j) * StepZ);
			There[j * NumY + i] = In > 0.25 * Cell ? 1.f : 0.f;
			Room[j * NumY + i] = float(FMath::Max(In, 0.0));
		}
	}
	// (beyond its edge it goes on as it stands right within it, as far as anything there is asked for)
	const int32 WideY = NumY + 2 * Weighed;
	Wider.Reset();
	Wider.SetNumZeroed(WideY * (NumZ + 2 * Weighed));
	Beyond.Reset();
	Rim.Reset();
	const auto IsIn = [this](int32 i, int32 j) { return i >= 0 && i < NumY && j >= 0 && j < NumZ && There[j * NumY + i] > 0.f; };
	for (int32 j = -Weighed; j < NumZ + Weighed; ++j)
	{
		for (int32 i = -Weighed; i < NumY + Weighed; ++i)
		{
			if (IsIn(i, j))
			{
				continue;
			}
			int32 Nearest = INDEX_NONE;
			double Off = FMath::Square((double(Weighed) + 1.5) * FMath::Max(StepY, StepZ));
			for (int32 n = -Weighed - 1; n <= Weighed + 1; ++n)
			{
				for (int32 m = -Weighed - 1; m <= Weighed + 1; ++m)
				{
					const double Far2 = FMath::Square(double(m) * StepY) + FMath::Square(double(n) * StepZ);
					if (Far2 < Off && IsIn(i + m, j + n))
					{
						Off = Far2;
						Nearest = (j + n) * NumY + i + m;
					}
				}
			}
			if (Nearest != INDEX_NONE)
			{
				Beyond.Add(FIntPoint((j + Weighed) * WideY + i + Weighed, Nearest));
				if (i >= 0 && i < NumY && j >= 0 && j < NumZ && Off < 2.1 * FMath::Square(FMath::Max(StepY, StepZ)))
				{
					Rim.Add(FIntPoint(j * NumY + i, Nearest));
				}
			}
		}
	}
	WeighsFor = -1.0;
	Levels();
	bFlows = false;
	for (TArray<float>* Each : { &Stands, &Rising, &Film, &Near, &Far, &NearGoes, &FarGoes, &Takes, &Goes, &Drives, &Least, &Most, &Broad, &Open, &Scratch, &Bent, &Pulled, &Sheared, &Weight, &Flow, &Climb })
	{
		Each->Reset();
		Each->SetNumZeroed(Num);
	}
	Held.Reset();
	Held.SetNumZeroed(Num);
	NearOf.Reset();
	NearOf.SetNumZeroed(Num);
	FarOf.Reset();
	FarOf.SetNumZeroed(Num);
	Strings.Reset();
	Stiff.Reset();
	Swell = 0.0;
	bStill = true;
	bHeld = false;
}

void FSomaUprightSheet::Fills(double Share)
{
	Share = FMath::Clamp(Share, 0.0, 1.0);
	if (Share != Filled)
	{
		Filled = Share;
		bStill = false;
		if (Filled <= 0.0)
		{
			// (it has run out, and with it all that still swung in it or hung on to anybody)
			LetsGo();
			Strings.Reset();
			Flattens();
		}
	}
}

void FSomaUprightSheet::Sets(double Share)
{
	SetIs = FMath::Clamp(Share, 0.0, 1.0);
	if (SetIs >= 1.0)
	{
		// (as solid as stone: whatever hung on to somebody has broken off)
		Strings.Reset();
		for (float& Each : Rising)
		{
			Each = 0.f;
		}
	}
	else
	{
		bStill = false;
	}
}

double FSomaUprightSheet::RimAt(double Aside) const
{
	if (Filled >= 1.0)
	{
		return HighIs;
	}
	// (it climbs the stone at either side and hangs through between them, so that it closes at the crown last)
	const double Bowl = SomaUprightBowl * Wide, U = FMath::Clamp(2.0 * Aside / Wide, -1.0, 1.0);
	return FMath::Clamp(Filled * (HighIs + Bowl) - Bowl * (1.0 - U * U), 0.0, HighIs);
}

double FSomaUprightSheet::At(const TArray<float>& Of, double Aside, double Up) const
{
	if (!IsLaid())
	{
		return 0.0;
	}
	const double Y = FMath::Clamp((Aside + 0.5 * Wide) / StepY, 0.0, double(NumY - 1) - 1.e-6), Z = FMath::Clamp(Up / StepZ, 0.0, double(NumZ - 1) - 1.e-6);
	const int32 I = int32(Y), J = int32(Z), K = J * NumY + I;
	const double Fy = Y - double(I), Fz = Z - double(J);
	return FMath::Lerp(FMath::Lerp(double(Of[K]), double(Of[K + 1]), Fy), FMath::Lerp(double(Of[K + NumY]), double(Of[K + NumY + 1]), Fy), Fz);
}

void FSomaUprightSheet::Bumps(TArray<float>& Of, double Aside, double Up, double Much, double Radius, double Round)
{
	const double R = FMath::Max(Radius, 1.01 * FMath::Max(StepY, StepZ)), Y = Aside + 0.5 * Wide;
	const int32 I0 = FMath::Max(FMath::CeilToInt32((Y - R) / StepY), 0), I1 = FMath::Min(FMath::FloorToInt32((Y + R) / StepY), NumY - 1);
	const int32 J0 = FMath::Max(FMath::CeilToInt32((Up - R) / StepZ), 0), J1 = FMath::Min(FMath::FloorToInt32((Up + R) / StepZ), NumZ - 1);
	for (int32 j = J0; j <= J1; ++j)
	{
		for (int32 i = I0; i <= I1; ++i)
		{
			const double Off = (FMath::Square(double(i) * StepY - Y) + FMath::Square(double(j) * StepZ - Up)) / (R * R);
			if (Off < 1.0)
			{
				// (what is solid nothing heaps up, and what is about to be hardly)
				const int32 k = j * NumY + i;
				Of[k] += float(Much * FMath::Square(1.0 - Off) * (1.0 - Round * Off)) * There[k] * (Stiff.IsValidIndex(k) ? 1.f - FMath::Square(Stiff[k]) : 1.f);
			}
		}
	}
	bStill = false;
}

void FSomaUprightSheet::Heaps(double Aside, double Up, double Much, double Radius)
{
	Bumps(Stands, Aside, Up, Much, Radius);
}

void FSomaUprightSheet::Pushes(double Aside, double Up, double Pace, double Radius)
{
	Bumps(Rising, Aside, Up, Pace, Radius);
}

void FSomaUprightSheet::Rings(double Aside, double Up, double Pace, double Radius, double Round)
{
	Bumps(Rising, Aside, Up, Pace, Radius, Round);
}

void FSomaUprightSheet::LetsGo()
{
	for (FString& Each : Strings)
	{
		if (Each.Parted < 0.0)
		{
			Each.Parted = 0.0;
			Each.Rod = INDEX_NONE;
		}
	}
	for (EHeld& Each : Held)
	{
		Each = EHeld::Free;
	}
	bHeld = false;
}

void FSomaUprightSheet::Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, const FVector& Falls, TFunctionRef<double()> Chance)
{
	if (!IsLaid() || Seconds <= 0.0)
	{
		return;
	}
	// (somebody within reach of it: its film and what of it stands out, and what they push before them)
	const double Reach = Swell + 2.0 * How.Neck + 4.0;
	bool bNear = false;
	for (const FRod& Rod : Rods)
	{
		const FVector Was = Rod.A - Rod.GoesA * Seconds, WasB = Rod.B - Rod.GoesB * Seconds;
		const double Behind2 = Reach + Rod.Radius * (How.Flows > 0.0 ? SomaUprightReaches : 1.0);
		bNear |= FMath::Min(FMath::Min(Rod.A.X, Rod.B.X), FMath::Min(Was.X, WasB.X)) < Reach + Rod.Radius && FMath::Max(FMath::Max(Rod.A.X, Rod.B.X), FMath::Max(Was.X, WasB.X)) > -Behind2;
	}
	if (SetIs >= 1.0)
	{
		// (as solid as stone: it stands as it stood)
		bStill = true;
		return;
	}
	if (bStill && !bNear && Strings.Num() == 0)
	{
		return;
	}
	// (less than what the shortest wave that its places can show swings in, and what is thick evens out in from one place to the next)
	const double Cell = FMath::Min(StepY, StepZ), Finest = 16.0 / (3.0 * Cell * Cell);
	const double Longest = FMath::Min3(1.5 / FMath::Sqrt(1.1 * How.Pulls * UE_DOUBLE_SQRT_2 * UE_DOUBLE_PI / Cell + Finest * (How.Springs + Finest * How.Skin)), 0.2 * Cell * Cell / FMath::Max(How.Smooths, 0.01), 0.017);
	const int32 Num = FMath::Clamp(FMath::CeilToInt32(Seconds / Longest), 1, 12);
	const double Dt = FMath::Min(Seconds / double(Num), Longest);
	TArray<FRod, TInlineAllocator<32>> Now;
	Now.Append(Rods.GetData(), Rods.Num());
	for (int32 n = 1; n <= Num; ++n)
	{
		// (where they are by then: they go evenly through the step)
		const double Left = Seconds * (1.0 - double(n) / double(Num));
		for (int32 k = 0; k < Rods.Num(); ++k)
		{
			Now[k].A = Rods[k].A - Rods[k].GoesA * Left;
			Now[k].B = Rods[k].B - Rods[k].GoesB * Left;
		}
		Clock += Dt;
		FilmNow = How.Film;
		NeckNow = 2.0 * How.Neck;
		Finds(Now, How);
		Holds(Dt, How, Chance, Now);
		Climbs(Dt, Now);
		Parts(Now, How);
		Waves(Dt, How);
	}
	Settles(Seconds, How);
	Hangs(Seconds, Rods, How, Falls);

	float Furthest = 0.f, Fastest = 0.f;
	for (int32 k = 0; k < Stands.Num(); ++k)
	{
		Furthest = FMath::Max(Furthest, FMath::Abs(Stands[k]));
		Fastest = FMath::Max(Fastest, FMath::Abs(Rising[k]));
	}
	Swell = double(Furthest);
	Bends(Stands, Bent);
	// (with ice on it what is still isn't flat: that comes back once the ice has gone)
	bStill = !bHeld && !bFlows && Strings.Num() == 0 && Stiff.Num() == 0 && Furthest < SomaUprightStands && Fastest < SomaUprightStill;
	if (bStill)
	{
		Flattens();
	}
}

void FSomaUprightSheet::Flattens()
{
	for (int32 k = 0; k < Stands.Num(); ++k)
	{
		Stands[k] = Rising[k] = Bent[k] = 0.f;
	}
	Swell = 0.0;
	bStill = true;
}

void FSomaUprightSheet::Drapes(TConstArrayView<FRod> Rods, const FHow& How)
{
	// (they stand still for it, so that nothing of it is thrown; and it is given the time to draw up what lies between one part of them and the next)
	TArray<FRod, TInlineAllocator<32>> Still;
	Still.Append(Rods.GetData(), Rods.Num());
	for (FRod& Each : Still)
	{
		Each.GoesA = Each.GoesB = FVector::ZeroVector;
	}
	DrapesTo = How.Gives;
	Steps(SomaUprightDrapes, Still, How, FVector::ZeroVector, [] { return 1.0; });
	DrapesTo = 0.0;
	Rising.Init(0.f, Rising.Num());
	// (and they come into it with the first step that they take)
	Cuts.Reset();
}

void FSomaUprightSheet::Finds(TConstArrayView<FRod> Rods, const FHow& How)
{
	for (int32 k = 0; k < Near.Num(); ++k)
	{
		Near[k] = UE_BIG_NUMBER;
		Far[k] = -UE_BIG_NUMBER;
	}
	bHeld = false;
	float LeastHigh = 0.f, MostHigh = 0.f;
	for (const float H : Stands)
	{
		LeastHigh = FMath::Min(LeastHigh, H);
		MostHigh = FMath::Max(MostHigh, H);
	}
	MostHigh = FMath::Max(MostHigh, float(DrapesTo));
	const double Feels = FMath::Max(3.0 * FilmNow + SomaUprightSunk, NeckNow);
	// (for each rod where the surface goes through it: how far aside and up that is, how fast it goes there, and how stout it is; 0: it doesn't)
	TArray<FVector4f, TInlineAllocator<32>> Now;
	Now.SetNumZeroed(Rods.Num());
	for (int32 r = 0; r < Rods.Num(); ++r)
	{
		double Deepest = 0.0;
		const FRod& Rod = Rods[r];
		const double R = Rod.Radius, Long = FVector::Dist(Rod.A, Rod.B);
		if (R <= 0.0 || FMath::Min(Rod.A.X, Rod.B.X) - R - Feels > double(MostHigh) || FMath::Max(Rod.A.X, Rod.B.X) + R + Feels < double(LeastHigh))
		{
			continue;
		}
		const int32 Balls = FMath::Clamp(FMath::CeilToInt32(Long / (SomaUprightBalls * R)), Long > 0.1 ? 1 : 0, 24);
		// (each place that the rod is over: between which heights, and how fast those go. A ball after the other, and all of them make one stretch: a rod has no hollow)
		const double LeastY = FMath::Min(Rod.A.Y, Rod.B.Y) - R + 0.5 * Wide, MostY = FMath::Max(Rod.A.Y, Rod.B.Y) + R + 0.5 * Wide;
		const double LeastZ = FMath::Min(Rod.A.Z, Rod.B.Z) - R, MostZ = FMath::Max(Rod.A.Z, Rod.B.Z) + R;
		const int32 I0 = FMath::Max(FMath::CeilToInt32(LeastY / StepY), 0), I1 = FMath::Min(FMath::FloorToInt32(MostY / StepY), NumY - 1);
		const int32 J0 = FMath::Max(FMath::CeilToInt32(LeastZ / StepZ), 0), J1 = FMath::Min(FMath::FloorToInt32(MostZ / StepZ), NumZ - 1);
		for (int32 j = J0; j <= J1; ++j)
		{
			for (int32 i = I0; i <= I1; ++i)
			{
				const int32 k = j * NumY + i;
				if (There[k] <= 0.f)
				{
					continue;
				}
				const double Y = double(i) * StepY - 0.5 * Wide, Z = double(j) * StepZ;
				double From = UE_BIG_NUMBER, To = -UE_BIG_NUMBER, FromGoes = 0.0, ToGoes = 0.0;
				for (int32 n = 0; n <= Balls; ++n)
				{
					const double T = Balls > 0 ? double(n) / double(Balls) : 0.0;
					const FVector C = FMath::Lerp(Rod.A, Rod.B, T);
					const double In = R * R - FMath::Square(Y - C.Y) - FMath::Square(Z - C.Z);
					if (In <= 0.0)
					{
						continue;
					}
					const double Half = FMath::Sqrt(In), Pace = FMath::Lerp(Rod.GoesA.X, Rod.GoesB.X, T);
					if (C.X - Half < From)
					{
						From = C.X - Half;
						FromGoes = Pace;
					}
					if (C.X + Half > To)
					{
						To = C.X + Half;
						ToGoes = Pace;
					}
				}
				// (only what the surface is at, there: an arm held out far before the rest of somebody is nothing to it)
				const double Reach = Held[k] == EHeld::Through ? NeckNow : Held[k] == EHeld::Free ? FilmNow : 3.0 * FilmNow + SomaUprightSunk, H = double(Stands[k]);
				if (To < From || From - Reach > (DrapesTo > 0.0 ? FMath::Max(H, DrapesTo) : H) || To + Reach < H)
				{
					continue;
				}
				bHeld = true;
				if (const double Deep = FMath::Min(H - From, To - H); Deep > Deepest)
				{
					Deepest = Deep;
					Now[r] = FVector4f(float(Y), float(Z), float(H - From < To - H ? FromGoes : ToGoes), float(R));
				}
				if (float(From) < Near[k])
				{
					Near[k] = float(From);
					NearGoes[k] = float(FromGoes);
					NearOf[k] = int16(r);
				}
				if (float(To) > Far[k])
				{
					Far[k] = float(To);
					FarGoes[k] = float(ToGoes);
					FarOf[k] = int16(r);
				}
			}
		}
	}
	// Somebody who comes against it strikes it wherever they first touch it, and that runs out in rings: what goes down there comes up round it. What follows through close to where something about as stout has struck it strikes nothing any more, as a
	// shin after its foot, or a head after a chest; what is a good deal stouter strikes it once more, as hips after a knee.
	Cuts.SetNumZeroed(Now.Num());
	TArray<int32, TInlineAllocator<32>> Fresh;
	for (int32 r = 0; r < Now.Num(); ++r)
	{
		if (Now[r].W > 0.f && Cuts[r].W <= 0.f)
		{
			Fresh.Add(r);
		}
		else
		{
			Cuts[r] = FVector4f(Now[r].X, Now[r].Y, Cuts[r].Z, Now[r].W);
		}
	}
	// (of those that touch it in the same moment the stoutest does)
	Fresh.Sort([&Now](int32 A, int32 B) { return Now[A].W > Now[B].W; });
	for (const int32 r : Fresh)
	{
		const FVector4f& Is = Now[r];
		float Blow = 0.f;
		for (const FVector4f& By : Cuts)
		{
			if (By.W > 0.f && FMath::Square(By.X - Is.X) + FMath::Square(By.Y - Is.Y) < FMath::Square(By.W + Is.W + float(SomaUprightBy)))
			{
				Blow = FMath::Max(Blow, By.Z);
			}
		}
		if (Blow < 0.75f * Is.W)
		{
			// (no faster than its waves run: whatever is struck harder than that breaks)
			Bumps(Rising, double(Is.X), double(Is.Y), How.Runs * FMath::Tanh(How.Struck * FMath::Square(double(Is.W)) * double(Is.Z) / How.Runs), SomaUprightPatch * FMath::Sqrt(double(Is.W)), 4.0);
			Blow = Is.W;
		}
		Cuts[r] = FVector4f(Is.X, Is.Y, Blow, Is.W);
	}
}

void FSomaUprightSheet::Evens(TArray<float>& Of, int32 Across)
{
	// (the mean of as many to either side, along the one axis and then along the other, and all of it twice: near enough a bell. What is summed goes along, so that a wide one costs no more than a narrow one)
	const auto Row = [Across](const float* From, float* To, int32 Num, int32 Next)
	{
		const float Share = 1.f / float(2 * Across + 1);
		float Sum = From[0] * float(Across + 1);
		for (int32 n = 1; n <= Across; ++n)
		{
			Sum += From[FMath::Min(n, Num - 1) * Next];
		}
		for (int32 n = 0; n < Num; ++n)
		{
			To[n * Next] = Sum * Share;
			Sum += From[FMath::Min(n + Across + 1, Num - 1) * Next] - From[FMath::Max(n - Across, 0) * Next];
		}
	};
	for (int32 Twice = 0; Twice < 2; ++Twice)
	{
		for (int32 j = 0; j < NumZ; ++j)
		{
			Row(&Of[j * NumY], &Scratch[j * NumY], NumY, 1);
		}
		for (int32 i = 0; i < NumY; ++i)
		{
			Row(&Scratch[i], &Of[i], NumZ, NumY);
		}
	}
}

void FSomaUprightSheet::Rounds(TArray<float>& Of, double Radius)
{
	// (the highest of all bowls that hang over it, turned over, with their tops on it, each as round as that: along the one axis, and of that along the other)
	TArray<int32, TInlineAllocator<256>> Top;
	TArray<float, TInlineAllocator<256>> From, Now;
	const auto Row = [&](float* At, int32 Num, int32 Next, double Step)
	{
		const float Bends = float(0.5 * Step * Step / Radius);
		Top.Reset();
		From.Reset();
		Now.SetNumUninitialized(Num);
		for (int32 n = 0; n < Num; ++n)
		{
			Now[n] = At[n * Next];
			if (Now[n] <= -UE_BIG_NUMBER)
			{
				continue;
			}
			float Begins = -UE_BIG_NUMBER;
			while (Top.Num() > 0)
			{
				const int32 Last = Top.Last();
				Begins = 0.5f * (float(n + Last) + (Now[Last] - Now[n]) / (Bends * float(n - Last)));
				if (Begins > From.Last())
				{
					break;
				}
				Top.Pop(EAllowShrinking::No);
				From.Pop(EAllowShrinking::No);
				Begins = -UE_BIG_NUMBER;
			}
			Top.Add(n);
			From.Add(Begins);
		}
		for (int32 n = 0, t = 0; n < Num && Top.Num() > 0; ++n)
		{
			while (t + 1 < Top.Num() && From[t + 1] <= float(n))
			{
				++t;
			}
			At[n * Next] = Now[Top[t]] - Bends * FMath::Square(float(n - Top[t]));
		}
	};
	for (int32 j = 0; j < NumZ; ++j)
	{
		Row(&Of[j * NumY], NumY, 1, StepY);
	}
	for (int32 i = 0; i < NumY; ++i)
	{
		Row(&Of[i], NumZ, NumY, StepZ);
	}
}

void FSomaUprightSheet::Holds(double Seconds, const FHow& How, TFunctionRef<double()> Chance, TConstArrayView<FRod> Rods)
{
	const float Dt = float(Seconds);
	const float Whole = float(How.Film), Neck = float(How.Neck);
	if (bHeld)
	{
		for (int32 k = 0; k < Held.Num(); ++k)
		{
			Broad[k] = Near[k] < Far[k] ? 1.f : 0.f;
			Open[k] = Held[k] == EHeld::Through ? 1.f : 0.f;
		}
		const int32 Across = FMath::Clamp(FMath::RoundToInt32(SomaUprightRound / StepY), 1, 40);
		Evens(Broad, Across);
		Evens(Open, FMath::Max(Across / 2, 1));
	}
	for (int32 j = 0; j < NumZ; ++j)
	{
		for (int32 i = 0; i < NumY; ++i)
		{
			const int32 k = j * NumY + i;
			Takes[k] = Goes[k] = Drives[k] = 0.f;
			Least[k] = -UE_BIG_NUMBER;
			Most[k] = UE_BIG_NUMBER;
			if (There[k] <= 0.f)
			{
				continue;
			}
			EHeld& Its = Held[k];
			const float H = Stands[k];
			if (!(Near[k] < Far[k]))
			{
				// (nobody here any more: it closes, and its film is whole again a while later)
				Its = EHeld::Free;
				Film[k] = FMath::Min(Film[k] + 6.f * Whole * Dt, Whole);
				continue;
			}
			const float From = Near[k], To = Far[k];
			if (Its == EHeld::Free)
			{
				const int32 Of = To - H < H - From ? FarOf[k] : NearOf[k];
				const auto Opens = [&](int32 Beside) { return Held[Beside] == EHeld::Through && Near[Beside] < Far[Beside] && (FarOf[Beside] == Of || NearOf[Beside] == Of); };
				Film[k] = Whole;
				if (How.Gives < SomaUprightTouch)
				{
					Its = EHeld::Through;
				}
				else if (DrapesTo > 0.0)
				{
					Its = EHeld::Over;
				}
				else if (H - From > float(SomaUprightDeep) && To - H > float(SomaUprightDeep))
				{
					Its = EHeld::Through;
				}
				else if ((i > 0 && Opens(k - 1)) || (i < NumY - 1 && Opens(k + 1)) || (j > 0 && Opens(k - NumY)) || (j < NumZ - 1 && Opens(k + NumY)))
				{
					Its = EHeld::Through;
				}
				else
				{
					Its = 0.5f * (From + To) < H || FarGoes[k] > float(SomaUprightOut) ? EHeld::Over : EHeld::Before;
				}
			}
			if (Its == EHeld::Through)
			{
				// (it is drawn along by whoever stands in it, and a little way after them)
				const float Gap = FMath::Max3(From - H, H - To, 0.f);
				if (Gap > 2.f * Neck)
				{
					Its = EHeld::Free;
					Film[k] = 0.f;
					continue;
				}
				Goes[k] = H - From < To - H ? NearGoes[k] : FarGoes[k];
				// (and the less the further it has been drawn out already, for it gets thin)
				const float Thins = FMath::Max(Goes[k] > 0.f ? H : -H, 0.f) / FMath::Max(1.5f * float(How.Gives), 1.f);
				Takes[k] = float(How.Holds) * FMath::Exp(-Gap / FMath::Max(Neck, 0.1f)) / (1.f + Thins * Thins);
				Drives[k] = Takes[k] * Goes[k];
				// what they leave behind them hangs on to them by strings: whoever comes out of it, for those who go in take theirs along behind it
				if (How.Strings > 0.0 && Goes[k] > 5.f && H < From - 0.5f * Neck && Strings.Num() < SomaUprightStrings && Chance() < How.Strings * StepY * StepZ * FMath::Min(Seconds * 8.0, 1.0))
				{
					const FVector Place(double(H), double(i) * StepY - 0.5 * Wide, double(j) * StepZ);
					const bool bNear = Strings.ContainsByPredicate([&Place](const FString& One) { return FVector::DistSquared2D(FVector(One.From.Y, One.From.Z, 0.0), FVector(Place.Y, Place.Z, 0.0)) < SomaUprightApart * SomaUprightApart; });
					if (!bNear && Rods.IsValidIndex(NearOf[k]))
					{
						const FRod& Rod = Rods[NearOf[k]];
						const FVector On(double(From), Place.Y, Place.Z), Way = Rod.B - Rod.A;
						FString& New = Strings.AddDefaulted_GetRef();
						New.From = Place;
						New.To = On;
						New.Mid = 0.5 * (Place + On);
						New.MidGoes = FVector(0.5 * double(Goes[k]), 0.0, 0.0);
						New.Rod = NearOf[k];
						New.Along = FMath::Clamp(((On - Rod.A) | Way) / FMath::Max(Way.SizeSquared(), 1.e-6), 0.0, 1.0);
						New.Off = On - FMath::Lerp(Rod.A, Rod.B, New.Along);
						New.Stout = How.Stout * FMath::Lerp(0.55, 1.35, Chance());
						New.Most = How.Reaches * FMath::Lerp(0.7, 1.3, Chance());
					}
				}
				continue;
			}
			// ---- it lies over somebody: as far as it lets itself be drawn it goes where they press it; then it thins out, first where it is drawn the furthest, and draws back over them from there
			const bool bOut = Its == EHeld::Over;
			const float Drawn = bOut ? To : -From;
			const float Gives = float(How.Gives) * (0.3f + 0.7f * FMath::Min(Broad[k] * 1.4f, 1.f)) * (1.f - 0.45f * FMath::Min(Open[k] * 3.f, 1.f)) * float(FMath::Lerp(0.85, 1.15, SomaUprightGrain(i / 3, j / 3)));
			if (Drawn > Gives)
			{
				Film[k] -= float(How.Draws) * Dt * FMath::Clamp((Drawn - Gives) / (0.25f * Gives) + 0.3f, 0.f, 2.f);
			}
			else if (Film[k] < Whole * float(SomaUprightRolls))
			{
				// (what draws off an opening lies heaped up beside it)
				Film[k] = FMath::Min(Film[k] + Whole * (0.5f + 12.f * Open[k]) * Dt, Whole * FMath::Lerp(1.f, float(SomaUprightRolls), FMath::Min(Open[k] * 3.f, 1.f)));
			}
			if (Film[k] < -float(SomaUprightSunk))
			{
				Its = EHeld::Through;
				continue;
			}
			if (bOut)
			{
				Least[k] = To + Film[k];
				Goes[k] = FarGoes[k];
			}
			else
			{
				Most[k] = From - 0.3f * Film[k];
				Goes[k] = NearGoes[k];
			}
		}
	}
	// Something thick is not the cast of whoever is behind it, or has gone into it: it lies over them as a mound, round on top and running out at its foot, and hollow about them in the same way.
	// (a roundness of less than two of its places is none)
	if (bHeld && How.Rounds > 2.0 * StepY)
	{
		// (bowls that are as round as that on a scale on which every height counts by its logarithm too: there they still are where they are high, and near the plane, where that is most of it, they are bells)
		const float Foot = float(SomaUprightFoot * How.Rounds);
		// (and no higher than it lets itself be drawn out: over what is held out further than that there is only its film, until it opens there)
		const float Up = float(How.Gives) / Foot;
		const auto Lies = [&](TArray<float>& Of, float Way)
		{
			for (int32 k = 0; k < Of.Num(); ++k)
			{
				const float High = FMath::Min(Way * Of[k] / Foot, Up);
				Scratch[k] = High > 0.f ? Foot * (High + FMath::Loge(High)) : -UE_BIG_NUMBER;
			}
			Rounds(Scratch, How.Rounds);
			for (int32 k = 0; k < Of.Num(); ++k)
			{
				if (There[k] > 0.f && Scratch[k] > -8.f * Foot)
				{
					const float Is = Scratch[k] / Foot;
					float High = Is < 1.f ? FMath::Exp(Is) : Is;
					for (int32 n = 0; n < 3; ++n)
					{
						High *= (1.f + Is - FMath::Loge(High)) / (1.f + High);
					}
					// (it is held at the stone, and doesn't stand out right beside it)
					Of[k] = Way * FMath::Max(Way * Of[k], FMath::Min(High * Foot, SomaUprightLeans * Room[k]));
				}
			}
		};
		Lies(Least, 1.f);
		Lies(Most, -1.f);
	}
	if (bHeld)
	{
		// (and what goes along with whoever stands in it goes along that far to every side of them)
		const int32 Across = FMath::Clamp(FMath::RoundToInt32(FMath::Max(0.5 * How.Rounds, SomaUprightAside) / StepY), 1, 40);
		Evens(Takes, Across);
		Evens(Drives, Across);
	}
	// (the film is a liquid: it has no steps in it)
	if (bHeld)
	{
		for (int32 j = 1; j < NumZ - 1; ++j)
		{
			for (int32 i = 1; i < NumY - 1; ++i)
			{
				const int32 k = j * NumY + i;
				if (Held[k] == EHeld::Over || Held[k] == EHeld::Before)
				{
					float Sum = 0.f, Num = 0.f;
					for (const int32 Beside : { k - 1, k + 1, k - NumY, k + NumY })
					{
						if (Held[Beside] == Held[k])
						{
							Sum += Film[Beside];
							Num += 1.f;
						}
					}
					Film[k] += Num > 0.f ? FMath::Min(10.f * Dt, 0.5f) * (Sum / Num - Film[k]) : 0.f;
				}
			}
		}
	}
}

void FSomaUprightSheet::Climbs(double Seconds, TConstArrayView<FRod> Rods)
{
	bool bAny = false;
	for (const FRod& Rod : Rods)
	{
		const double R = Rod.Radius;
		if (Rod.Climbs <= 0.0 || R <= 0.0)
		{
			continue;
		}
		if (!bAny)
		{
			bAny = true;
			FMemory::Memzero(Climb.GetData(), sizeof(float) * size_t(Climb.Num()));
		}
		// (a ball after the other: over each of them a pillar as high as its far side, or as far as it has climbed, which is steep above and runs out at its foot)
		const int32 Balls = FMath::Clamp(FMath::CeilToInt32(FVector::Dist(Rod.A, Rod.B) / (0.5 * R)), 1, 24);
		const double Reach = R + SomaUprightCoat + 3.0 * SomaUprightClimbFoot;
		for (int32 n = 0; n <= Balls; ++n)
		{
			const FVector C = FMath::Lerp(Rod.A, Rod.B, double(n) / double(Balls));
			if (FMath::Abs(C.Y) > 0.5 * Wide || C.Z < 0.0 || C.Z > HighIs || C.X - R > HighAt(C.Y, C.Z) + SomaUprightClimbNear)
			{
				continue;
			}
			// (it doesn't creep up as an even ring: tongues of it run ahead)
			const double Ahead = 1.0 + 0.16 * FMath::Sin(0.53 * C.Z + 2.1 * Clock) * FMath::Sin(0.47 * C.Y - 1.7 * Clock);
			const double Most2 = Rod.Climbs * Ahead, Round = R + SomaUprightCoat;
			if (C.X + Round <= 0.0)
			{
				continue;
			}
			const double Y = C.Y + 0.5 * Wide;
			const int32 I0 = FMath::Max(FMath::CeilToInt32((Y - Reach) / StepY), 0), I1 = FMath::Min(FMath::FloorToInt32((Y + Reach) / StepY), NumY - 1);
			const int32 J0 = FMath::Max(FMath::CeilToInt32((C.Z - Reach) / StepZ), 0), J1 = FMath::Min(FMath::FloorToInt32((C.Z + Reach) / StepZ), NumZ - 1);
			for (int32 j = J0; j <= J1; ++j)
			{
				for (int32 i = I0; i <= I1; ++i)
				{
					const int32 k = j * NumY + i;
					// (over them it lies as round as they are)
					const double Far2 = FMath::Square(double(i) * StepY - Y) + FMath::Square(double(j) * StepZ - C.Z), Off = FMath::Sqrt(Far2) - Round;
					const double High = FMath::Max(FMath::Min(C.X + FMath::Sqrt(FMath::Max(Round * Round - Far2, 0.0)), Most2), 0.0);
					// (its shoulder is round; and it is held at the stone, and doesn't stand out right beside it)
					const double Shoulder = 0.5 - 0.5 * FMath::Tanh(0.62 * Off), Foot = FMath::Exp(-FMath::Max(Off, 0.0) / SomaUprightClimbFoot);
					const float Is = float(High * ((1.0 - SomaUprightClimbShare) * Shoulder + SomaUprightClimbShare * Foot));
					Climb[k] = FMath::Max(Climb[k], FMath::Min(Is, SomaUprightLeans * Room[k]));
				}
			}
		}
	}
	if (!bAny)
	{
		return;
	}
	bHeld = true;
	const float Rises = float(SomaUprightClimbGoes * Seconds);
	for (int32 k = 0; k < Climb.Num(); ++k)
	{
		if (There[k] > 0.f && Climb[k] > 0.5f)
		{
			// (no higher in one step than it can rise in that; and what is higher comes down on it as it does anywhere)
			Least[k] = FMath::Max(Least[k], FMath::Min(Climb[k], Stands[k] + Rises));
			Most[k] = UE_BIG_NUMBER;
		}
	}
}

void FSomaUprightSheet::Bends(const TArray<float>& Of, TArray<float>& Out) const
{
	// (by the eight places round one and not by the four beside it alone: else a ring gets corners, for it runs faster along the rows than across them)
	const double ByY = 1.0 / (StepY * StepY), ByZ = 1.0 / (StepZ * StepZ), Across = (ByY + ByZ) / 12.0;
	const float Its = float(4.0 * Across - 2.0 * (ByY + ByZ)), Beside = float(ByY - 2.0 * Across), Over = float(ByZ - 2.0 * Across), Aslant = float(Across);
	// (beyond the last ones there is nothing)
	const int32 Last = NumY - 1;
	TArray<float, TInlineAllocator<404>> None;
	None.SetNumZeroed(NumY);
	for (int32 j = 0; j < NumZ; ++j)
	{
		const float* const RESTRICT Is = &Of[j * NumY];
		const float* const RESTRICT Below = j > 0 ? Is - NumY : None.GetData();
		const float* const RESTRICT Above = j < NumZ - 1 ? Is + NumY : None.GetData();
		float* const RESTRICT To = &Out[j * NumY];
		To[0] = Its * Is[0] + Beside * Is[1] + Over * (Below[0] + Above[0]) + Aslant * (Below[1] + Above[1]);
		for (int32 i = 1; i < Last; ++i)
		{
			To[i] = Its * Is[i] + Beside * (Is[i - 1] + Is[i + 1]) + Over * (Below[i] + Above[i]) + Aslant * (Below[i - 1] + Below[i + 1] + Above[i - 1] + Above[i + 1]);
		}
		To[Last] = Its * Is[Last] + Beside * Is[Last - 1] + Over * (Below[Last] + Above[Last]) + Aslant * (Below[Last - 1] + Above[Last - 1]);
	}
}

void FSomaUprightSheet::Slips(TArray<float>& Of, const FHow& How, float Furthest) const
{
	if (Slides > 0.0)
	{
		for (const FIntPoint& Each : Rim)
		{
			Of[Each.X] = FMath::Clamp(float(How.Slips) * Of[Each.Y], -Furthest, Furthest);
		}
	}
}

void FSomaUprightSheet::Levels()
{
	const double Deep = FMath::Min(Behind, 500.0);
	if (WeighsFor == Deep)
	{
		return;
	}
	// (from how often each wave that its places can show swings, back to what each place has to do with the next for that. What lies further apart than so many places is left out: by that very long waves, as wide as the opening, swing half as
	// often again as they would)
	WeighsFor = Deep;
	WeightsAll = 0.0;
	constexpr int32 Turns = 32;
	for (int32 n = 0; n <= Weighed; ++n)
	{
		for (int32 m = 0; m <= Weighed; ++m)
		{
			double Sum = 0.0;
			for (int32 b = 0; b <= Turns / 2; ++b)
			{
				for (int32 a = 0; a <= Turns / 2; ++a)
				{
					const double Ty = UE_DOUBLE_TWO_PI * double(a) / double(Turns), Tz = UE_DOUBLE_TWO_PI * double(b) / double(Turns), K = FMath::Sqrt(FMath::Square(Ty / StepY) + FMath::Square(Tz / StepZ));
					const double Times = (a % (Turns / 2) ? 2.0 : 1.0) * (b % (Turns / 2) ? 2.0 : 1.0);
					Sum += Times * K * FMath::Tanh(K * Deep) * FMath::Cos(Ty * double(m)) * FMath::Cos(Tz * double(n));
				}
			}
			const double Apart = FMath::Sqrt(double(m * m + n * n));
			Weights[n][m] = float(Sum / double(Turns * Turns) * FMath::Clamp(0.5 * (double(Weighed) + 1.0 - Apart), 0.0, 1.0));
			WeightsAll += double(Weights[n][m]) * (m > 0 ? 2.0 : 1.0) * (n > 0 ? 2.0 : 1.0);
		}
	}
}

void FSomaUprightSheet::Weighs(const FHow& How)
{
	Levels();
	// Its places with so many more all round them. Beyond the edge it goes on as it stands within it, or lies in its plane, where it is held.
	const int32 WideY = NumY + 2 * Weighed;
	for (int32 j = 0; j < NumZ; ++j)
	{
		FMemory::Memcpy(&Wider[(j + Weighed) * WideY + Weighed], &Stands[j * NumY], sizeof(float) * size_t(NumY));
	}
	const float Slip = Slides > 0.0 ? float(How.Slips) : 0.f, Furthest = float(Slides);
	for (const FIntPoint& Each : Beyond)
	{
		Wider[Each.X] = FMath::Clamp(Slip * Stands[Each.Y], -Furthest, Furthest);
	}
	const float Whole = float(SomaUprightWhole * WeightsAll) * Slip, Pulls = float(How.Pulls);
	TArray<float, TInlineAllocator<424>> Pair;
	Pair.SetNumUninitialized(WideY);
	for (int32 j = 0; j < NumZ; ++j)
	{
		float* const RESTRICT To = &Weight[j * NumY];
		const float* const Mine = &Wider[(j + Weighed) * WideY];
		for (int32 i = 0; i < NumY; ++i)
		{
			To[i] = -Whole * Mine[i + Weighed];
		}
		for (int32 n = 0; n <= Weighed; ++n)
		{
			// (the row so far above and the one so far below it count alike, and so do the places to either side)
			const float* const RESTRICT Above = Mine + n * WideY;
			const float* const RESTRICT Below = Mine - n * WideY;
			float* const RESTRICT Both = Pair.GetData();
			for (int32 i = 0; i < WideY; ++i)
			{
				Both[i] = n > 0 ? Above[i] + Below[i] : Above[i];
			}
			for (int32 m = 0; m <= Weighed; ++m)
			{
				const float By = m > 0 ? Weights[n][m] : 0.5f * Weights[n][0];
				const float* const RESTRICT Left = Both + Weighed - m;
				const float* const RESTRICT Right = Both + Weighed + m;
				for (int32 i = 0; i < NumY; ++i)
				{
					To[i] += By * (Left[i] + Right[i]);
				}
			}
		}
		for (int32 i = 0; i < NumY; ++i)
		{
			To[i] *= Pulls;
		}
	}
}

void FSomaUprightSheet::Parts(TConstArrayView<FRod> Rods, const FHow& How)
{
	if (bFlows)
	{
		FMemory::Memzero(Flow.GetData(), sizeof(float) * size_t(Flow.Num()));
		bFlows = false;
	}
	if (How.Flows <= 0.0 || DrapesTo > 0.0)
	{
		return;
	}
	double Fastest = 0.0;
	for (const FRod& Rod : Rods)
	{
		// The flow round a ball that goes through a liquid, and round its mirror image over the surface, which goes the other way in and out: at the surface nothing of that is left but what goes straight in or out,
		//     R^3 / far^3 * (3 (goes . way) (out . way) - goes . out),   way: from its middle to that place.
		const double R = Rod.Radius, Long = FVector::Dist(Rod.A, Rod.B);
		if (R <= 0.0)
		{
			continue;
		}
		const double Row = Long / (SomaUprightRow * R) + 1.0;
		const int32 Balls = FMath::Clamp(FMath::RoundToInt32(Row), 1, 16);
		for (int32 n = 0; n < Balls; ++n)
		{
			const double T = Balls > 1 ? double(n) / double(Balls - 1) : 0.5;
			const FVector C = FMath::Lerp(Rod.A, Rod.B, T), U = FMath::Lerp(Rod.GoesA, Rod.GoesB, T);
			if (FMath::Abs(C.Y) > 0.5 * Wide || C.Z < 0.0 || C.Z > HighIs || U.SizeSquared() < 1.0)
			{
				continue;
			}
			// (how deep it is under the surface as that stands there now)
			const double Under = (HighAt(C.Y, C.Z) - C.X) / R, D = FMath::Max(Under, SomaUprightLeast) * R, Cut = SomaUprightReaches * R;
			if (Under < SomaUprightOutOfIt || D >= Cut)
			{
				continue;
			}
			const double In = FMath::Clamp((Under - SomaUprightOutOfIt) / (SomaUprightAllIn - SomaUprightOutOfIt), 0.0, 1.0), Share = How.Flows * In * In * (3.0 - 2.0 * In) * Row / double(Balls);
			const double Reach = FMath::Sqrt(Cut * Cut - D * D), Y = C.Y + 0.5 * Wide;
			const int32 I0 = FMath::Max(FMath::CeilToInt32((Y - Reach) / StepY), 0), I1 = FMath::Min(FMath::FloorToInt32((Y + Reach) / StepY), NumY - 1);
			const int32 J0 = FMath::Max(FMath::CeilToInt32((C.Z - Reach) / StepZ), 0), J1 = FMath::Min(FMath::FloorToInt32((C.Z + Reach) / StepZ), NumZ - 1);
			// (so that nothing of it is left at the furthest that it reaches)
			const float Least2 = float(1.0 / (Cut * Cut * Cut)), All = float(Share * R * R * R), Out = float(U.X), Deep = float(D), Apart = float(StepY), First = float(-Y);
			for (int32 j = J0; j <= J1; ++j)
			{
				const float Up = float(double(j) * StepZ - C.Z), Still = float(D * D) + Up * Up, Goes3 = 3.f * Deep * (float(U.X) * Deep + float(U.Z) * Up), Aside3 = 3.f * Deep * float(U.Y);
				float* const RESTRICT To = &Flow[j * NumY];
				for (int32 i = I0; i <= I1; ++i)
				{
					const float Side = float(i) * Apart + First, By = 1.f / (Still + Side * Side);
					To[i] += All * ((Goes3 + Aside3 * Side) * By - Out) * FMath::Max(By * FMath::Sqrt(By) - Least2, 0.f);
				}
			}
			Fastest = FMath::Max(Fastest, U.Size());
			bFlows = true;
		}
	}
	if (!bFlows)
	{
		return;
	}
	// (Somebody's parts lie in each other, and all of them together make it go no faster than they do. And what comes up in one place has gone down elsewhere: there is as much of it as there was.)
	Evens(Flow, FMath::Max(FMath::RoundToInt32(SomaUprightOne / StepY), 1));
	const float Slowest = float(1.0 / (Fastest * Fastest));
	double Sum = 0.0;
	int32 Num = 0;
	for (int32 k = 0; k < Flow.Num(); ++k)
	{
		const float Each = SomaUprightOneIs * Flow[k];
		Flow[k] = There[k] * Each / FMath::Sqrt(1.f + Slowest * Each * Each);
		Sum += double(Flow[k]);
		Num += There[k] > 0.f ? 1 : 0;
	}
	const float Mean = float(Sum / double(FMath::Max(Num, 1)));
	for (int32 k = 0; k < Flow.Num(); ++k)
	{
		Flow[k] -= There[k] * Mean;
	}
}

void FSomaUprightSheet::Waves(double Seconds, const FHow& How)
{
	// A wave on a pool: its weight brings it back as that of a pool so deep does, its springs by how it bends, and its skin by how that bends again. Of its weight's the longer ones run the faster, and of its skin's the shorter ones: a single blow
	// runs out in rings, the small ones first, then the swell, and what is left behind goes on for a while.
	Weighs(How);
	Bends(Stands, Bent);
	Slips(Bent, How, UE_BIG_NUMBER);
	Bends(Bent, Pulled);
	Bends(Rising, Sheared);
	// (what is about to set goes ever more slowly)
	const float Dt = float(Seconds), Tight = float(How.Springs), Skin = float(How.Skin), Thick = float(How.Smooths), Calms = float(How.Calms + 400.0 * SetIs * SetIs * SetIs), Back = -float(Behind);
	const bool bStiff = Stiff.Num() == Stands.Num();
	const float Flies = float(SomaUprightFlies * How.Runs), Breaks = float(FMath::Exp(-SomaUprightBreaks * Seconds));
	const float Topples = float(FMath::Min(How.Breaks * Seconds, 0.15 * FMath::Square(FMath::Min(StepY, StepZ)))), ByY = float(0.5 / StepY), ByZ = float(0.5 / StepZ);
	double In = 0.0;
	// (its own upper edge, while it is being filled, is free: what is beyond that goes as it does)
	for (int32 j = 0; j < NumZ; ++j)
	{
		for (int32 i = 0; i < NumY; ++i)
		{
			const int32 k = j * NumY + i;
			if (There[k] <= 0.f)
			{
				Scratch[k] = 0.f;
				continue;
			}
			const float Is = bStiff ? Stiff[k] : 0.f;
			if (Is >= 1.f)
			{
				Scratch[k] = 0.f;
				continue;
			}
			Scratch[k] = (Rising[k] + Dt * (Tight * Bent[k] - Skin * Pulled[k] - Weight[k] + Thick * Sheared[k] + Drives[k])) / (1.f + Dt * (Calms + 400.f * Is * Is * Is + FMath::Max(Takes[k], 0.f)));
			// (how far it comes down there, or up, because it stands too steep)
			const float Leans = FMath::Square(ByY * (Stands[k + 1] - Stands[k - 1])) + FMath::Square(ByZ * (Stands[k + NumY] - Stands[k - NumY]));
			Sheared[k] = Topples * Bent[k] * Leans / (Leans + float(SomaUprightSteep));
		}
	}
	for (int32 k = 0; k < Stands.Num(); ++k)
	{
		if (There[k] <= 0.f)
		{
			continue;
		}
		if (bStiff && Stiff[k] >= 1.f)
		{
			Rising[k] = 0.f;
			continue;
		}
		float V = Scratch[k];
		if (Held[k] == EHeld::Free || Held[k] == EHeld::Through)
		{
			const float Can = FMath::Clamp(V, -Flies, Flies);
			V = Can + (V - Can) * Breaks;
		}
		// (what somebody pushes aside goes while they push it, and no longer)
		float H = Stands[k] + Dt * (V + (bFlows ? Flow[k] : 0.f)) + Sheared[k];
		if (H < Least[k])
		{
			H = Least[k];
			V = FMath::Max(V, Goes[k]);
		}
		else if (H > Most[k])
		{
			H = Most[k];
			V = FMath::Min(V, Goes[k]);
		}
		if (H < Back)
		{
			// (there is stone behind it)
			H = Back;
			V = FMath::Max(V, 0.f);
		}
		if (Held[k] != EHeld::Free && Goes[k] < 0.f)
		{
			In += double(FMath::Max(Stands[k] - H, 0.f));
		}
		Stands[k] = H;
		Rising[k] = V;
	}
	Collars(Seconds, How, In);
	Slips(Stands, How, float(Slides));
	Slips(Rising, How, UE_BIG_NUMBER);
}

void FSomaUprightSheet::Settles(double Seconds, const FHow& How)
{
	// (a roundness of less than two of its places is none)
	if (How.Rounds <= 2.0 * StepY)
	{
		return;
	}
	const int32 Across = FMath::Clamp(FMath::RoundToInt32(0.5 * How.Rounds / StepY), 1, 40);
	const float By = float(1.0 - FMath::Exp(-SomaUprightEven * Seconds * (1.0 - SetIs)));
	for (TArray<float>* Of : { &Stands, &Rising })
	{
		Drives = *Of;
		Evens(Drives, Across);
		for (int32 k = 0; k < Of->Num(); ++k)
		{
			if (There[k] > 0.f && Held[k] == EHeld::Free)
			{
				(*Of)[k] += (Drives[k] - (*Of)[k]) * By * (Stiff.IsValidIndex(k) ? 1.f - Stiff[k] : 1.f);
			}
		}
	}
}

void FSomaUprightSheet::Collars(double Seconds, const FHow& How, double In)
{
	Owes = bHeld ? Owes + How.Collars * In : 0.0;
	if (Owes <= 0.0)
	{
		return;
	}
	const auto Share = [this](int32 k) { return There[k] > 0.f && Held[k] == EHeld::Free ? FMath::Square(FMath::Min(Broad[k] / float(SomaUprightCollarBy), 1.f)) : 0.f; };
	double All = 0.0;
	for (int32 k = 0; k < Stands.Num(); ++k)
	{
		All += double(Share(k));
	}
	if (All <= 0.0)
	{
		return;
	}
	const double Pace = FMath::Min(Owes / (All * Seconds), SomaUprightCollarGoes * How.Runs);
	for (int32 k = 0; k < Stands.Num(); ++k)
	{
		if (const float Its = Share(k); Its > 0.f)
		{
			Rising[k] = FMath::Max(Rising[k], float(Pace) * Its);
		}
	}
	Owes -= Pace * All * Seconds;
}

void FSomaUprightSheet::Hangs(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, const FVector& Falls)
{
	for (int32 n = Strings.Num() - 1; n >= 0; --n)
	{
		FString& Its = Strings[n];
		Its.Age += Seconds;
		Its.From.X = HighAt(Its.From.Y, Its.From.Z);
		if (Its.Parted < 0.0)
		{
			if (Rods.IsValidIndex(Its.Rod))
			{
				const FRod& Rod = Rods[Its.Rod];
				Its.To = FMath::Lerp(Rod.A, Rod.B, Its.Along) + Its.Off;
			}
			const double Long = FVector::Dist(Its.From, Its.To);
			if (!Rods.IsValidIndex(Its.Rod) || Long > Its.Most || Its.Age > 1.6)
			{
				// (it parts where it holds to them, and nothing of it stays there)
				Its.Parted = 0.0;
				Its.Rod = INDEX_NONE;
			}
		}
		else
		{
			// drawn back into the surface, slowly at first and then ever faster; its end sinks a little on the way
			Its.Parted += Seconds;
			Its.To = Its.From + (Its.To - Its.From) * FMath::Exp(-Seconds * (3.0 + 22.0 * Its.Parted)) + Falls * (0.4 * Its.Parted * FMath::Exp(-6.0 * Its.Parted) * Seconds);
			if (FVector::DistSquared(Its.To, Its.From) < FMath::Square(Its.Stout) || Its.Parted > 1.2)
			{
				Pushes(Its.From.Y, Its.From.Z, 14.0 * Its.Stout, 3.0 + 2.0 * Its.Stout);
				Strings.RemoveAtSwap(n, 1, EAllowShrinking::No);
				continue;
			}
		}
		// (where it comes out of the surface it draws that up into a little hill, as long as something holds its other end)
		Pushes(Its.From.Y, Its.From.Z, 450.0 * Seconds * Its.Stout * (Its.Parted < 0.0 ? 1.0 : FMath::Exp(-8.0 * Its.Parted)), 3.0 + 1.2 * Its.Stout);
		// (its middle: a weight on a string, that hangs through the more the longer it is, and swings)
		const double Long = FMath::Max(FVector::Dist(Its.From, Its.To), 1.0), Hard = FMath::Min(612500.0 / (Long * Long), 3000.0), Swings = 1.4 * FMath::Sqrt(Hard);
		const int32 Parts = FMath::Clamp(FMath::CeilToInt32(Seconds * FMath::Sqrt(Hard) * 2.0), 1, 8);
		const double Dt = Seconds / double(Parts);
		for (int32 k = 0; k < Parts; ++k)
		{
			Its.MidGoes = (Its.MidGoes + Dt * (Hard * (0.5 * (Its.From + Its.To) - Its.Mid) + Falls)) / (1.0 + Dt * Swings);
			Its.Mid += Dt * Its.MidGoes;
		}
	}
}

double FSomaUprightSheet::WideAt(const FString& Is, double Along)
{
	// (as much liquid as it began with, over all of its length; it flares where it comes out of the surface, and where it holds to them. What is on its way back has a bead at its end)
	const double Long = FVector::Dist(Is.From, Is.To), Thin = 0.5 * Is.Stout * FMath::Sqrt(12.0 / (12.0 + Long));
	const double In = FMath::Clamp(Along, 0.0, 1.0) * Long, Back = Long - In, Flare = 1.8 * Is.Stout;
	const double AtFoot = 0.45 * Is.Stout * FMath::Exp(-In / FMath::Max(0.9 * Flare, 0.1)), AtEnd = Is.Parted < 0.0 ? 0.5 * Is.Stout * FMath::Exp(-Back / FMath::Max(0.45 * Flare, 0.1)) : 0.0;
	const double Grows = FMath::Min(Is.Age / 0.05, 1.0);
	double R = (Thin + AtFoot + AtEnd) * Grows;
	if (Is.Parted >= 0.0)
	{
		const double Bead = 0.75 * Is.Stout, Off = Back - Bead;
		R = FMath::Max(R, FMath::Abs(Off) < Bead ? FMath::Sqrt(Bead * Bead - Off * Off) : 0.0);
		R = Back < 0.02 ? 0.0 : R;
	}
	return R;
}

FVector FSomaUprightSheet::LineAt(const FString& Is, double Along)
{
	const FVector By = 2.0 * Is.Mid - 0.5 * (Is.From + Is.To);
	const double T = FMath::Clamp(Along, 0.0, 1.0);
	return Is.From * FMath::Square(1.0 - T) + By * (2.0 * T * (1.0 - T)) + Is.To * FMath::Square(T);
}

// ---- its picture

namespace
{
	/** How far in from its edge its own heaving begins, and how far its rim is bent back into the stone, and out to the side there (cm). */
	constexpr double SomaUprightEdge = 18.0;
	constexpr double SomaUprightBack = 2.5;
	constexpr double SomaUprightOver = 1.2;
	/** How thick its upper edge is while it is being filled, and how far it swells out below that (cm). */
	constexpr double SomaUprightLip = 1.6;
	constexpr double SomaUprightSwells = 4.5;
	/** A string has so many sides, and so many rings along it. */
	constexpr int32 SomaUprightSides = 8;
	constexpr int32 SomaUprightRings = 13;

	/** What a pool's material reads out of a corner's colour: how fast it goes there (red), how far it stands off its level (green), how much of it there is (blue). */
	FColor SomaUprightSays(double Pace, double High)
	{
		return FColor(uint8(FMath::Clamp(FMath::Abs(Pace) * 255.0 / 60.0, 0.0, 255.0)), uint8(127.5 + 127.5 * FMath::Tanh(High / 14.0)), 255, 255);
	}

	/**
	 * Which place in a pool a corner is given (m), for the colours that its material lays over it by that. Those are rows of waves, 30 cm and more from one to the next. On a floor that is hardly seen,
	 * but upright and from near they were a quilt. So they are pushed aside here, twice over, as if somebody had stirred it a while ago: streaks that never repeat. Nowhere so far that it would fold.
	 */
	FVector2D SomaUprightStirred(double Y, double Z)
	{
		const double A = Y + 0.08 * (FMath::Sin(6.3 * Z + 2.1 * Y + 1.3) + 0.45 * FMath::Sin(9.7 * Y - 4.9 * Z + 0.7));
		const double B = Z + 0.08 * (FMath::Sin(5.7 * Y - 2.3 * Z + 4.1) + 0.45 * FMath::Sin(10.3 * Z + 3.7 * Y + 2.6));
		const double C = A + 0.03 * (FMath::Sin(11.9 * B - 3.1 * A + 0.4) + 0.5 * FMath::Sin(17.3 * A + 6.1 * B + 5.2));
		return FVector2D(C, B + 0.03 * (FMath::Sin(12.7 * A + 2.9 * B + 3.3) + 0.5 * FMath::Sin(16.1 * B - 7.3 * A + 1.1)));
	}
}

void FSomaUprightMesh::Lays(double Wide, double Cell, TFunctionRef<double(double Aside)> HighAt, TFunctionRef<double(double Aside)> LowAt)
{
	HalfWide = 0.5 * Wide;
	Cell = FMath::Max(Cell, 0.5);
	At.Reset();
	double Highest = 0.0;
	const int32 Even = FMath::Max(FMath::CeilToInt32(Wide / Cell), 2);
	for (int32 i = 0; i <= Even; ++i)
	{
		// (where the outline is steep, as at the sides of a round arch, its columns lie closer together)
		const double Y = -HalfWide + Wide * double(i) / double(Even);
		if (i > 0)
		{
			const double Was = At.Last();
			const int32 Finer = FMath::Clamp(FMath::CeilToInt32(FMath::Max(FMath::Abs(HighAt(Y) - HighAt(Was)), FMath::Abs(LowAt(Y) - LowAt(Was))) / (1.5 * Cell)), 1, 8);
			for (int32 k = 1; k < Finer; ++k)
			{
				At.Add(FMath::Lerp(Was, Y, double(k) / double(Finer)));
			}
		}
		At.Add(Y);
	}
	Columns = At.Num();
	Top.Reset();
	Foot.Reset();
	for (const double Y : At)
	{
		Top.Add(HighAt(Y));
		Foot.Add(FMath::Min(LowAt(Y), Top.Last()));
		Highest = FMath::Max(Highest, Top.Last() - Foot.Last());
	}
	Rows = FMath::Max(FMath::CeilToInt32(Highest / Cell), 2) + 1;
	// (and one row more at the foot and at the top, and a column more at each side, which are bent back into the stone)
	const int32 Across = Columns + 2, Up = Rows + 2;
	Corners.Reset();
	Corners.SetNumZeroed(Across * Up);
	Normals.Reset();
	Normals.SetNumZeroed(Across * Up);
	Places.Reset();
	Places.SetNumZeroed(Across * Up);
	Says.Reset();
	Says.SetNumZeroed(Across * Up);
	Bulges.Reset();
	Bulges.SetNumZeroed(Across * Up);
	Triangles.Reset();
	for (int32 j = 0; j + 1 < Up; ++j)
	{
		for (int32 i = 0; i + 1 < Across; ++i)
		{
			const int32 A = j * Across + i, B = A + 1, C = A + Across, D = C + 1;
			for (const int32 Each : { A, C, B, B, C, D })
			{
				Triangles.Add(Each);
			}
		}
	}
	// (Where each corner is in the opening once it is full: while it wells up, its colours are drawn up with it. The rows and columns that go back into the stone have the place of those beside them.)
	for (int32 j = 0; j < Up; ++j)
	{
		for (int32 i = 0; i < Across; ++i)
		{
			const int32 Column = FMath::Clamp(i - 1, 0, Columns - 1);
			Places[j * Across + i] = SomaUprightStirred(At[Column] * 0.01, FMath::Lerp(Foot[Column], Top[Column], double(FMath::Clamp(j - 1, 0, Rows - 1)) / double(Rows - 1)) * 0.01);
		}
	}
}

void FSomaUprightMesh::Takes(const FSomaUprightSheet& Of, double Heaves, double Clock)
{
	const int32 Across = Columns + 2, Up = Rows + 2;
	const bool bWhole = Of.GetFilled() >= 1.0;
	// (three long waves that never come together again the same way: as slow as something heavy that breathes)
	const auto Heave = [Heaves, Clock](double Y, double Z) { return Heaves * (0.5 * FMath::Sin(Y * 0.063 + Z * 0.031 + Clock * 0.83) + 0.33 * FMath::Sin(Z * 0.071 - Y * 0.037 - Clock * 1.07 + 1.7) + 0.27 * FMath::Sin(Z * 0.043 + Y * 0.052 - Clock * 0.71 + 4.1)); };
	for (int32 i = 0; i < Columns; ++i)
	{
		const double Y = At[i], Rim = bWhole ? Top[i] : FMath::Clamp(Of.RimAt(Y), Foot[i], Top[i]);
		const bool bOpen = Rim < Top[i] - 0.01;
		for (int32 j = 0; j < Rows; ++j)
		{
			const double Z = FMath::Lerp(Foot[i], Rim, double(j) / double(Rows - 1));
			const double In = FMath::Min(FMath::Min(Z - Foot[i], Top[i] - Z), HalfWide - FMath::Abs(Y)), Free = FMath::Clamp(In / SomaUprightEdge, 0.0, 1.0);
			double X = Of.HighAt(Y, Z) + (Heaves > 0.0 ? Heave(Y, Z) * Free * Free * (3.0 - 2.0 * Free) : 0.0);
			if (bOpen)
			{
				// (its upper edge while it wells up: it swells out over the liquid behind it, and is round)
				const double Below = Rim - Z, Swells = SomaUprightSwells * FMath::Exp(-FMath::Square((Below - 7.0) / 6.0)) * FMath::Clamp((HalfWide - FMath::Abs(Y)) / 6.0, 0.0, 1.0);
				X += Swells - (Below < SomaUprightLip ? SomaUprightLip - FMath::Sqrt(FMath::Max(FMath::Square(SomaUprightLip) - FMath::Square(SomaUprightLip - Below), 0.0)) : 0.0);
			}
			const int32 k = (j + 1) * Across + i + 1;
			Corners[k] = FVector(X, Y, Z);
			Says[k] = SomaUprightSays(Of.PaceAt(Y, Z), X);
		}
	}
	// (which way it faces: by the corners beside it, for the picture has to be smooth and no more than that)
	for (int32 j = 1; j <= Rows; ++j)
	{
		for (int32 i = 1; i <= Columns; ++i)
		{
			const int32 k = j * Across + i;
			Bulges[k] = FVector2D(-Of.BendsAt(Corners[k].Y, Corners[k].Z), 0.0);
			const FVector AlongY = Corners[i < Columns ? k + 1 : k] - Corners[i > 1 ? k - 1 : k], AlongZ = Corners[j < Rows ? k + Across : k] - Corners[j > 1 ? k - Across : k];
			const FVector Faces = (AlongY ^ AlongZ).GetSafeNormal();
			Normals[k] = Faces.IsNearlyZero() ? FVector(1.0, 0.0, 0.0) : Faces;
		}
	}
	// (and the rim that goes back into the stone)
	const auto Bends = [&](int32 k, int32 From, double Aside, double Over)
	{
		Corners[k] = Corners[From] + FVector(-SomaUprightBack, Aside * SomaUprightOver, Over * SomaUprightOver);
		Normals[k] = (Normals[From] + FVector(0.0, Aside, Over)).GetSafeNormal();
		Says[k] = Says[From];
	};
	for (int32 i = 1; i <= Columns; ++i)
	{
		const bool bOpen = !bWhole && Of.RimAt(At[i - 1]) < Top[i - 1] - 0.01;
		Bends(i, Across + i, 0.0, -1.0);
		Bends((Rows + 1) * Across + i, Rows * Across + i, 0.0, bOpen ? 0.0 : 1.0);
	}
	for (int32 j = 0; j < Up; ++j)
	{
		Bends(j * Across, j * Across + 1, -1.0, 0.0);
		Bends(j * Across + Across - 1, j * Across + Across - 2, 1.0, 0.0);
	}
}

void FSomaUprightMesh::LaysStrings()
{
	const int32 Num = SomaUprightStrings * SomaUprightSides * SomaUprightRings;
	Corners.Init(FVector::ZeroVector, Num);
	Normals.Init(FVector(1.0, 0.0, 0.0), Num);
	Places.SetNumZeroed(Num);
	Says.Init(SomaUprightSays(0.0, 0.0), Num);
	Triangles.Reset();
	for (int32 n = 0; n < SomaUprightStrings; ++n)
	{
		for (int32 r = 0; r + 1 < SomaUprightRings; ++r)
		{
			for (int32 a = 0; a < SomaUprightSides; ++a)
			{
				const int32 First = (n * SomaUprightRings + r) * SomaUprightSides, A = First + a, B = First + (a + 1) % SomaUprightSides, C = A + SomaUprightSides, D = B + SomaUprightSides;
				for (const int32 Each : { A, B, C, B, D, C })
				{
					Triangles.Add(Each);
				}
			}
		}
	}
}

void FSomaUprightMesh::TakesStrings(const FSomaUprightSheet& Of)
{
	const TArray<FSomaUprightSheet::FString>& Strings = Of.GetStrings();
	int32 k = 0;
	for (int32 n = 0; n < FMath::Min(Strings.Num(), SomaUprightStrings); ++n)
	{
		const FSomaUprightSheet::FString& One = Strings[n];
		FVector Side = FVector::ZeroVector;
		for (int32 r = 0; r < SomaUprightRings; ++r)
		{
			// (closer together at both ends, where it flares)
			const double T = 0.5 - 0.5 * FMath::Cos(UE_DOUBLE_PI * double(r) / double(SomaUprightRings - 1));
			const FVector C = FSomaUprightSheet::LineAt(One, T), Way = (FSomaUprightSheet::LineAt(One, FMath::Min(T + 0.02, 1.0)) - FSomaUprightSheet::LineAt(One, FMath::Max(T - 0.02, 0.0))).GetSafeNormal();
			Side = (r == 0 ? (FMath::Abs(Way.Z) < 0.8 ? Way ^ FVector::UpVector : Way ^ FVector(0.0, 1.0, 0.0)) : Side - Way * (Side | Way)).GetSafeNormal();
			const FVector Other = Way ^ Side;
			const double R = FSomaUprightSheet::WideAt(One, T);
			for (int32 a = 0; a < SomaUprightSides; ++a, ++k)
			{
				const double Round = UE_DOUBLE_TWO_PI * double(a) / double(SomaUprightSides);
				const FVector Out = Side * FMath::Cos(Round) + Other * FMath::Sin(Round);
				Corners[k] = C + Out * R;
				Normals[k] = Out;
				Places[k] = FVector2D(One.From.Y * 0.01 + 0.01 * R * Round, One.From.Z * 0.01 + 0.01 * T * FVector::Dist(One.From, One.To));
			}
		}
	}
	// (those there are none of are gathered in one place, and nothing is seen of them)
	const FVector Rest = k > 0 ? Corners[0] : FVector::ZeroVector;
	for (; k < Corners.Num(); ++k)
	{
		Corners[k] = Rest;
	}
}
