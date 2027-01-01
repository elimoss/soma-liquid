#include "SomaColumnSheet.h"
#include "SomaSplashSheet.h"

#include "SomaLiquids.h"

namespace
{
	/** A cross-section below this share of the one at rest counts as dry, and one below DrawnFrom of it isn't drawn: surface tension would draw so thin a thread in. */
	constexpr float DryBelow = 0.002f;
	constexpr float DrawnFrom = 0.045f;
	/** An open end goes on only once so much of the cross-section stands in it: surface tension rounds it off, where the flow equations alone would send a pointed tongue ahead. */
	constexpr float EndsFrom = 0.32f;
	constexpr float EndsBy = 0.62f;
	/** A thread thinner than EndsFrom is drawn into what is thicker beside it, at up to this speed (cm/s). */
	constexpr float DrawsIn = 160.f;
	/** A place whose cross-section is more than so many times the one at rest spills. */
	constexpr float SpillsOver = 3.2f;
	/** The state counts as that of rest once nothing is off it by more than this share, for so long (s). */
	constexpr double StillWithin = 0.012;
	constexpr double StillFor = 0.35;
	/** How fast the speed along the line goes over to the one at rest (per second). */
	constexpr double SpeedSettles = 0.8;
	/** A line that goes further than this from one frame to the next (cm) hasn't moved there: it has been put there. */
	constexpr double JumpsFrom = 80.0;
	/** The liquid's middle is never further from the line than so many radii. From ShedsFrom of them on the gravity toward the line can't hold it all: some is left behind as drops. */
	constexpr double LagsMost = 12.0;
	/** (from an end that has it fast it is so many times as far to where it can be as far off as that) */
	constexpr double LagsOver = 3.0;
	constexpr double ShedsFrom = 1.6;
	/** (at most this share of it per second) */
	constexpr double ShedsMost = 1.8;
	/** What strikes a capsule at less than the first pace (cm/s) all passes round it, and from the second on as much leaves the column as is to. Somebody who stands in a stream is in its way, and no spray flies off them: what falls back
	    would be thrown again and again. */
	constexpr double SpraysFrom = 60.0, SpraysWholly = 200.0;
	/** Drops that fall in fill the column up to so many times its cross-section at rest. */
	constexpr float HeapsUpTo = 1.6f;
	/** A drop in the column that goes away from its middle no faster than this (cm/s) stays in it. */
	constexpr double SettlesBelow = 15.0;

	/**
	 * A column that falls draws together into drops. So many of its radii make one, and there are more short ones than long ones; the drop is so much shorter than what it was made of, and it takes so long to draw together (s). Its cross-section goes from the tip
	 * of its head below (0) to the end of its tail above (1) as x^a (1 - x)^b. Each hangs nearly upright, whichever way the column went there, with so much left of its bends, and is so much faster or slower than the next along the column and to the sides (cm/s).
	 */
	constexpr double FallsLong[2] = { 7.0, 30.0 }, FallsShare[2] = { 0.5, 0.85 }, FallsIn[2] = { 0.22, 0.45 }, FallsShape[2] = { 0.8, 2.6 }, FallsUpright = 3.0, FallsBends = 0.15, FallsApart[2] = { 16.0, 5.0 };
	/** It tears where less than this share of its cross-section is left. What is pressed together is no shorter than this share of its length at rest. */
	constexpr float FallsTears = 0.16f;
	constexpr double FallsShortest = 0.25;
	/** A thread between two drops is thinner in its middle than at them: by so much for each time that it is longer than this many times its length at rest. */
	constexpr float FallsThins = 0.25f, FallsThinsFrom = 1.3f;
	/** What tears flies on with so much of its own (cm/s), and what strikes the ground runs off over it with this share of its speed. */
	constexpr double FallsTornBy = 16.0, FallsSpreads = 0.55;
	/** Where it runs down on the ground it is drawn so much wider (a share of its radius). */
	constexpr float FallsFoot = 0.3f;
	/** So much of the column's unrest is gone once its drops are round. */
	constexpr double FallsSmooths = 0.75;

	/** Weights of a Catmull-Rom interpolation between the middle two of four places. */
	void Cubic(float F, float (&W)[4])
	{
		const float F2 = F * F, F3 = F2 * F;
		W[0] = -0.5f * F3 + F2 - 0.5f * F;
		W[1] = 1.5f * F3 - 2.5f * F2 + 1.f;
		W[2] = -1.5f * F3 + 2.f * F2 + 0.5f * F;
		W[3] = 0.5f * F3 - 0.5f * F2;
	}

	/** Van Leer's limited slope. */
	float Slope(float L, float R)
	{
		const float P = L * R;
		return P > 0.f ? 2.f * P / (L + R) : 0.f;
	}

	/** Repeatable, from 0 to 1. */
	double Hashed(uint32 Is)
	{
		Is = (Is ^ (Is >> 16)) * 0x85EBCA6Bu;
		Is = (Is ^ (Is >> 13)) * 0xC2B2AE35u;
		return double(Is ^ (Is >> 16)) / 4294967296.0;
	}
}

// The line

bool FSomaColumnPath::Lays(TConstArrayView<FVector> Points, TConstArrayView<double> Widths, double Cell, bool bInRing, bool bSmooth, const FSomaColumnPath* Like)
{
	Places.Reset();
	Step = 1.0;
	Long = 0.0;
	bRing = false;
	struct FKnot
	{
		FVector At;
		double Wide;
	};
	// (points that lie on each other are one)
	TArray<FKnot> Knots;
	for (int32 n = 0; n < Points.Num(); ++n)
	{
		const double Wide = Widths.Num() > 0 ? Widths[FMath::Min(n, Widths.Num() - 1)] : 1.0;
		if (Knots.Num() == 0 || FVector::DistSquared(Knots[Knots.Num() - 1].At, Points[n]) > 0.01)
		{
			Knots.Add({ Points[n], FMath::Max(Wide, 0.05) });
		}
	}
	if (bInRing && Knots.Num() > 1 && FVector::DistSquared(Knots[Knots.Num() - 1].At, Knots[0].At) <= 0.01)
	{
		Knots.Pop();
	}
	const int32 Has = Knots.Num();
	if (Has < (bInRing ? 3 : 2) || !(Cell > 0.0))
	{
		return false;
	}

	TArray<FKnot> Fine;
	const int32 Spans = bInRing ? Has : Has - 1;
	for (int32 n = 0; n < Spans; ++n)
	{
		const FKnot& One = Knots[n];
		const FKnot& Two = Knots[(n + 1) % Has];
		if (!bSmooth || Has < 3)
		{
			Fine.Add(One);
			continue;
		}
		const FVector Before = n > 0 ? Knots[n - 1].At : bInRing ? Knots[Has - 1].At : One.At * 2.0 - Two.At;
		const FVector After = n + 2 < Has ? Knots[n + 2].At : bInRing ? Knots[(n + 2) % Has].At : Two.At * 2.0 - One.At;
		// (centripetal: it neither loops nor overshoots where points lie unevenly far apart)
		const double T1 = FMath::Sqrt(FMath::Max(FVector::Dist(Before, One.At), 1.e-3));
		const double T2 = T1 + FMath::Sqrt(FMath::Max(FVector::Dist(One.At, Two.At), 1.e-3));
		const double T3 = T2 + FMath::Sqrt(FMath::Max(FVector::Dist(Two.At, After), 1.e-3));
		const int32 Pieces = FMath::Clamp(FMath::CeilToInt32(FVector::Dist(One.At, Two.At) / (0.35 * Cell)), 4, 256);
		for (int32 k = 0; k < Pieces; ++k)
		{
			const double Share = double(k) / double(Pieces);
			const double T = T1 + (T2 - T1) * Share;
			const FVector A1 = Before * ((T1 - T) / T1) + One.At * (T / T1);
			const FVector A2 = One.At * ((T2 - T) / (T2 - T1)) + Two.At * ((T - T1) / (T2 - T1));
			const FVector A3 = Two.At * ((T3 - T) / (T3 - T2)) + After * ((T - T2) / (T3 - T2));
			const FVector B1 = A1 * ((T2 - T) / T2) + A2 * (T / T2);
			const FVector B2 = A2 * ((T3 - T) / (T3 - T1)) + A3 * ((T - T1) / (T3 - T1));
			const double Eased = Share * Share * (3.0 - 2.0 * Share);
			Fine.Add({ B1 * ((T2 - T) / (T2 - T1)) + B2 * ((T - T1) / (T2 - T1)), One.Wide + (Two.Wide - One.Wide) * Eased });
		}
	}
	Fine.Add(bInRing ? Knots[0] : Knots[Has - 1]);

	TArray<double> Far;
	Far.SetNumUninitialized(Fine.Num());
	Far[0] = 0.0;
	for (int32 n = 1; n < Fine.Num(); ++n)
	{
		Far[n] = Far[n - 1] + FVector::Dist(Fine[n - 1].At, Fine[n].At);
	}
	Long = Far[Fine.Num() - 1];
	int32 Pieces = FMath::Clamp(FMath::RoundToInt32(Long / Cell), bInRing ? 8 : 4, 4096);
	const bool bLike = Like && Like->Places.Num() > 0 && Like->bRing == bInRing;
	if (bLike)
	{
		const int32 Had = Like->Places.Num() - (bInRing ? 0 : 1);
		Pieces = FMath::Abs(Long / Cell - double(Had)) < 0.25 * double(Had) ? Had : Pieces;
	}
	Step = Long / double(Pieces);
	bRing = bInRing;
	Places.SetNum(bInRing ? Pieces : Pieces + 1);
	for (int32 n = 0, k = 0; n < Places.Num(); ++n)
	{
		const double At = FMath::Min(double(n) * Step, Long);
		while (k + 2 < Fine.Num() && Far[k + 1] < At)
		{
			++k;
		}
		const double Share = FMath::Clamp((At - Far[k]) / FMath::Max(Far[k + 1] - Far[k], 1.e-9), 0.0, 1.0);
		Places[n].At = Fine[k].At + (Fine[k + 1].At - Fine[k].At) * Share;
		Places[n].Wide = Fine[k].Wide + (Fine[k + 1].Wide - Fine[k].Wide) * Share;
	}

	const int32 Num = Places.Num();
	for (int32 n = 0; n < Num; ++n)
	{
		Places[n].Along = (Places[Wraps(n + 1)].At - Places[Wraps(n - 1)].At).GetSafeNormal(1.e-12, FVector::ForwardVector);
	}
	const auto Square = [](const FVector& Of, const FVector& To) { return Of - To * (Of | To); };
	FVector Over = Square(bLike ? Like->Places[0].Over : FVector::UpVector, Places[0].Along);
	if (Over.SizeSquared() < 0.01)
	{
		Over = Square(FMath::Abs(Places[0].Along.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector, Places[0].Along);
	}
	Places[0].Over = Over.GetSafeNormal();
	const auto Carried = [&](const FPlace& From, const FPlace& To)
	{
		const FVector One = To.At - From.At;
		const double Many = FMath::Max(One.SizeSquared(), 1.e-12);
		const FVector R = From.Over - One * (2.0 / Many * (One | From.Over));
		const FVector T = From.Along - One * (2.0 / Many * (One | From.Along));
		const FVector Two = To.Along - T;
		const double Much = Two.SizeSquared();
		return Square(Much > 1.e-12 ? R - Two * (2.0 / Much * (Two | R)) : R, To.Along).GetSafeNormal(1.e-12, From.Over);
	};
	for (int32 n = 1; n < Num; ++n)
	{
		Places[n].Over = Carried(Places[n - 1], Places[n]);
	}
	double Turned = 0.0;
	if (bRing)
	{
		const FVector Comes = Carried(Places[Num - 1], Places[0]);
		Turned = FMath::Atan2((Places[0].Over ^ Comes) | Places[0].Along, Places[0].Over | Comes);
	}
	for (int32 n = 0; n < Num; ++n)
	{
		FPlace& One = Places[n];
		if (Turned != 0.0)
		{
			const double Back = -Turned * double(n) / double(Num);
			One.Over = One.Over * FMath::Cos(Back) + (One.Along ^ One.Over) * FMath::Sin(Back);
		}
		One.Aside = One.Over ^ One.Along;
	}
	return true;
}

void FSomaColumnPath::Flares(double Over, double By)
{
	if (bRing || !(Over > 0.0))
	{
		return;
	}
	for (int32 n = 0; n < Places.Num(); ++n)
	{
		const double End = FMath::Min(bOpenFirst ? Long : double(n) * Step, bOpenLast ? Long : Long - double(n) * Step);
		Places[n].Wide *= 1.0 + By * FMath::Square(FMath::Clamp(1.0 - End / Over, 0.0, 1.0));
	}
}

double FSomaColumnPath::CapAt(double Along) const
{
	if (!IsOpen() || Places.Num() == 0)
	{
		return 1.0;
	}
	const auto Rounds = [](double From, double Wide) { return FMath::Sqrt(FMath::Max(0.0, 1.0 - FMath::Square(1.0 - FMath::Clamp(From / Wide, 0.0, 1.0)))); };
	return FMath::Min(bOpenFirst ? Rounds(Along, Places[0].Wide) : 1.0, bOpenLast ? Rounds(Long - Along, Places[Places.Num() - 1].Wide) : 1.0);
}

double FSomaColumnPath::LagsAt(int32 n, double InRadii) const
{
	const double Most = InRadii * Places[n].Wide, End = FMath::Min(bFastFirst ? double(n) * Step : Long, bFastLast ? Long - double(n) * Step : Long);
	return bFastFirst || bFastLast ? Most * FMath::SmoothStep(0.0, FMath::Min(LagsOver * Most, 0.5 * Long), End) : Most;
}

FSomaColumnPath::FPlace FSomaColumnPath::Of(double Along) const
{
	if (Places.Num() == 0)
	{
		return FPlace();
	}
	const double At = Along / Step;
	const int32 n = FMath::FloorToInt32(At);
	const FPlace& One = Places[Wraps(n)];
	const FPlace& Two = Places[Wraps(n + 1)];
	const double F = At - double(n);
	FPlace Is;
	Is.At = One.At + (Two.At - One.At) * F;
	Is.Along = (One.Along + (Two.Along - One.Along) * F).GetSafeNormal(1.e-12, One.Along);
	const FVector Over = One.Over + (Two.Over - One.Over) * F;
	Is.Over = (Over - Is.Along * (Over | Is.Along)).GetSafeNormal(1.e-12, One.Over);
	Is.Aside = Is.Over ^ Is.Along;
	Is.Wide = One.Wide + (Two.Wide - One.Wide) * F;
	return Is;
}

double FSomaColumnPath::Nearest(const FVector& P, double& OutAlong, FVector& OutOff) const
{
	OutAlong = 0.0;
	OutOff = FVector::ZeroVector;
	const int32 Num = Places.Num();
	if (Num == 0)
	{
		return double(UE_BIG_NUMBER);
	}
	// A place that is d off has none within reach of b for the next (d - b) cm of the line
	int32 Best = 0;
	double Least = double(UE_BIG_NUMBER);
	for (int32 n = 0; n < Num;)
	{
		const double D = FVector::Dist(P, Places[n].At);
		if (D < Least)
		{
			Least = D;
			Best = n;
		}
		n += FMath::Max(1, FMath::FloorToInt32(FMath::Min((D - Least) / Step, 1.e6)));
	}
	double Nearer = Least * Least;
	OutAlong = double(Best) * Step;
	OutOff = P - Places[Best].At;
	for (int32 k = -1; k <= 0; ++k)
	{
		const int32 n = Best + k;
		if (!bRing && (n < 0 || n + 1 >= Num))
		{
			continue;
		}
		const FVector A = Places[Wraps(n)].At;
		const FVector AB = Places[Wraps(n + 1)].At - A;
		const double Share = FMath::Clamp(((P - A) | AB) / FMath::Max(AB.SizeSquared(), 1.e-12), 0.0, 1.0);
		const FVector Off = P - (A + AB * Share);
		if (Off.SizeSquared() < Nearer)
		{
			Nearer = Off.SizeSquared();
			OutOff = Off;
			OutAlong = (double(n) + Share) * Step;
		}
	}
	if (bRing && OutAlong < 0.0)
	{
		OutAlong += Long;
	}
	return FMath::Sqrt(Nearer);
}

FBox FSomaColumnPath::Round() const
{
	FBox Is(ForceInit);
	for (const FPlace& One : Places)
	{
		Is += FBox(One.At - FVector(One.Wide, One.Wide, One.Wide), One.At + FVector(One.Wide, One.Wide, One.Wide));
	}
	return Is;
}

// The unrest at rest

FSomaColumnRuffles::FSomaColumnRuffles()
{
	// Sums of waves that go round the table a whole number of times: smooth, and without a seam. Wavelengths from 14 to 64 samples
	for (int32 Which = 0; Which < 4; ++Which)
	{
		double Phase[29];
		double Loud[29];
		double Sum = 0.0;
		for (int32 k = 0; k < 29; ++k)
		{
			Phase[k] = UE_DOUBLE_TWO_PI * Hashed(uint32(Which * 97 + k * 13 + 1));
			Loud[k] = (0.4 + 0.6 * Hashed(uint32(Which * 53 + k * 31 + 7))) / FMath::Sqrt(double(k + 8));
			Sum += 0.5 * Loud[k] * Loud[k];
		}
		for (int32 n = 0; n < Samples; ++n)
		{
			double Is = 0.0;
			for (int32 k = 0; k < 29; ++k)
			{
				Is += Loud[k] * FMath::Cos(UE_DOUBLE_TWO_PI * double((k + 8) * n % Samples) / double(Samples) + Phase[k]);
			}
			Hills[Which][n] = float(Is / FMath::Sqrt(Sum));
		}
	}
}

float FSomaColumnRuffles::Read(int32 Which, double At) const
{
	const double Down = FMath::FloorToDouble(At);
	const int32 n = int32(int64(Down) & int64(Samples - 1));
	return FMath::Lerp(Hills[Which][n], Hills[Which][(n + 1) & (Samples - 1)], float(At - Down));
}

FSomaColumnRuffles::FAt FSomaColumnRuffles::Of(double Along, double Clock, double Wide, double Runs, double Much) const
{
	FAt Is;
	if (!(Much > 0.0))
	{
		return Is;
	}
	// 3.4 samples to a radius: bulges are 4 to 19 radii long, as they are on a stream of water, on which those of nine radii grow fastest (Rayleigh and Plateau). Two sets go at different speeds, so that no shape comes by twice
	const double By = 3.4 / FMath::Max(Wide, 0.1);
	const double One = Along - Clock * (0.88 * Runs + 3.0);
	const double Two = Along - Clock * (1.14 * Runs - 4.0);
	Is.Swells = float(Much) * 0.060f * (Read(0, One * By) + Read(1, Two * By));
	Is.Aside = float(Much) * 0.17f * Read(2, One * By * 0.6);
	Is.Over = float(Much) * 0.17f * Read(3, Two * By * 0.6);
	// An ellipse whose long axis turns as one goes along, a turn in about 24 radii
	const double Turn = UE_DOUBLE_TWO_PI * (Along - Clock * 1.03 * Runs) / (12.0 * FMath::Max(Wide, 0.1)) + 0.9 * double(Read(3, One * By * 0.3));
	const float Flat = float(Much) * (0.10f + 0.035f * Read(2, Two * By * 0.5));
	Is.FlatC = Flat * float(FMath::Cos(Turn));
	Is.FlatS = Flat * float(FMath::Sin(Turn));
	return Is;
}

// The surface

void FSomaColumnMesh::Lays(const FSomaColumnPath& Path, int32 InRound, double Apart)
{
	Round = FMath::Clamp(InRound, 3, 128);
	bRing = Path.bRing;
	Apart = FMath::Max(Apart, 0.1);
	const auto InCap = [Apart](double Wide) { return FMath::Clamp(FMath::RoundToInt32(2.4 * Wide / Apart), 5, 10); };
	const int32 Places = Path.Places.Num();
	CapFirst = !bRing && Path.bOpenFirst && Places > 0 ? InCap(Path.Places[0].Wide) : 0;
	CapLast = !bRing && Path.bOpenLast && Places > 0 ? InCap(Path.Places[Places - 1].Wide) : 0;
	const int32 Pieces = FMath::Clamp(FMath::RoundToInt32(Path.Long / Apart), 4, 4096) + CapFirst + CapLast;
	Rings.SetNum(Pieces + 1);
	Puts(Path);
	LaidBetween = Between;
	Cosines.SetNumUninitialized(Round + 1);
	Sines.SetNumUninitialized(Round + 1);
	for (int32 j = 0; j <= Round; ++j)
	{
		Cosines[j] = float(FMath::Cos(UE_DOUBLE_TWO_PI * double(j % Round) / double(Round)));
		Sines[j] = float(FMath::Sin(UE_DOUBLE_TWO_PI * double(j % Round) / double(Round)));
	}
	const int32 Across = Round + 1;
	Off.Init(FVector2f(0.f, 0.f), Rings.Num());
	Wides.Init(0.f, Rings.Num());
	Reach.Init(0.f, Rings.Num() * Across);
	Corners.SetNumUninitialized(Rings.Num() * Across);
	Normals.SetNumUninitialized(Rings.Num() * Across);
	Triangles.Reset();
	Triangles.Reserve(Pieces * Round * 6);
	for (int32 k = 0; k < Pieces; ++k)
	{
		for (int32 j = 0; j < Round; ++j)
		{
			const int32 A = k * Across + j, B = A + 1, C = A + Across, D = C + 1;
			// (Unreal's front face: its normal is (P1 - P2) ^ (P0 - P2))
			Triangles.Append({ A, C, B, B, C, D });
		}
	}
}

bool FSomaColumnMesh::Follows(const FSomaColumnPath& Path)
{
	if (Rings.Num() == 0 || Path.bRing != bRing || (CapFirst > 0) != (Path.bOpenFirst && !bRing) || (CapLast > 0) != (Path.bOpenLast && !bRing))
	{
		return false;
	}
	Puts(Path);
	return Between > 0.7 * LaidBetween && Between < 1.4 * LaidBetween;
}

void FSomaColumnMesh::Puts(const FSomaColumnPath& Path)
{
	Long = Path.Long;
	const int32 Last = Rings.Num() - 1, Places = Path.Places.Num();
	// (the rings of a rounded end lie at even angles of its quarter circle)
	const double First = CapFirst > 0 ? FMath::Min(Path.Places[0].Wide, 0.45 * Long) : 0.0;
	const double Lasts = CapLast > 0 ? FMath::Min(Path.Places[Places - 1].Wide, 0.45 * Long) : 0.0;
	Between = (Long - First - Lasts) / double(FMath::Max(Last - CapFirst - CapLast, 1));
	const auto InCap = [](int32 k, int32 Many, double Wide) { return Wide * (1.0 - FMath::Cos(UE_DOUBLE_HALF_PI * double(k) / double(Many))); };
	for (int32 k = 0; k <= Last; ++k)
	{
		// (a ring's last is its first again, so that the tube closes)
		const double Far = bRing && k == Last ? 0.0 : k < CapFirst ? InCap(k, CapFirst, First) : Last - k < CapLast ? Long - InCap(Last - k, CapLast, Lasts) : First + double(k - CapFirst) * Between;
		const FSomaColumnPath::FPlace Is = Path.Of(Far);
		FRing& One = Rings[k];
		One.At = Is.At;
		One.Along = FVector3f(Is.Along);
		One.Aside = FVector3f(Is.Aside);
		One.Over = FVector3f(Is.Over);
		One.Far = Far;
	}
}

void FSomaColumnMesh::Builds()
{
	const int32 Across = Round + 1;
	const int32 Last = Rings.Num() - 1;
	const float PerAngle = float(double(Round) / (2.0 * UE_DOUBLE_TWO_PI));
	const bool bFalls = Fell.Num() == Rings.Num() && There.Num() == Rings.Num();
	Middles.SetNumUninitialized(Rings.Num());
	for (int32 k = 0; k <= Last; ++k)
	{
		Middles[k] = Rings[k].At + FVector(Rings[k].Aside) * double(Off[k].X) + FVector(Rings[k].Over) * double(Off[k].Y) + (bFalls ? FVector(Fell[k]) : FVector::ZeroVector);
	}
	for (int32 k = 0; k <= Last; ++k)
	{
		FRing At = Rings[k];
		int32 Before = k > 0 ? k - 1 : bRing ? Last - 1 : 0;
		int32 After = k < Last ? k + 1 : bRing ? 1 : Last;
		// (at an open end the slope is taken from one side)
		double Apart = bRing ? 2.0 * Between : Rings[After].Far - Rings[Before].Far;
		if (bFalls)
		{
			// What falls is drawn out and pressed together, and lies another way than the line did
			Before = There[Before] ? Before : k;
			After = There[After] ? After : k;
			const FVector Way = Middles[After] - Middles[Before];
			Apart = FMath::Max(Way.Size(), 0.1);
			if (Before != After && Way.SizeSquared() > 0.01)
			{
				const FQuat4f Turns = FQuat4f::FindBetweenNormals(At.Along, FVector3f(Way / Apart));
				At.Along = Turns.RotateVector(At.Along);
				At.Aside = Turns.RotateVector(At.Aside);
				At.Over = Turns.RotateVector(At.Over);
			}
		}
		const float Per = float(1.0 / FMath::Max(Apart, 1.e-6));
		const float* RESTRICT Here = Reach.GetData() + k * Across;
		const float* RESTRICT Back = Reach.GetData() + Before * Across;
		const float* RESTRICT Fore = Reach.GetData() + After * Across;
		const FVector2f Sways((Off[After].X - Off[Before].X) * Per, (Off[After].Y - Off[Before].Y) * Per);
		const FVector& Middle = Middles[k];
		FVector* RESTRICT Corner = Corners.GetData() + k * Across;
		FVector* RESTRICT Normal = Normals.GetData() + k * Across;
		for (int32 j = 0; j < Round; ++j)
		{
			const float C = Cosines[j], S = Sines[j], R = Here[j];
			const FVector3f Out = At.Aside * C + At.Over * S;
			const FVector3f Turn = At.Over * C - At.Aside * S;
			const float Along = (Fore[j] - Back[j]) * Per + Sways.X * C + Sways.Y * S;
			const float Across1 = R > 0.f ? (Here[j + 1] - Here[j > 0 ? j - 1 : Round - 1]) * PerAngle / FMath::Max(R, 0.05f) : 0.f;
			const FVector3f N = Out - At.Along * Along - Turn * Across1;
			Corner[j] = Middle + FVector(Out * R);
			Normal[j] = FVector(N * (1.f / FMath::Sqrt(N.X * N.X + N.Y * N.Y + N.Z * N.Z)));
		}
		Corner[Round] = Corner[0];
		Normal[Round] = Normal[0];
	}
}

// The column

FSomaColumnSheet::FHow FSomaColumnSheet::FHow::Of(const FSomaLiquidBehaviour& Is, double Pulls, double Runs)
{
	FHow How;
	How.Pulls = FMath::Max(Pulls, 1.0);
	How.Runs = Runs;
	How.Skin = 109.0 * double(Is.Coheres);
	How.Thick = FMath::Max(double(Is.Viscosity), 0.0);
	// (a thick liquid is thrown less: a sheet of it holds together)
	How.Throws = 1.0 / (1.0 + How.Thick / 40.0);
	return How;
}

void FSomaColumnSheet::Lays(const FSomaColumnPath& Along, int32 InCorners)
{
	Path = Along;
	const int32 N = Num();
	Corners = FMath::Clamp(InCorners, 1, 8);
	Rest.SetNumUninitialized(N);
	for (int32 n = 0; n < N; ++n)
	{
		Rest[n] = float(UE_DOUBLE_PI * FMath::Square(Path.Places[n].Wide));
	}
	Much = Rest;
	Runs.Init(0.f, N);
	for (int32 k = 0; k < 2; ++k)
	{
		Off[k].Init(0.f, N);
		OffGoes[k].Init(0.f, N);
		Went[k].Init(0.f, N);
		LineGoes[k].Init(0.f, N);
	}
	bWent = false;
	Fastest = 0.0;
	Caps.SetNumUninitialized(N);
	for (int32 n = 0; n < N; ++n)
	{
		Caps[n] = float(Path.CapAt(double(n) * Path.Step));
	}
	Shape.SetNum(2 * (Corners - 1));
	ShapeGoes.SetNum(2 * (Corners - 1));
	for (int32 m = 0; m < Shape.Num(); ++m)
	{
		Shape[m].Init(0.f, N);
		ShapeGoes[m].Init(0.f, N);
	}
	Meets.Init(FMeets(), N);
	BalanceA.Init(0.f, N);
	BalanceQ.Init(0.f, N);
	BalancedFor[0] = -1.0;
	Thrown.Reset();
	EndsFall();
	bStill = true;
	bHeld = false;
	bKept = true;
	GoneTo = -1.0;
	ComesAt = Hurries = 0.0;
	Filled = 1.0;
	Quiet = 0.0;
	// (the speed at rest comes with the first step; until then it doesn't move)
}

void FSomaColumnSheet::Resamples(int32 N)
{
	const int32 Had = Num();
	const double Per = Path.bRing ? double(Had) / double(N) : double(Had - 1) / double(N - 1);
	TArray<float> New;
	const auto Does = [&](TArray<float>& Of)
	{
		New.SetNumUninitialized(N);
		for (int32 n = 0; n < N; ++n)
		{
			const double At = double(n) * Per;
			const int32 k = FMath::FloorToInt32(At);
			New[n] = FMath::Lerp(Of[Path.Wraps(k)], Of[Path.Wraps(k + 1)], float(At - double(k)));
		}
		Swap(Of, New);
	};
	Does(Rest);
	Does(Much);
	Does(Runs);
	for (int32 k = 0; k < 2; ++k)
	{
		Does(Off[k]);
		Does(OffGoes[k]);
		Does(Went[k]);
		Does(LineGoes[k]);
	}
	for (int32 m = 0; m < Shape.Num(); ++m)
	{
		Does(Shape[m]);
		Does(ShapeGoes[m]);
	}
	FSomaColumnPath Same = Path;
	Same.Places.SetNum(N);
	Same.Step = Path.Long / double(Path.bRing ? N : N - 1);
	for (int32 n = 0; n < N; ++n)
	{
		Same.Places[n] = Path.Of(double(n) * Same.Step);
	}
	Path = Same;
	Caps.Init(1.f, N);
	Meets.Init(FMeets(), N);
	Touches.Reset();
	Thrown.Reset();
	BalanceA.Init(0.f, N);
	BalanceQ.Init(0.f, N);
	BalancedFor[0] = -1.0;
}

void FSomaColumnSheet::Follows(const FSomaColumnPath& Now, const FTransform& Moved)
{
	if (!IsLaid() || Now.bRing != Path.bRing)
	{
		Lays(Now, Corners);
		return;
	}
	if (IsFalling())
	{
		// (It goes by no line any more. Only the space may have moved that all of this is given in: the liquid stays where it is.)
		for (int32 n = 0; n < Num(); ++n)
		{
			const FVector Began = MiddleAt(n) - FVector(Fell[n]);
			Fell[n] = FVector3f(Moved.TransformPosition(MiddleAt(n)) - Began);
			FallGoes[n] = FVector3f(Moved.TransformVectorNoScale(FVector(FallGoes[n])));
			FallForms[n] = FVector3f(Moved.TransformVectorNoScale(FVector(FallForms[n])));
		}
		Weight = Moved.TransformVectorNoScale(Weight);
		return;
	}
	const int32 N = Now.Places.Num();
	if (N != Num())
	{
		Resamples(N);
	}
	double Furthest = 0.0;
	for (int32 n = 0; n < N; ++n)
	{
		Furthest = FMath::Max(Furthest, FVector::DistSquared(Moved.TransformPosition(Path.Places[n].At), Now.Places[n].At));
	}
	const bool bPut = Furthest > JumpsFrom * JumpsFrom;
	bool bOther = false;
	for (int32 n = 0; n < N; ++n)
	{
		const FSomaColumnPath::FPlace& Was = Path.Places[n];
		const FSomaColumnPath::FPlace& To = Now.Places[n];
		if (!bPut)
		{
			const FVector Gone = To.At - Moved.TransformPosition(Was.At);
			const FVector Lags = (Moved.TransformVector(Was.Aside * double(Off[0][n]) + Was.Over * double(Off[1][n])) - Gone).GetClampedToMaxSize(Now.LagsAt(n, LagsMost));
			const FVector Goes = Moved.TransformVector(Was.Aside * double(OffGoes[0][n]) + Was.Over * double(OffGoes[1][n]));
			Off[0][n] = float(Lags | To.Aside);
			Off[1][n] = float(Lags | To.Over);
			OffGoes[0][n] = float(Goes | To.Aside);
			OffGoes[1][n] = float(Goes | To.Over);
			Went[0][n] += float(Gone | To.Aside);
			Went[1][n] += float(Gone | To.Over);
		}
		// (another radius: it is as full as before)
		const float RestNow = float(UE_DOUBLE_PI * FMath::Square(To.Wide));
		if (RestNow != Rest[n])
		{
			bOther |= FMath::Abs(RestNow - Rest[n]) > 0.002f * Rest[n];
			Much[n] *= RestNow / Rest[n];
			Rest[n] = RestNow;
		}
		Caps[n] = float(Now.CapAt(double(n) * Now.Step));
	}
	if (bOther)
	{
		BalancedFor[0] = -1.0;
	}
	GoesFrom *= Now.Long / FMath::Max(Path.Long, 1.e-6);
	Path = Now;
	if (!bPut && Furthest > 1.e-6)
	{
		bWent = true;
		if (bStill)
		{
			// (what stood still ran at its speed all along)
			bStill = !bKept;
			bWakes = bKept;
		}
		Quiet = 0.0;
	}
}

void FSomaColumnSheet::Begins(double Seconds)
{
	if (IsFalling() || (!bWent && Fastest <= 0.0))
	{
		return;
	}
	const float Per = float(1.0 / FMath::Max(Seconds, 1.e-4));
	float Most = 0.f;
	for (int32 n = 0; n < Num(); ++n)
	{
		for (int32 k = 0; k < 2; ++k)
		{
			LineGoes[k][n] = Went[k][n] * Per;
			Went[k][n] = 0.f;
		}
		Most = FMath::Max(Most, LineGoes[0][n] * LineGoes[0][n] + LineGoes[1][n] * LineGoes[1][n]);
	}
	Fastest = FMath::Sqrt(double(Most));
	bWent = false;
}

double FSomaColumnSheet::GetVolume() const
{
	double Is = 0.0;
	for (int32 n = 0; n < Num(); ++n)
	{
		Is += double(Much[n]) * Path.Step * (!Path.bRing && (n == 0 || n == Num() - 1) ? 0.5 : 1.0);
	}
	return Is;
}

void FSomaColumnSheet::LetsGo(double From, double Pace)
{
	if (!bKept)
	{
		return;
	}
	bKept = false;
	bStill = false;
	Quiet = 0.0;
	ComesAt = Hurries = 0.0;
	GoesFrom = FMath::Clamp(From, 0.0, Path.Long);
	GoneTo = 0.0;
	GoesAt = Pace > 0.0 ? Pace : 1.e9;
}

void FSomaColumnSheet::EndsFall()
{
	Fell.Reset();
	FallGoes.Reset();
	FallEnds.Reset();
	Holds.Reset();
	FallForms.Reset();
	FallTimes.Reset();
	Fastest = 0.0;
}

void FSomaColumnSheet::Vanishes()
{
	EndsFall();
	bKept = false;
	bStill = true;
	GoneTo = -1.0;
	ComesAt = Hurries = Filled = 0.0;
	for (int32 n = 0; n < Num(); ++n)
	{
		Much[n] = Runs[n] = 0.f;
	}
	Thrown.Reset();
	Touches.Reset();
}

void FSomaColumnSheet::FallsDown(const FVector& InWeight, TArray<float>&& Ends, double Lively, const FHow& How, double From, double Pace)
{
	const int32 N = Num();
	if (!bKept || N < 2 || Ends.Num() != N)
	{
		return;
	}
	// (what stood still ran at its speed all along)
	const bool bRan = !bStill && !bWakes;
	Holds.SetNumUninitialized(N);
	FallGoes.SetNumUninitialized(N);
	Held = 0.0;
	for (int32 n = 0; n < N; ++n)
	{
		const FSomaColumnPath::FPlace& Is = Path.Places[n];
		const double Along = bRan ? double(Runs[n]) : RunsBy(How) * double(Rest[N / 2] / Rest[n]);
		FallGoes[n] = FVector3f(Is.Along * Along + Is.Aside * double(OffGoes[0][n]) + Is.Over * double(OffGoes[1][n]));
		// (its two ends came out of something: they are closed)
		const bool bEnd = !Path.bRing && ((n == 0 && !Path.bOpenFirst) || (n == N - 1 && !Path.bOpenLast));
		Holds[n] = bEnd || Ends[n] < 0.f || Much[n] <= DrawnFrom * Rest[n] ? 0.f : Much[n] * float(Path.Step);
		Held += double(Holds[n]);
	}
	// Each length of it goes into one drop, and falls as that
	Fell.Init(FVector3f::ZeroVector, N);
	FallForms.Init(FVector3f::ZeroVector, N);
	FallTimes.Init(FVector2f(0.f, 1.f), N);
	const FVector Up = -InWeight.GetSafeNormal();
	const uint32 Seed = uint32(N) * 7919u + uint32(FMath::RoundToInt32(10.0 * (FMath::Abs(Path.Places[0].At.X) + FMath::Abs(Path.Places[0].At.Y)))) * 104729u;
	uint32 Threw = 0u;
	const auto Any = [Seed, &Threw](const double (&Within)[2], double Bent = 1.0) { return FMath::Lerp(Within[0], Within[1], FMath::Pow(Hashed(Seed + 31u * ++Threw), Bent)); };
	Lively = FMath::Clamp(Lively, 0.1, 1.0);
	static constexpr double Whole[2] = { 0.0, 1.0 }, Either[2] = { -1.0, 1.0 };
	for (int32 First = 0; First < N; )
	{
		const double Wide = FMath::Max(Path.Places[First].Wide, 0.1);
		int32 Many = FMath::Max(FMath::RoundToInt32(Any(FallsLong, 2.0) * Wide / (Lively * Path.Step)), 4);
		Many = N - First - Many < FMath::CeilToInt32(FallsLong[0] * Wide / Path.Step) ? N - First : Many;
		double All = 0.0;
		FVector Middle = FVector::ZeroVector, Goes = FVector::ZeroVector;
		for (int32 n = First; n < First + Many; ++n)
		{
			All += double(Holds[n]);
			Middle += MiddleAt(n) * double(Holds[n]);
			Goes += FVector(FallGoes[n]) * double(Holds[n]);
		}
		if (All > 0.0)
		{
			Middle /= All;
			const FVector Lies = (MiddleAt(First + Many - 1) - MiddleAt(First)).GetSafeNormal(1.e-6, Path.Places[First].Along);
			const double Climbs = Lies | Up;
			const FVector Hangs = (Lies + Up * (Climbs < 0.0 ? -FallsUpright : FallsUpright)).GetSafeNormal(1.e-6, Lies);
			// From the tip of its head to the end of its tail: which share of the liquid is how far up. (What went level has as much of a head at the one end as at the other)
			static constexpr int32 Cuts = 48;
			const double Drawn = FMath::Abs(Climbs), A = 1.0 + (FallsShape[0] - 1.0) * Drawn, B = 1.0 + (FallsShape[1] - 1.0) * Drawn * (0.6 + 0.8 * Any(Whole));
			double Under[Cuts + 1], Before = 0.0, Mean = 0.0;
			Under[0] = 0.0;
			for (int32 k = 1; k <= Cuts; ++k)
			{
				const double X = double(k) / double(Cuts), Is = FMath::Pow(X, A) * FMath::Pow(1.0 - X, B);
				Under[k] = Under[k - 1] + 0.5 * (Before + Is);
				Mean += Is * X;
				Before = Is;
			}
			Mean /= FMath::Max(Under[Cuts], 1.e-9);
			const double Long = double(Many) * Path.Step * (1.0 - (1.0 - Any(FallsShare)) * Lively), In = Any(FallsIn) / Lively;
			const double Turn = UE_DOUBLE_TWO_PI * Any(Whole), Aside = FallsApart[1] * Lively * Any(Whole);
			const FSomaColumnPath::FPlace& There = Path.Places[First + Many / 2];
			Goes = Goes / All + Hangs * (FallsApart[0] * Lively * Any(Either)) + (There.Aside * FMath::Cos(Turn) + There.Over * FMath::Sin(Turn)) * Aside;
			const double Far = FMath::Abs((double(First) + 0.5 * double(Many - 1)) * Path.Step - From), Waits = Pace > 0.0 ? (Path.bRing ? FMath::Min(Far, FMath::Abs(Path.Long - Far)) : Far) / Pace : 0.0;
			double Had = 0.0;
			for (int32 n = First; n < First + Many; ++n)
			{
				double Share = (Had + 0.5 * double(Holds[n])) / All;
				Had += double(Holds[n]);
				Share = (Climbs < 0.0 ? 1.0 - Share : Share) * Under[Cuts];
				int32 k = 1;
				while (k < Cuts && Under[k] < Share)
				{
					++k;
				}
				double X = (double(k - 1) + (Share - Under[k - 1]) / FMath::Max(Under[k] - Under[k - 1], 1.e-9)) / double(Cuts) - Mean;
				X = Climbs < 0.0 ? -X : X;
				const FVector Is = MiddleAt(n) - Middle, Bends = Is - Lies * (Is | Lies);
				FallForms[n] = FVector3f(Middle + Hangs * (X * Long) + Bends * FallsBends - MiddleAt(n));
				FallTimes[n] = FVector2f(float(Waits), float(In));
				FallGoes[n] = FVector3f(Goes);
			}
		}
		First += Many;
	}
	FallEnds = MoveTemp(Ends);
	for (float& Each : FallEnds)
	{
		// (a place inside of something solid has no liquid, and goes along with those beside it)
		Each = Each < 0.f ? UE_BIG_NUMBER : FMath::Max(Each, 0.01f);
	}
	Weight = InWeight;
	FallLively = Lively;
	FallClock = 0.0;
	bKept = false;
	bStill = bHeld = bWakes = false;
	Quiet = ComesAt = Hurries = 0.0;
	GoneTo = -1.0;
	Touches.Reset();
	if (Held <= 0.0)
	{
		Vanishes();
	}
}

double FSomaColumnSheet::FormedAt(int32 n, double Clock) const
{
	return FMath::SmoothStep(0.0, 1.0, (Clock - double(FallTimes[n].X)) / FMath::Max(double(FallTimes[n].Y), 1.e-3));
}

void FSomaColumnSheet::FallsOn(double Seconds, TConstArrayView<FRod> Rods)
{
	const int32 N = Num();
	const FVector Down = Weight.GetSafeNormal();
	const double Before = FallClock;
	FallClock += Seconds;
	TArray<FVector, TInlineAllocator<64>> At;
	At.SetNumUninitialized(N);
	double Left = 0.0, Most = 0.0;
	const auto Leaves = [this](int32 n, const FVector& From, double Stirred) -> FThrown&
	{
		FThrown& One = Thrown.AddDefaulted_GetRef();
		One.Place = n;
		One.At = From;
		One.Along = Path.Places[n].Along;
		One.Wide = WideAt(n);
		One.Goes = FVector(FallGoes[n]);
		One.Much = double(Holds[n]);
		One.Stirred = Stirred;
		Holds[n] = Much[n] = 0.f;
		return One;
	};
	for (int32 n = 0; n < N; ++n)
	{
		const FVector Was = MiddleAt(n);
		const double Goes = FMath::Min(FallClock - double(FallTimes[n].X), Seconds);
		if (FallEnds[n] <= 0.f || Goes <= 0.0)
		{
			// (it lies on the ground: what is drawn of it, the closed end of what comes after it, stays there. Or it stands still yet)
			At[n] = Was;
			continue;
		}
		const FVector3f Way = (FallGoes[n] + FVector3f(Weight * (0.5 * Goes))) * float(Goes) + FallForms[n] * float(FormedAt(n, FallClock) - FormedAt(n, Before));
		Fell[n] += Way;
		FallGoes[n] += FVector3f(Weight * Goes);
		FallEnds[n] -= float(FVector(Way) | Down);
		At[n] = MiddleAt(n);
		if (Holds[n] <= 0.f)
		{
			// (nothing is there any more, and it goes along with what is beside it, so that that is closed there)
			FallEnds[n] = FMath::Max(FallEnds[n], 0.01f);
			continue;
		}
		if (FallEnds[n] <= 0.f)
		{
			const FVector3f Back = FVector3f(Down) * FallEnds[n];
			Fell[n] += Back;
			At[n] += FVector(Back);
			Leaves(n, At[n], FallsSpreads * FallLively * FMath::Max(FVector(FallGoes[n]) | Down, 0.0)).Ground = -Down;
			continue;
		}
		for (int32 r = 0; r < Rods.Num(); ++r)
		{
			const FRod& Rod = Rods[r];
			const double Within = Rod.Radius + 0.4 * WideAt(n);
			FVector OnWay, OnRod;
			FMath::SegmentDistToSegmentSafe(Was, At[n], Rod.A, Rod.B, OnWay, OnRod);
			if (FVector::DistSquared(OnWay, OnRod) > Within * Within)
			{
				continue;
			}
			const FVector RodLies = Rod.B - Rod.A;
			const double Share = FMath::Clamp(((OnRod - Rod.A) | RodLies) / FMath::Max(RodLies.SizeSquared(), 1.e-9), 0.0, 1.0);
			const FVector RodGoes = Rod.GoesA + (Rod.GoesB - Rod.GoesA) * Share, RodAlong = RodLies.GetSafeNormal(1.e-6, Path.Places[n].Over), Seen = RodGoes - FVector(FallGoes[n]);
			FThrown& One = Leaves(n, OnWay, 0.6 * (Seen - RodAlong * (Seen | RodAlong)).Size());
			One.Rod = r;
			One.RodAt = OnRod;
			One.RodAlong = RodAlong;
			One.RodRadius = Rod.Radius;
			One.RodGoes = RodGoes;
			break;
		}
	}
	// How long each piece of it is now, and what that makes of its cross-section
	const int32 Pairs = Path.bRing ? N : N - 1;
	TArray<float>& Longs = Scratch[0];
	Longs.Init(0.f, N);
	if (!Path.bRing)
	{
		Longs[0] = Longs[N - 1] = float(0.5 * Path.Step);
	}
	for (int32 n = 0; n < Pairs; ++n)
	{
		const int32 m = Path.Wraps(n + 1);
		const float Half = float(0.5 * (Holds[n] > 0.f && Holds[m] > 0.f ? FVector::Dist(At[m], At[n]) : Path.Step));
		Longs[n] += Half;
		Longs[m] += Half;
	}
	for (int32 n = 0; n < N; ++n)
	{
		if (Holds[n] <= 0.f)
		{
			Much[n] = 0.f;
			continue;
		}
		Much[n] = Holds[n] / FMath::Max(Longs[n], float(FallsShortest * Path.Step));
		if (Much[n] < FallsTears * Rest[n])
		{
			Leaves(n, At[n], FallsTornBy);
			continue;
		}
		Left += double(Holds[n]);
		Most = FMath::Max(Most, double(FallGoes[n].SizeSquared()));
	}
	Fastest = FMath::Sqrt(Most);
	Filled = Left / FMath::Max(Held, 1.e-6);
	if (Left <= 0.0)
	{
		// (what it has thrown in this step is still to be read)
		EndsFall();
		for (int32 n = 0; n < N; ++n)
		{
			Much[n] = Runs[n] = 0.f;
		}
		Filled = 0.0;
		bStill = true;
	}
}

void FSomaColumnSheet::Comes(double Pace, bool bAtOnce, bool bBoth)
{
	const int32 N = Num();
	if (N == 0 || (bKept && !bAtOnce))
	{
		return;
	}
	EndsFall();
	bKept = true;
	bStill = bAtOnce;
	Quiet = 0.0;
	GoneTo = -1.0;
	ComesAt = bAtOnce ? 0.0 : FMath::Max(Pace, 10.0);
	bFromBoth = bBoth && !bAtOnce && !Path.bRing && !Path.bOpenFirst && !Path.bOpenLast;
	Hurries = 0.0;
	Filled = bAtOnce ? 1.0 : 0.0;
	for (int32 n = 0; n < N; ++n)
	{
		Much[n] = bAtOnce ? Rest[n] : 0.f;
		Runs[n] = 0.f;
		for (int32 k = 0; k < 2; ++k)
		{
			Off[k][n] = OffGoes[k][n] = 0.f;
		}
		for (int32 m = 0; m < Shape.Num(); ++m)
		{
			Shape[m][n] = ShapeGoes[m][n] = 0.f;
		}
	}
	BalancedFor[0] = -1.0;
}

void FSomaColumnSheet::Finds(TConstArrayView<FRod> Rods)
{
	const int32 N = Num();
	bHeld = false;
	Touches.Reset();
	for (FMeets& One : Meets)
	{
		One = FMeets();
	}
	if (Rods.Num() == 0 || !bKept)
	{
		return;
	}
	double Widest = 0.0;
	for (const FSomaColumnPath::FPlace& One : Path.Places)
	{
		Widest = FMath::Max(Widest, One.Wide);
	}
	for (int32 r = 0; r < Rods.Num(); ++r)
	{
		const FRod& Rod = Rods[r];
		const FVector AB = Rod.B - Rod.A;
		const double PerLong = 1.0 / FMath::Max(AB.SizeSquared(), 1.e-9);
		// (the axis may have swung off the line by a few radii)
		const double Within = Rod.Radius + 1.9 * Widest;
		FTouch Touch;
		for (int32 n = 0; n < N;)
		{
			const FVector Middle = MiddleAt(n);
			const double Share = FMath::Clamp(((Middle - Rod.A) | AB) * PerLong, 0.0, 1.0);
			const double D = FVector::Dist(Middle, Rod.A + AB * Share);
			if (D > Within)
			{
				const double Swung = FMath::Abs(double(Off[0][n])) + FMath::Abs(double(Off[1][n]));
				n += Swung < 0.1 ? FMath::Max(1, FMath::FloorToInt32((D - Within) / Path.Step)) : 1;
				continue;
			}
			// How much of the cross-section's width the capsule takes
			const double Wide = FMath::Max(WideAt(n), 0.8 * Path.Places[n].Wide) * FMath::Max(double(Caps[n]), 0.25);
			const float Shut = float(FMath::Clamp((Rod.Radius + Wide - D) / (2.0 * Wide), 0.0, 1.0) * FMath::Min(1.0, 1.2 * Rod.Radius / Wide));
			if (Shut > 0.08f && Shut > Touch.Shut && Much[n] > 0.1f * Rest[n])
			{
				Touch = { r, double(n) * Path.Step, Shut, Middle, VelocityAt(n) };
			}
			if (Shut > Meets[n].Shut)
			{
				Meets[n].Shut = Shut;
				Meets[n].Rod = r;
				Meets[n].At = float(Share);
			}
			++n;
		}
		if (Touch.Rod != INDEX_NONE)
		{
			bHeld = true;
			Touches.Add(Touch);
		}
	}
	if (bHeld)
	{
		bStill = false;
		Quiet = 0.0;
	}
}

void FSomaColumnSheet::Parts(double Seconds, TConstArrayView<FRod> Rods, const FHow& How)
{
	if (!bHeld)
	{
		return;
	}
	const int32 N = Num();
	// The nearest place to either side with room for what doesn't leave
	TArray<float>& Open = Scratch[0];
	Open.Init(0.f, N);
	// How much faster each place is to go sideways: spread along the line below, for a column has no corners
	for (int32 k = 0; k < 2; ++k)
	{
		Scratch[1 + k].Init(0.f, N);
	}
	for (int32 n = 0; n < N; ++n)
	{
		const FMeets& Meet = Meets[n];
		if (Meet.Rod == INDEX_NONE || Meet.Shut <= 0.02f)
		{
			continue;
		}
		const FRod& Rod = Rods[Meet.Rod];
		const FSomaColumnPath::FPlace& Is = Path.Places[n];
		const FVector Goes = Rod.GoesA + (Rod.GoesB - Rod.GoesA) * double(Meet.At);
		const FVector RodAlong = (Rod.B - Rod.A).GetSafeNormal(1.e-6, Is.Over);
		// (what runs along the capsule's own axis strikes nothing)
		const FVector Seen = Goes - Is.Along * double(Runs[n]);
		const double Pace = (Seen - RodAlong * (Seen | RodAlong)).Size();

		// It takes the axis of the column along, and flattens it across the way it goes
		const FVector Beside = Goes - Is.Along * (Goes | Is.Along);
		const double Fast = Beside.Size();
		const double Wide = Path.Places[n].Wide;
		if (Fast > 1.0)
		{
			const double Takes = 1.0 - FMath::Exp(-Seconds * 25.0 * double(Meet.Shut));
			const FVector To = Beside * FMath::Min(0.3, 70.0 / Fast);
			Scratch[1][n] = float(((To | Is.Aside) - double(OffGoes[0][n])) * Takes);
			Scratch[2][n] = float(((To | Is.Over) - double(OffGoes[1][n])) * Takes);
			if (Shape.Num() >= 2)
			{
				const double Angle = FMath::Atan2(Beside | Is.Over, Beside | Is.Aside);
				const double Quick = FMath::Sqrt(How.Pulls * 2.0 / Wide + How.Skin * 6.0 / (Wide * Wide * Wide));
				const double Flat = -FMath::Min(0.35 * Fast, 0.35 * Wide * Quick);
				ShapeGoes[0][n] += float((Flat * FMath::Cos(2.0 * Angle) - double(ShapeGoes[0][n])) * Takes);
				ShapeGoes[1][n] += float((Flat * FMath::Sin(2.0 * Angle) - double(ShapeGoes[1][n])) * Takes);
			}
		}

		const float Room = Rest[n] * (1.f - Meet.Shut);
		const float Over = Much[n] - Room;
		if (Over <= 0.f)
		{
			continue;
		}
		const double Share = FMath::Clamp(How.Throws * FMath::SmoothStep(SpraysFrom, SpraysWholly, Pace) * (0.35 + 0.65 * FMath::Min(Pace / 250.0, 1.0)), 0.0, 1.0);
		const float Leaves = Over * float(Share);
		if (double(Leaves) * Path.Step > 0.01)
		{
			FThrown& Is2 = Thrown.AddDefaulted_GetRef();
			Is2.Place = n;
			Is2.At = MiddleAt(n);
			Is2.Along = Is.Along;
			Is2.Wide = FMath::Max(WideAt(n), 0.3 * Wide);
			Is2.Goes = Is.Along * double(Runs[n]);
			Is2.Much = double(Leaves) * Path.Step;
			Is2.Stirred = Pace;
			Is2.Rod = Meet.Rod;
			Is2.RodAt = Rod.A + (Rod.B - Rod.A) * double(Meet.At);
			Is2.RodAlong = RodAlong;
			Is2.RodRadius = Rod.Radius;
			Is2.RodGoes = Goes;
		}
		Open[n] = Over - Leaves;
		Much[n] = Room;
	}
	for (int32 k = 0; k < 2; ++k)
	{
		TArray<float>& More = Scratch[1 + k];
		for (int32 Pass = 0; Pass < 5; ++Pass)
		{
			const float First = More[0];
			float Was = Path.bRing ? More[N - 1] : First;
			for (int32 n = 0; n < N; ++n)
			{
				const float Is = More[n], Next = n + 1 < N ? More[n + 1] : Path.bRing ? First : Is;
				More[n] = 0.25f * (Was + Next) + 0.5f * Is;
				Was = Is;
			}
		}
		for (int32 n = 0; n < N; ++n)
		{
			// (some of the push is lost to the spreading)
			OffGoes[k][n] += 1.35f * More[n];
		}
	}
	// What passes round it comes out on the side that the liquid runs to, and some of it heaps up on the other
	for (int32 n = 0; n < N; ++n)
	{
		if (!(Open[n] > 0.f))
		{
			continue;
		}
		const int32 Way = Runs[n] >= 0.f ? 1 : -1;
		const float Down = FMath::Abs(Runs[n]) > 20.f ? 0.7f : 0.5f;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			int32 To = INDEX_NONE;
			for (int32 k = 1; k < 24 && To == INDEX_NONE; ++k)
			{
				const int32 At = n + (Side == 0 ? Way : -Way) * k;
				if (!Path.bRing && (At < 0 || At >= N))
				{
					break;
				}
				if (Meets[Path.Wraps(At)].Shut < 0.3f)
				{
					To = Path.Wraps(At);
				}
			}
			if (To != INDEX_NONE)
			{
				const int32 Next = Path.Wraps(To + (Side == 0 ? Way : -Way));
				const float Part = Open[n] * (Side == 0 ? Down : 1.f - Down);
				Much[To] += 0.6f * Part;
				Much[Next] += 0.4f * Part;
			}
		}
	}
}

void FSomaColumnSheet::Fluxes(const float* A, const float* U, double Seconds, float K, float InA, float InU, float OutA, float OutU, float* DoesA, float* DoesQ)
{
	const int32 N = Num();
	const float Dt = float(Seconds), PerH = float(1.0 / Path.Step);
	const float Tiny = DryBelow;
	struct FSides
	{
		float AL, UL, AR, UR;
	};
	// What a place gives its two faces, half a step on
	const auto Of = [&](int32 n) -> FSides
	{
		if (n < 0)
		{
			return Path.bRing ? FSides() : FSides{ InA, InU, InA, InU };
		}
		if (n >= N)
		{
			return FSides{ OutA, OutU, OutA, OutU };
		}
		const float Here = A[n], Fast = U[n];
		if (Here <= Tiny * Rest[n])
		{
			return FSides{ Here, Fast, Here, Fast };
		}
		const bool bFirst = n == 0 && !Path.bRing, bLast = n == N - 1 && !Path.bRing;
		const float Al = bFirst ? InA : A[n == 0 ? N - 1 : n - 1], Ar = bLast ? OutA : A[n == N - 1 ? 0 : n + 1];
		const float Ul = bFirst ? InU : U[n == 0 ? N - 1 : n - 1], Ur = bLast ? OutU : U[n == N - 1 ? 0 : n + 1];
		const float Da = Slope(Here - Al, Ar - Here);
		// (the speed of a dry place says nothing)
		const float Du = Al > Tiny * Rest[n] && Ar > Tiny * Rest[n] ? Slope(Fast - Ul, Ur - Fast) : 0.f;
		const float C2OverA = 1.5f * K / FMath::Sqrt(Here);
		const float Half = 0.5f * Dt * PerH;
		const float Ta = -Half * (Fast * Da + Here * Du), Tu = -Half * (Fast * Du + C2OverA * Da);
		return FSides{ FMath::Max(Here - 0.5f * Da + Ta, 0.f), Fast - 0.5f * Du + Tu, FMath::Max(Here + 0.5f * Da + Ta, 0.f), Fast + 0.5f * Du + Tu };
	};
	const auto Hll = [K](float AL, float UL, float AR, float UR, float& Fa, float& Fq)
	{
		const bool bL = AL > 1.e-5f, bR = AR > 1.e-5f;
		Fa = Fq = 0.f;
		if (!bL && !bR)
		{
			return;
		}
		const float RootL = FMath::Sqrt(AL), RootR = FMath::Sqrt(AR);
		const float Cl = FMath::Sqrt(1.5f * K * RootL), Cr = FMath::Sqrt(1.5f * K * RootR);
		const float Sl = !bL ? UR - 4.f * Cr : bR ? FMath::Min(UL - Cl, UR - Cr) : UL - Cl;
		const float Sr = !bR ? UL + 4.f * Cl : bL ? FMath::Max(UL + Cl, UR + Cr) : UR + Cr;
		const float Ql = AL * UL, Qr = AR * UR;
		const float Pl = Ql * UL + K * AL * RootL, Pr = Qr * UR + K * AR * RootR;
		if (Sl >= 0.f)
		{
			Fa = Ql;
			Fq = Pl;
		}
		else if (Sr <= 0.f)
		{
			Fa = Qr;
			Fq = Pr;
		}
		else
		{
			const float Per = 1.f / (Sr - Sl);
			Fa = (Sr * Ql - Sl * Qr + Sl * Sr * (AR - AL)) * Per;
			Fq = (Sr * Pl - Sl * Pr + Sl * Sr * (Qr - Ql)) * Per;
		}
	};
	// Surface tension at an open end and along a thin thread (N stands for what is beyond the last place, -1 for what is before the first)
	const auto Tension = [&](int32 l, int32 r, const FSides& L, const FSides& R, float& Fa, float& Fq)
	{
		const float Al = l < 0 ? InA / Rest[0] : A[l] / Rest[l], Ar = r >= N ? OutA / Rest[N - 1] : A[r] / Rest[r];
		const float Thin = FMath::Min(Al, Ar);
		if (Thin >= EndsFrom)
		{
			return;
		}
		const float Thick = FMath::Max(Al, Ar);
		if (Thin < 0.12f && Thick < EndsBy && (Al > Ar) == (Fa > 0.f))
		{
			// Too little stands in the end for it to go on: it is as if there were a wall
			const float Goes = FMath::Clamp((Thick - EndsFrom) / (EndsBy - EndsFrom), 0.f, 1.f);
			const float Wall = Al > Ar ? K * L.AR * FMath::Sqrt(L.AR) : K * R.AL * FMath::Sqrt(R.AL);
			Fa *= Goes;
			Fq = Wall + (Fq - Wall) * Goes;
		}
		const float In = DrawsIn * Thin * (1.f - Thin / EndsFrom) * FMath::Min(1.f, 8.f * (Thick - Thin));
		if (l >= 0 && r < N)
		{
			Fa += (Ar > Al ? In : -In) * (Ar > Al ? Rest[l] : Rest[r]);
		}
	};
	// (beyond an open end stands its mirror image, so that nothing gets through)
	const auto Mirrored = [](const FSides& Is, bool bFirst) { return bFirst ? FSides{ Is.AL, -Is.UL, Is.AL, -Is.UL } : FSides{ Is.AR, -Is.UR, Is.AR, -Is.UR }; };
	const int32 Before = Path.bRing ? N - 1 : -1;
	const FSides First = Of(0);
	FSides Left = !Path.bRing && Path.bOpenFirst ? Mirrored(First, true) : Of(Before);
	FSides Right = First;
	float FaBefore = 0.f, FqBefore = 0.f;
	Hll(Left.AR, Left.UR, Right.AL, Right.UL, FaBefore, FqBefore);
	Tension(Before, 0, Left, Right, FaBefore, FqBefore);
	for (int32 n = 0; n < N; ++n)
	{
		Left = Right;
		Right = n + 1 < N ? Of(n + 1) : Path.bRing ? First : Path.bOpenLast ? Mirrored(Left, false) : Of(N);
		float Fa = 0.f, Fq = 0.f;
		Hll(Left.AR, Left.UR, Right.AL, Right.UL, Fa, Fq);
		Tension(n, n + 1 < N ? n + 1 : Path.bRing ? 0 : N, Left, Right, Fa, Fq);
		DoesA[n] = (FaBefore - Fa) * PerH;
		DoesQ[n] = (FqBefore - Fq) * PerH;
		FaBefore = Fa;
		FqBefore = Fq;
	}
}

void FSomaColumnSheet::Flows(double Seconds, const FHow& How)
{
	const int32 N = Num();
	const float K = float(How.Pulls / (3.0 * FMath::Sqrt(UE_DOUBLE_PI)));
	// What goes into it, and how fast it is to run: while it comes that is as fast as it comes, and then it slows down everywhere alike, so that nothing piles up
	const bool bComes = ComesAt > 0.0;
	const bool bBoth = bComes && bFromBoth;
	const double Way = How.Runs < 0.0 && !bBoth ? -1.0 : 1.0;
	const float Pace = float(bComes ? Way * ComesAt : RunsBy(How) + Way * Hurries);
	const float Mid = Rest[N / 2];
	const bool bBack = Way < 0.0;
	float FirstU = Pace * Mid / Rest[0], LastU = Pace * Mid / Rest[N - 1];
	// (at an end where it leaves there is as much beyond as inside, unless it is still on its way there)
	float InA = !bKept || (bBack && bComes) ? 0.f : Rest[0];
	float OutA = !bKept || (!bBack && bComes && !bBoth) ? 0.f : Rest[N - 1];
	const bool bWallFirst = !Path.bRing && Path.bOpenFirst, bWallLast = !Path.bRing && Path.bOpenLast;

	TArray<float>& RestU = Scratch[1];
	RestU.SetNumUninitialized(N);
	for (int32 n = 0; n < N; ++n)
	{
		RestU[n] = Pace * Mid / Rest[n] * (bBoth && n >= N / 2 ? -1.f : 1.f);
	}
	LastU = bBoth ? -LastU : LastU;
	double Quickest = 1.0;
	for (int32 n = 0; n < N; ++n)
	{
		if (Much[n] > DryBelow * Rest[n])
		{
			Quickest = FMath::Max(Quickest, FMath::Abs(double(Runs[n])) + 4.0 * FMath::Sqrt(1.5 * double(K) * FMath::Sqrt(double(Much[n]))));
		}
	}
	Quickest = FMath::Max(Quickest, FMath::Abs(double(Pace)) + 4.0 * FMath::Sqrt(1.5 * double(K) * FMath::Sqrt(double(Rest[0]))));
	const int32 Rounds = FMath::Clamp(FMath::CeilToInt32(Seconds * Quickest / (0.45 * Path.Step)), 1, 24);
	const double Dt = Seconds / double(Rounds);
	const float D = float(Dt);

	TArray<float>& DoesA = Scratch[2];
	TArray<float>& DoesQ = Scratch[3];
	DoesA.SetNumUninitialized(N);
	DoesQ.SetNumUninitialized(N);
	// The state at rest isn't one of the discrete equations where the column gets wider or narrower: what they would make of it is taken off
	if (BalancedFor[0] != double(K) || BalancedFor[1] != double(Pace) || FMath::Abs(BalancedFor[2] - Dt) > 0.2 * Dt || FMath::Abs(BalancedFor[3] - Path.Step) > 0.005 * Path.Step)
	{
		Fluxes(Rest.GetData(), RestU.GetData(), Dt, K, Rest[0], bWallFirst ? -FirstU : FirstU, Rest[N - 1], bWallLast ? -LastU : LastU, BalanceA.GetData(), BalanceQ.GetData());
		if (bBoth)
		{
			// (two streams that run into each other are at rest nowhere near the middle, and what they do there is to be seen)
			for (int32 n = FMath::Max(N / 2 - 3, 0); n < FMath::Min(N / 2 + 3, N); ++n)
			{
				BalanceA[n] = BalanceQ[n] = 0.f;
			}
		}
		BalancedFor[0] = double(K);
		BalancedFor[1] = double(Pace);
		BalancedFor[2] = Dt;
		BalancedFor[3] = Path.Step;
	}
	const float Settles = 1.f - float(FMath::Exp(-Dt * SpeedSettles));
	const float Feeds = 1.f - float(FMath::Exp(-Dt * How.Feeds));
	const float Most = FMath::Abs(Pace) + 900.f;
	for (int32 Round = 0; Round < Rounds; ++Round)
	{
		if (bWallFirst)
		{
			InA = Much[0];
			FirstU = -Runs[0];
		}
		if (bWallLast)
		{
			OutA = Much[N - 1];
			LastU = -Runs[N - 1];
		}
		Fluxes(Much.GetData(), Runs.GetData(), Dt, K, InA, FirstU, OutA, LastU, DoesA.GetData(), DoesQ.GetData());
		for (int32 n = 0; n < N; ++n)
		{
			const float A = Much[n];
			const float Share = FMath::Min(A / Rest[n], 1.f);
			const float Balanced = Share * FMath::Sqrt(Share);
			float Now = FMath::Max(A + D * (DoesA[n] - Balanced * BalanceA[n]), 0.f);
			const float Q = A * Runs[n] + D * (DoesQ[n] - Balanced * BalanceQ[n]);
			float U = Now > DryBelow * Rest[n] ? FMath::Clamp(Q / Now, -Most, Most) : RestU[n];
			U += (RestU[n] - U) * Settles;
			if (bKept && !bComes)
			{
				Now += (Rest[n] * (1.f - Meets[n].Shut) - Now) * Feeds;
			}
			Much[n] = Now;
			Runs[n] = U;
		}
		// Viscosity of a thick liquid that is drawn out or pressed together: 3 nu u_ss (Trouton), implicitly
		const double Stiff = 3.0 * How.Thick * Dt / (Path.Step * Path.Step);
		if (Stiff > 0.02)
		{
			// (Thomas; on a ring the seam is taken from the step before)
			TArray<float>& C = Scratch[2];
			TArray<float>& Y = Scratch[3];
			const float S = float(Stiff);
			const auto Face = [&](int32 a, int32 b) { return S * 2.f * FMath::Min(Much[a], Much[b]) / (Rest[a] + Rest[b]); };
			for (int32 n = 0; n < N; ++n)
			{
				const float Mass = FMath::Max(Much[n] / Rest[n], 0.02f);
				const float L = n > 0 ? Face(n - 1, n) : 0.f, R = n < N - 1 ? Face(n, n + 1) : 0.f;
				const float SeamL = n == 0 && Path.bRing ? Face(N - 1, 0) : 0.f, SeamR = n == N - 1 && Path.bRing ? Face(N - 1, 0) : 0.f;
				const float Diag = Mass + L + R + SeamL + SeamR - (n > 0 ? L * C[n - 1] : 0.f);
				C[n] = R / Diag;
				Y[n] = (Mass * Runs[n] + SeamL * Runs[N - 1] + SeamR * Runs[0] + (n > 0 ? L * Y[n - 1] : 0.f)) / Diag;
			}
			for (int32 n = N - 1; n >= 0; --n)
			{
				Runs[n] = Y[n] + (n < N - 1 ? C[n] * Runs[n + 1] : 0.f);
			}
		}
	}
	if (Hurries > 0.0)
	{
		Hurries = FMath::Max(0.0, Hurries * FMath::Exp(-1.2 * Seconds) - 8.0 * Seconds);
	}
}

void FSomaColumnSheet::Swings(double Seconds, const FHow& How)
{
	const int32 N = Num();
	const double H = Path.Step;
	const float Dt = float(Seconds);
	// Carried along by the flow
	ComesFrom.SetNumUninitialized(N);
	bool bCarried = false;
	for (int32 n = 0; n < N; ++n)
	{
		ComesFrom[n] = float(double(n) - double(Runs[n]) * Seconds / H);
		bCarried |= FMath::Abs(Runs[n]) * Dt > 1.e-3f * float(H);
	}
	TArray<float>& New = Scratch[0];
	const auto Carries = [&](TArray<float>& Of, float AtFirst = 0.f, float AtLast = 0.f)
	{
		New.SetNumUninitialized(N);
		for (int32 n = 0; n < N; ++n)
		{
			const int32 k = FMath::FloorToInt32(double(ComesFrom[n]));
			float W[4];
			Cubic(ComesFrom[n] - float(k), W);
			// (what comes in at the mouth is at rest, or goes along with it)
			const auto Get = [&](int32 i) { return Path.bRing ? Of[Path.Wraps(i)] : i < 0 ? AtFirst : i >= N ? AtLast : Of[i]; };
			New[n] = W[0] * Get(k - 1) + W[1] * Get(k) + W[2] * Get(k + 1) + W[3] * Get(k + 2);
		}
		Swap(Of, New);
	};
	if (bCarried)
	{
		for (int32 k = 0; k < 2; ++k)
		{
			Carries(Off[k]);
			Carries(OffGoes[k], LineGoes[k][0], LineGoes[k][N - 1]);
		}
		for (int32 m = 0; m < Shape.Num(); ++m)
		{
			Carries(Shape[m]);
			Carries(ShapeGoes[m]);
		}
	}

	// An open end has the place and the shape of the liquid that stands in it: what a dry place had before says nothing
	const auto Dry = [&](int32 n) { return Much[n] < 0.12f * Rest[n]; };
	const auto Copies = [&](int32 n, int32 From)
	{
		for (int32 k = 0; k < 2; ++k)
		{
			Off[k][n] = Off[k][From];
			OffGoes[k][n] = OffGoes[k][From];
		}
		for (int32 m = 0; m < Shape.Num(); ++m)
		{
			Shape[m][n] = 0.5f * Shape[m][From];
			ShapeGoes[m][n] = 0.5f * ShapeGoes[m][From];
		}
	};
	if (!bKept || bHeld || Filled < 0.9999)
	{
		for (int32 n = 0; n < N; ++n)
		{
			if (!Dry(n))
			{
				continue;
			}
			// A gap from n to End: each half of it goes by the end that it lies next to
			int32 End = n;
			while (End + 1 < N && Dry(End + 1))
			{
				++End;
			}
			if (n == 0 && End == N - 1)
			{
				break;
			}
			const int32 Middle = n == 0 ? n - 1 : End == N - 1 ? End : (n + End) / 2;
			for (int32 k = n; k <= FMath::Min(Middle, n + 3); ++k)
			{
				Copies(k, n - 1);
			}
			for (int32 k = End; k > FMath::Max(Middle, End - 4); --k)
			{
				Copies(k, End + 1);
			}
			n = End;
		}
	}

	// Each swings by itself, and hands it on along the line. Half implicit for a thin liquid (it loses nothing by the reckoning), fully for a thick one, which creeps back.
	// What the neighbours do is a push that comes first, before the half-implicit step and not within it: pushes of places as they are and steps of a half-implicit swing both keep the energy, and so does one after the other. Worked out
	// within the step, the shortest waves grew by 1 + C2 Dt2 a step until single places stood out as spikes (pulled hard, or with places close together)
	const float PerH2 = float(1.0 / (H * H)), Evens = FMath::Min(float(How.Smooths) * PerH2, 0.2f / Dt);
	const auto Swing = [&](TArray<float>& Is, TArray<float>& Goes, const TArray<float>* Beside, auto Stiffness, auto Along, auto Damps, auto Limit)
	{
		New.SetNumUninitialized(N);
		for (int32 n = 0; n < N; ++n)
		{
			const int32 l = n > 0 ? n - 1 : Path.bRing ? N - 1 : 0, r = n < N - 1 ? n + 1 : Path.bRing ? 0 : N - 1;
			// (explicit, so no stiffer than a step allows: up to 1 / Dt2 it is stable)
			const float C2 = FMath::Min(float(Along(n)) * PerH2, 0.5f / (Dt * Dt));
			New[n] = C2 * (Is[l] - 2.f * Is[n] + Is[r]) + Evens * (Goes[l] - 2.f * Goes[n] + Goes[r]);
		}
		for (int32 n = 0; n < N; ++n)
		{
			const float K = float(Stiffness(n)), G = float(Damps(n));
			const float T = FMath::Clamp(0.5f + 0.5f * G * Dt, 0.5f, 1.f);
			const float Was = Goes[n] + New[n] * Dt;
			// (it is slowed down against the line, which may go somewhere itself)
			const float By = Beside ? G * Dt * (*Beside)[n] : 0.f;
			float V = (Was * (1.f - K * T * (1.f - T) * Dt * Dt) - K * Dt * Is[n] + By) / (1.f + G * Dt + K * T * T * Dt * Dt);
			float X = Is[n] + Dt * ((1.f - T) * Was + T * V);
			const float Most = float(Limit(n));
			if (FMath::Abs(X) > Most)
			{
				X = X > 0.f ? Most : -Most;
				V *= 0.5f;
			}
			Is[n] = X;
			Goes[n] = V;
		}
	};
	const auto Wide = [&](int32 n) { return FMath::Max(WideAt(n), 0.35 * Path.Places[n].Wide); };
	for (int32 k = 0; k < 2; ++k)
	{
		Swing(Off[k], OffGoes[k], &LineGoes[k],
			[&](int32 n) { const double Far2 = FMath::Square(double(Off[0][n])) + FMath::Square(double(Off[1][n])); return How.Pulls / FMath::Sqrt(FMath::Square(Wide(n)) + Far2); },
			[&](int32 n) { return 0.25 * How.Pulls * Wide(n) + How.Skin / Wide(n); },
			[&](int32 n) { return How.Calms + 0.5 * How.Thick / FMath::Square(Wide(n)) + 1.2 * double(FMath::Max(0.f, 1.f - Much[n] / Rest[n])); },
			[&](int32 n) { return Path.LagsAt(n, LagsMost + 2.0); });
	}
	for (int32 i = 0; i < Shape.Num(); ++i)
	{
		const double m = double(2 + i / 2);
		Swing(Shape[i], ShapeGoes[i], nullptr,
			[&](int32 n) { const double R = Wide(n); return How.Pulls * m / R + How.Skin * m * (m * m - 1.0) / (R * R * R); },
			[&](int32 n) { return 0.5 * How.Pulls * Wide(n) / (m + 1.0); },
			[&](int32 n) { return How.Calms * (0.5 + 0.5 * m) + 2.0 * m * (m - 1.0) * How.Thick / FMath::Square(Wide(n)); },
			[&](int32 n) { return 0.42 / FMath::Sqrt(m - 1.0) * WideAt(n); });
	}
}

void FSomaColumnSheet::Goes(double Seconds)
{
	if (GoneTo < 0.0)
	{
		return;
	}
	const int32 N = Num();
	const double Was = GoneTo;
	GoneTo += FMath::Min(GoesAt * Seconds, 2.0 * Path.Long + 1.0);
	bool bAny = false;
	for (int32 n = 0; n < N; ++n)
	{
		double Far = FMath::Abs(double(n) * Path.Step - GoesFrom);
		if (Path.bRing)
		{
			Far = FMath::Min(Far, Path.Long - Far);
		}
		if (Far > GoneTo)
		{
			bAny |= Much[n] > DryBelow * Rest[n];
			continue;
		}
		if (Much[n] > DrawnFrom * Rest[n])
		{
			const FSomaColumnPath::FPlace& Is = Path.Places[n];
			FThrown& One = Thrown.AddDefaulted_GetRef();
			One.Place = n;
			One.At = MiddleAt(n);
			One.Along = Is.Along;
			One.Wide = WideAt(n);
			One.Goes = Is.Along * double(Runs[n]) + Is.Aside * double(OffGoes[0][n]) + Is.Over * double(OffGoes[1][n]);
			One.Much = double(Much[n]) * Path.Step;
			// (the pressure in it, set free)
			One.Stirred = 45.0 + 45.0 * FMath::Exp(-FMath::Max(Far, Was) / 60.0);
		}
		Much[n] = 0.f;
	}
	if (!bAny)
	{
		GoneTo = -1.0;
		for (int32 n = 0; n < N; ++n)
		{
			Much[n] = Runs[n] = 0.f;
		}
		Filled = 0.0;
		bStill = true;
	}
}

void FSomaColumnSheet::Spills(double Seconds, const FHow& How)
{
	for (int32 n = 0; n < Num(); ++n)
	{
		float Over = Much[n] - SpillsOver * Rest[n];
		if (Fastest > 0.0 && Path.Places[n].Wide > 0.0)
		{
			// What the line has run away from
			const double Far = FMath::Sqrt(FMath::Square(double(Off[0][n])) + FMath::Square(double(Off[1][n]))) / Path.Places[n].Wide - ShedsFrom;
			Over = Far > 0.0 && Much[n] > 0.3f * Rest[n] ? FMath::Max(Over, Much[n] * float(FMath::Min(1.2 * Far, ShedsMost) * Seconds)) : Over;
		}
		if (Over > 0.f)
		{
			const FSomaColumnPath::FPlace& Is = Path.Places[n];
			FThrown& One = Thrown.AddDefaulted_GetRef();
			One.Place = n;
			One.At = MiddleAt(n);
			One.Along = Is.Along;
			One.Wide = WideAt(n);
			One.Goes = Is.Along * double(Runs[n]) + Is.Aside * double(OffGoes[0][n]) + Is.Over * double(OffGoes[1][n]);
			One.Much = double(Over) * Path.Step;
			One.Stirred = 0.8 * FMath::Sqrt(How.Pulls * One.Wide);
			Much[n] -= Over;
		}
	}
}

void FSomaColumnSheet::Looks(double Seconds, const FHow& How)
{
	const int32 N = Num();
	double Sum = 0.0, All = 0.0, Worst = 0.0;
	for (int32 n = 0; n < N; ++n)
	{
		Sum += double(FMath::Min(Much[n], Rest[n]));
		All += double(Rest[n]);
		const double Wide = Path.Places[n].Wide;
		const double Quick = FMath::Sqrt(How.Pulls * Wide);
		Worst = FMath::Max(Worst, 0.5 * FMath::Abs(double(Much[n] / Rest[n]) - 1.0));
		for (int32 k = 0; k < 2; ++k)
		{
			Worst = FMath::Max(Worst, FMath::Max(0.6 * FMath::Abs(double(Off[k][n])) / Wide, 0.6 * FMath::Abs(double(OffGoes[k][n])) / Quick));
		}
		for (int32 m = 0; m < Shape.Num(); ++m)
		{
			Worst = FMath::Max(Worst, FMath::Max(FMath::Abs(double(Shape[m][n])) / Wide, 0.7 * FMath::Abs(double(ShapeGoes[m][n])) / Quick));
		}
	}
	Filled = All > 0.0 ? Sum / All : 0.0;
	if (ComesAt > 0.0)
	{
		// There: the far end is reached (or, on a ring, nearly all of it is back. From both ends: they have met)
		const int32 End = How.Runs < 0.0 ? 0 : N - 1;
		if (bFromBoth ? FMath::Min(Much[N / 2 - 1] / Rest[N / 2 - 1], Much[N / 2] / Rest[N / 2]) > 0.7f : !HasMouth(How) ? Filled > 0.93 : Much[End] > 0.5f * Rest[End])
		{
			Hurries = Path.IsOpen() ? 0.0 : FMath::Max(0.0, ComesAt - FMath::Abs(How.Runs));
			ComesAt = 0.0;
			// (what is taken off for a column at rest is another now, for one that runs one way)
			BalancedFor[0] = bFromBoth ? -1.0 : BalancedFor[0];
			for (int32 n = 0; bFromBoth && n < N; ++n)
			{
				// (they have lost most of their pace on each other: with all of it what still comes piles up there into a ball)
				Runs[n] *= 0.3f;
			}
			bFromBoth = false;
		}
		Quiet = 0.0;
		return;
	}
	Quiet = Worst < StillWithin && !bHeld && bKept && Hurries <= 0.0 ? Quiet + Seconds : 0.0;
	if (Quiet > StillFor)
	{
		bStill = true;
		Quiet = 0.0;
		Filled = 1.0;
		for (int32 n = 0; n < N; ++n)
		{
			Much[n] = Rest[n];
			for (int32 k = 0; k < 2; ++k)
			{
				Off[k][n] = OffGoes[k][n] = 0.f;
			}
			for (int32 m = 0; m < Shape.Num(); ++m)
			{
				Shape[m][n] = ShapeGoes[m][n] = 0.f;
			}
		}
	}
}

void FSomaColumnSheet::Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, TFunctionRef<double()> Chance)
{
	Thrown.Reset();
	if (!IsLaid() || !(Seconds > 0.0))
	{
		return;
	}
	if (IsFalling())
	{
		FallsOn(Seconds, Rods);
		return;
	}
	if ((bStill && Rods.Num() > 0) || bWakes)
	{
		// It ran at its speed all along
		for (int32 n = 0; n < Num(); ++n)
		{
			Runs[n] = bKept ? float(RunsBy(How)) * Rest[Num() / 2] / Rest[n] : 0.f;
		}
	}
	bWakes = false;
	Finds(Rods);
	if (bStill)
	{
		return;
	}
	if (ComesAt > 0.0 && !HasMouth(How))
	{
		for (int32 n = 0; n < Num(); ++n)
		{
			Much[n] += Rest[n] * float(FMath::Min(1.0, Seconds * ComesAt / FMath::Max(Path.Long, 1.0)));
			Runs[n] = float(RunsBy(How));
		}
	}
	Goes(Seconds);
	if (bStill)
	{
		return;
	}
	Parts(Seconds, Rods, How);
	Flows(Seconds, How);
	Swings(Seconds, How);
	Spills(Seconds, How);
	Looks(Seconds, How);
}

void FSomaColumnSheet::Adds(double Along, double Volume, const FVector& Going, double Angle)
{
	const int32 Mid = FMath::RoundToInt32(Along / Path.Step);
	static constexpr float Weights[3] = { 0.4f, 0.23f, 0.07f };
	for (int32 k = -2; k <= 2; ++k)
	{
		if (!Path.bRing && (Mid + k < 0 || Mid + k >= Num()))
		{
			continue;
		}
		const int32 n = Path.Wraps(Mid + k);
		const FSomaColumnPath::FPlace& Is = Path.Places[n];
		const float More = float(Volume / Path.Step) * Weights[k < 0 ? -k : k];
		const float Was = Much[n];
		const float Now = Was + More;
		if (!(Now > 0.f))
		{
			continue;
		}
		const float Part = More / Now;
		// (where it is heaped up already, before somebody who stands in it, what falls in stirs it and no more: the heap would throw it out again)
		Much[n] = Was + More * FMath::Clamp(HeapsUpTo - Was / Rest[n], 0.f, 1.f);
		Runs[n] += (float(Going | Is.Along) - Runs[n]) * Part;
		OffGoes[0][n] += (float(Going | Is.Aside) - OffGoes[0][n]) * Part;
		OffGoes[1][n] += (float(Going | Is.Over) - OffGoes[1][n]) * Part;
		// It lies on the side that it came from: a hill as wide as a corner of the highest mode
		const double Wide = FMath::Max(WideAt(n), 0.35 * Path.Places[n].Wide);
		for (int32 i = 0; i < Shape.Num(); ++i)
		{
			const double m = double(2 + i / 2);
			const double Hill = double(More) / (UE_DOUBLE_PI * Wide) * FMath::Exp(-0.12 * m * m);
			Shape[i][n] += float(Hill * ((i & 1) ? FMath::Sin(m * Angle) : FMath::Cos(m * Angle)));
		}
	}
	bStill = false;
	Quiet = 0.0;
}

bool FSomaColumnSheet::Takes(const FVector& At, const FVector& Goes, double Volume, double Seconds)
{
	if (!bKept || !IsLaid())
	{
		return false;
	}
	double Along = 0.0;
	FVector Off2;
	const double D = Path.Nearest(At, Along, Off2);
	const double Way = Goes.Size() * Seconds;
	const FSomaColumnPath::FPlace Is = Path.Of(Along);
	const double Widest = 2.2 * Is.Wide + Way;
	if (D > Widest)
	{
		return false;
	}
	// How near its way since the last step came to the middle of the column, which may be swinging itself
	const int32 n = Path.Wraps(FMath::RoundToInt32(Along / Path.Step));
	const auto Square = [&](const FVector& V) { return V - Path.Places[n].Along * (V | Path.Places[n].Along); };
	const FVector AB = Square(Goes - VelocityAt(n)) * Seconds, A = Square(At - MiddleAt(n)) - AB;
	if ((A | AB) > 0.0 && AB.SizeSquared() > FMath::Square(SettlesBelow * Seconds))
	{
		// (it was on its way out all along: it has only just been thrown)
		return false;
	}
	const double Share = FMath::Clamp(-(A | AB) / FMath::Max(AB.SizeSquared(), 1.e-9), 0.0, 1.0);
	const FVector Near = A + AB * Share;
	const double Wide = WideAt(n);
	if (Much[n] < 0.12f * Rest[n] || Near.SizeSquared() > FMath::Square(1.05 * Wide + 0.3 * FMath::Pow(FMath::Max(Volume, 0.0), 1.0 / 3.0)))
	{
		return false;
	}
	const FVector Side = Near.SizeSquared() > 0.01 ? Near : A;
	Adds(Along, Volume, Goes, FMath::Atan2(Side | Path.Places[n].Over, Side | Path.Places[n].Aside));
	return true;
}

void FSomaColumnSheet::Strikes(double Along, const FVector& Goes, double Swells, double Over)
{
	if (!IsLaid() || !bKept)
	{
		return;
	}
	const int32 Mid = FMath::RoundToInt32(Along / Path.Step);
	const int32 Far = FMath::Clamp(FMath::CeilToInt32(2.0 * Over / Path.Step), 0, Num() / 2);
	for (int32 k = -Far; k <= Far; ++k)
	{
		if (!Path.bRing && (Mid + k < 0 || Mid + k >= Num()))
		{
			continue;
		}
		const int32 n = Path.Wraps(Mid + k);
		const FSomaColumnPath::FPlace& Is = Path.Places[n];
		const double By = FMath::Exp(-FMath::Square(double(k) * Path.Step / FMath::Max(Over, 0.1)));
		OffGoes[0][n] += float((Goes | Is.Aside) * By);
		OffGoes[1][n] += float((Goes | Is.Over) * By);
		Much[n] = FMath::Max(0.f, Much[n] + Rest[n] * float(Swells * By));
	}
	bStill = false;
	Quiet = 0.0;
}

double FSomaColumnSheet::OffFrom(const FVector& P, double& OutAlong) const
{
	if (!IsLaid())
	{
		OutAlong = 0.0;
		return double(UE_BIG_NUMBER);
	}
	if (IsFalling())
	{
		// (by where each place of it is now, for it is on its line no longer)
		double Least = double(UE_BIG_NUMBER);
		OutAlong = 0.0;
		for (int32 n = 0; n < Num(); ++n)
		{
			if (const double Is = FVector::Dist(P, MiddleAt(n)) - WideAt(n); Holds[n] > 0.f && Is < Least)
			{
				Least = Is;
				OutAlong = double(n) * Path.Step;
			}
		}
		return Least;
	}
	FVector Away;
	Path.Nearest(P, OutAlong, Away);
	const int32 n = Path.Wraps(FMath::RoundToInt32(OutAlong / Path.Step));
	const FVector From = P - MiddleAt(n);
	double Reach = WideAt(n) * double(Caps[n]);
	if (!bStill && Shape.Num() > 0)
	{
		const double Angle = FMath::Atan2(From | Path.Places[n].Over, From | Path.Places[n].Aside);
		for (int32 i = 0; i < Shape.Num(); ++i)
		{
			const double m = double(2 + i / 2);
			Reach += double(Shape[i][n]) * ((i & 1) ? FMath::Sin(m * Angle) : FMath::Cos(m * Angle));
		}
	}
	const double Along = From | Path.Places[n].Along;
	const FVector Beside = From - Path.Places[n].Along * Along;
	// (beyond an open end it is as far off as the end is)
	const double Beyond = Path.bRing || (n > 0 && n < Num() - 1) ? 0.0 : FMath::Max(0.0, FMath::Abs(Along) - 0.5 * Path.Step);
	return FMath::Sqrt(FMath::Square(FMath::Max(Beside.Size() - Reach, 0.0)) + Beyond * Beyond) + FMath::Min(Beside.Size() - Reach, 0.0);
}

void FSomaColumnSheet::FindsEnds(TArray<FVector2f>& Out) const
{
	const int32 N = Num();
	Out.Init(FVector2f(1.e6f, 1.e6f), N);
	for (int32 Way = -1; Way <= 1; Way += 2)
	{
		FVector2f Since(1.e6f, 1.e6f);
		// (on a ring the first round only finds out how far it is to an end from where it began)
		for (int32 i = 0; i < (Path.bRing ? 2 * N : N); ++i)
		{
			const int32 n = Way > 0 ? i % N : N - 1 - i % N;
			if (Holds[n] <= 0.f)
			{
				const bool bLies = FallEnds[n] <= 0.f;
				Since = FVector2f(bLies ? 1.e6f : 0.f, bLies ? 0.f : 1.e6f);
				continue;
			}
			const int32 Before = Path.Wraps(n - Way);
			const float Is = float(FVector::Dist(MiddleAt(n), MiddleAt(Before)));
			// (an end in the air is as long as it is thick)
			Since.X += Holds[Before] > 0.f ? Is : float(WideAt(n));
			Since.Y += Is;
			Out[n] = FVector2f::Min(Out[n], Since);
		}
	}
}

FSomaColumnSheet::FFallen FSomaColumnSheet::FallenAt(const FSomaColumnMesh& Mesh, int32 k, int32 n, float F, TConstArrayView<FVector2f> Ends) const
{
	const auto Rounds = [](float To, float Wide) { return FMath::Sqrt(FMath::Max(0.f, 1.f - FMath::Square(1.f - FMath::Clamp(To / FMath::Max(Wide, 0.01f), 0.f, 1.f)))); };
	const auto Foot = [](float To, float Wide) { return 1.f + FallsFoot * FMath::Square(FMath::Clamp(1.f - To / FMath::Max(2.2f * Wide, 0.01f), 0.f, 1.f)); };
	const int32 i0 = Path.Wraps(n - 1), i1 = Path.Wraps(n), i2 = Path.Wraps(n + 1), i3 = Path.Wraps(n + 2);
	const bool bOne = Holds[i1] > 0.f, bTwo = Holds[i2] > 0.f;
	FFallen Is;
	Is.At = FMath::Lerp(MiddleAt(i1), MiddleAt(i2), double(F));
	if (bOne && bTwo)
	{
		float W[4];
		Cubic(F, W);
		// (between two drops it is a thread, the thinner the further it is drawn out)
		const float Drawn = float(FVector::Dist(MiddleAt(i1), MiddleAt(i2)) / Path.Step), Thins = 1.f + FallsThins * FMath::Max(Drawn - FallsThinsFrom, 0.f) * 4.f * F * (1.f - F);
		Is.Much = FMath::Max(W[0] * (Holds[i0] > 0.f ? Much[i0] : Much[i1]) + W[1] * Much[i1] + W[2] * Much[i2] + W[3] * (Holds[i3] > 0.f ? Much[i3] : Much[i2]), 0.f) / FMath::Square(Thins);
		const float Wide = FMath::Sqrt(Is.Much / float(UE_DOUBLE_PI));
		const FVector2f To = FMath::Lerp(Ends[i1], Ends[i2], F);
		Is.Cap = Rounds(To.X, Wide) * Foot(To.Y, Wide);
		return Is;
	}
	if (bOne != bTwo)
	{
		const int32 Has = bOne ? i1 : i2, Gone = bOne ? i2 : i1;
		const float Wide = float(WideAt(Has));
		float Away = bOne ? F : 1.f - F;
		Is.Much = Much[Has];
		if (FallEnds[Gone] <= 0.f)
		{
			// (down to the ground, and there it is as wide as what comes after)
			Is.Cap = Foot((1.f - Away) * Ends[Has].Y, Wide);
			return Is;
		}
		// (the end's last ring is always its tip, or a thread would be drawn from here to the next piece)
		const int32 Beside = bOne ? k + 1 : k - 1;
		const double There = Beside >= 0 && Beside < Mesh.GetRings() ? Mesh.AlongOf(Beside) / Path.Step - double(n) : -1.0;
		Away = There <= 0.0 || There >= 1.0 ? 1.f : FMath::Min(2.f * Away, 1.f);
		// (on in the way that the piece lies in: the place that is gone may be anywhere by now)
		const int32 Behind = Path.Wraps(bOne ? i1 - 1 : i2 + 1);
		const FVector From = MiddleAt(Has), Along = Path.Places[Has].Along * (bOne ? 1.0 : -1.0);
		const FVector Way = Behind != Has && Holds[Behind] > 0.f ? (From - MiddleAt(Behind)).GetSafeNormal(1.e-6, Along) : Along;
		Is.At = From + Way * double(Wide * Away);
		Is.Cap = Rounds(Wide * (1.f - Away), Wide);
		return Is;
	}
	// (nothing is here any more. Beside the place that the liquid runs down to it closes, on the ground)
	const bool bAfter = Holds[i0] > 0.f && FallEnds[i1] <= 0.f && i0 != i1, bBefore = Holds[i3] > 0.f && FallEnds[i2] <= 0.f && i3 != i2;
	if (bAfter || bBefore)
	{
		Is.Much = Much[bAfter ? i0 : i3];
		Is.Cap = FMath::Sqrt(1.f - FMath::Square(bAfter ? F : 1.f - F)) * (1.f + FallsFoot);
	}
	return Is;
}

void FSomaColumnSheet::Shows(FSomaColumnMesh& Mesh, const FSomaColumnRuffles& Ruffles, double Clock, double RunsAtRest, double Unrest) const
{
	const int32 Round = Mesh.GetRound(), Across = Round + 1;
	const TArray<float>& Cosines = Mesh.GetCosines();
	const TArray<float>& Sines = Mesh.GetSines();
	Mesh.Fell.SetNum(IsFalling() ? Mesh.GetRings() : 0);
	Mesh.There.SetNum(Mesh.Fell.Num());
	TArray<FVector2f> Ends;
	if (IsFalling())
	{
		FindsEnds(Ends);
	}
	for (int32 k = 0; k < Mesh.GetRings(); ++k)
	{
		const double Far = Mesh.AlongOf(k);
		const double At = Far / Path.Step;
		const int32 n = FMath::Min(FMath::FloorToInt32(At), Path.bRing ? Num() - 1 : FMath::Max(Num() - 2, 0));
		const float F = float(At - double(n));
		const int32 i0 = Path.Wraps(n - 1), i1 = Path.Wraps(n), i2 = Path.Wraps(n + 1), i3 = Path.Wraps(n + 2);
		float W[4];
		Cubic(F, W);
		const auto Read = [&](const TArray<float>& Of) { return W[0] * Of[i0] + W[1] * Of[i1] + W[2] * Of[i2] + W[3] * Of[i3]; };
		const float AtRest = FMath::Lerp(Rest[i1], Rest[i2], F);
		float Is = 0.f, Cap = float(Path.CapAt(Far));
		// (its drops are smoother than what they come from)
		float Lives = 1.f;
		if (Ends.Num() > 0)
		{
			const FFallen Now = FallenAt(Mesh, k, n, F, Ends);
			const FSomaColumnPath::FPlace Was = Path.Of(Far);
			Mesh.Fell[k] = FVector3f(Now.At - Was.At - Was.Aside * double(Read(Off[0])) - Was.Over * double(Read(Off[1])));
			Mesh.There[k] = Now.Much > 0.f;
			Is = Now.Much;
			Cap *= Now.Cap;
			Lives = float(1.0 - FallsSmooths * FMath::Lerp(FormedAt(i1, FallClock), FormedAt(i2, FallClock), double(F)));
		}
		else
		{
			Is = bStill ? (bKept ? AtRest : 0.f) : FMath::Max(Read(Much), 0.f);
		}
		const float Wide = Cap * FMath::Sqrt(FMath::Max(Is - DrawnFrom * AtRest, 0.f) / (float(UE_DOUBLE_PI) * (1.f - DrawnFrom)));
		float* RESTRICT Out = Mesh.Reach.GetData() + k * Across;
		if (Wide <= 0.f)
		{
			// (closed: a point on the line, so that the last corner that is drawn has somewhere to go)
			for (int32 j = 0; j <= Round; ++j)
			{
				Out[j] = 0.f;
			}
			Mesh.Off[k] = bStill ? FVector2f(0.f, 0.f) : FVector2f(Read(Off[0]), Read(Off[1]));
			Mesh.Wides[k] = 0.f;
			continue;
		}
		const FSomaColumnRuffles::FAt Has = Ruffles.Of(Far, Clock, FMath::Sqrt(double(AtRest) / UE_DOUBLE_PI), RunsAtRest, Unrest * double(Lives));
		const float Mean = Wide * (1.f + Has.Swells);
		Mesh.Wides[k] = Mean;
		Mesh.Off[k] = FVector2f(Has.Aside * Wide, Has.Over * Wide);
		const auto Adds2 = [&](int32 m, float C, float S)
		{
			for (int32 j = 0, a = 0; j < Round; ++j)
			{
				Out[j] += C * Cosines[a] + S * Sines[a];
				a += m;
				a = a >= Round ? a - Round : a;
			}
		};
		for (int32 j = 0; j < Round; ++j)
		{
			Out[j] = Mean;
		}
		Adds2(2 % Round, Has.FlatC * Wide, Has.FlatS * Wide);
		if (!bStill)
		{
			Mesh.Off[k].X += Read(Off[0]);
			Mesh.Off[k].Y += Read(Off[1]);
			for (int32 i = 0; i + 1 < Shape.Num(); i += 2)
			{
				Adds2((2 + i / 2) % Round, Lives * Cap * Read(Shape[i]), Lives * Cap * Read(Shape[i + 1]));
			}
		}
		const float Least = 0.25f * Wide, Most = 2.2f * Wide;
		for (int32 j = 0; j < Round; ++j)
		{
			Out[j] = FMath::Clamp(Out[j], Least, Most);
		}
		Out[Round] = Out[0];
	}
	Mesh.Builds();
}

// The drops

void FSomaColumnDrops::Makes(TConstArrayView<FSomaColumnSheet::FThrown> Thrown, double DropWide, double Times, double Clock, TFunctionRef<double()> Chance, TFunctionRef<void(const FVector&, const FVector&, double)> Says)
{
	const double Each = FMath::Cube(DropWide);
	const bool bTorn = Falls > 0.0;
	const FSomaSplashTears Tears(DropWide, FMath::Max(Falls, 50.0));
	// (so much of what a strand could leave from is one, and so often a place is looked for that is in one)
	static constexpr double Share = 0.3;
	static constexpr int32 Tries = 6;
	for (const FSomaColumnSheet::FThrown& One : Thrown)
	{
		Left += One.Much * Times / Each;
		const int32 Many = FMath::Min(FMath::FloorToInt32(Left), 4000);
		Left -= double(Many);
		if (Many <= 0)
		{
			continue;
		}
		if (!One.Ground.IsZero())
		{
			// It runs off over what it has come down on to all sides, as a thin sheet that rises a little and is torn from the start: into fingers, which stay for a moment
			const FVector Aside = ((FMath::Abs(One.Ground.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector) ^ One.Ground).GetSafeNormal();
			const FVector Over = One.Ground ^ Aside, Beside = One.Goes - One.Ground * (One.Goes | One.Ground);
			const double Round = 2.4 * Tears.Wide;
			for (int32 k = 0; k < Many; ++k)
			{
				double C = 1.0, S = 0.0, When = 1.0;
				FVector On;
				for (int32 Try = 0; Try < Tries; ++Try)
				{
					const double Angle = UE_DOUBLE_TWO_PI * Chance();
					C = FMath::Cos(Angle);
					S = FMath::Sin(Angle);
					When = Chance();
					On = FVector(Round * C + 400.0, Round * S + 400.0, 0.0);
					if (Tears.IsIn(On, Clock + When * Seconds, Share))
					{
						break;
					}
				}
				const double Then = Clock + When * Seconds, Strong = 0.4 + 0.9 * FSomaSplashTears::Hills(53u, 0.5 * On.X / Tears.Wide, 0.5 * On.Y / Tears.Wide, 0.25 * Then / Tears.Lasts) * (0.6 + 0.8 * Chance());
				const FVector Out = Aside * C + Over * S;
				Says(One.At + Out * (One.Wide * (0.4 + 0.8 * Chance())) + One.Ground * (DropWide * (0.5 + 0.6 * Chance())), Beside * 0.6 + Out * (One.Stirred * Strong) + One.Ground * (One.Stirred * Strong * (0.12 + 0.35 * Chance())) + Tears.Stirs(On, Then, One.Stirred), When);
			}
			continue;
		}
		if (One.Rod == INDEX_NONE)
		{
			// Out of the column as it is: each keeps its place in the cross-section, and goes outward the faster the further out it was
			const FVector Aside = ((FMath::Abs(One.Along.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector) ^ One.Along).GetSafeNormal();
			const FVector Over = One.Along ^ Aside;
			for (int32 k = 0; k < Many && bTorn; ++k)
			{
				FVector Off, On;
				for (int32 Try = 0; Try < Tries; ++Try)
				{
					const double Angle = UE_DOUBLE_TWO_PI * Chance();
					Off = (Aside * FMath::Cos(Angle) + Over * FMath::Sin(Angle)) * FMath::Sqrt(Chance());
					On = FVector((One.At + Off * One.Wide) | Aside, (One.At + Off * One.Wide) | Over, 0.0);
					if (Tears.IsIn(On, Clock + Seconds, Share))
					{
						break;
					}
				}
				Says(One.At + Off * One.Wide + One.Along * ((Chance() - 0.5) * 2.5), One.Goes + Off * (0.85 * One.Stirred) + Tears.Stirs(On, Clock + Seconds, One.Goes.Size() + One.Stirred), 1.0);
			}
			for (int32 k = 0; k < Many && !bTorn; ++k)
			{
				const double Angle = UE_DOUBLE_TWO_PI * Chance(), Out = FMath::Sqrt(Chance());
				const FVector Way = Aside * FMath::Cos(Angle) + Over * FMath::Sin(Angle);
				const FVector Any(Chance() - 0.5, Chance() - 0.5, Chance() - 0.5);
				Says(One.At + Way * (Out * One.Wide) + One.Along * ((Chance() - 0.5) * 2.5), One.Goes + Way * (One.Stirred * Out * (0.4 + 0.9 * Chance())) + Any * (0.7 * One.Stirred), 1.0);
			}
			continue;
		}
		// The liquid meets the capsule on its front, as the liquid sees it come, and runs off round it on all sides: seen from the capsule about as fast as it came
		const FVector Seen = One.RodGoes - One.Goes;
		FVector Front = Seen - One.RodAlong * (Seen | One.RodAlong);
		if (Front.SizeSquared() < 1.0)
		{
			Front = One.At - One.RodAt;
			Front = Front - One.RodAlong * (Front | One.RodAlong);
		}
		Front = Front.GetSafeNormal(1.e-6, One.Along);
		const FVector Side = One.RodAlong ^ Front;
		const double Pace = FMath::Max(One.Stirred, 30.0);
		if (bTorn)
		{
			// It leaves the capsule all round that front, as a sheet with holes in it: smoothly in place and time, so that what leaves side by side stays together
			const double Begins = (One.RodAt | One.RodAlong) + 97.0 * double(One.Rod);
			for (int32 k = 0; k < Many; ++k)
			{
				double C = 1.0, S = 0.0, Far = 0.0, Leaves = 0.0, When = 1.0;
				FVector On;
				for (int32 Try = 0; Try < Tries; ++Try)
				{
					const double Angle = UE_DOUBLE_TWO_PI * Chance();
					C = FMath::Cos(Angle);
					S = FMath::Sin(Angle);
					Far = One.Wide * C * (0.5 + 0.7 * Chance());
					Leaves = FMath::Lerp(0.2, 1.35, Chance()) * S;
					When = Chance();
					On = FVector(Begins + Far, One.RodRadius * Leaves, 0.0);
					if (Tears.IsIn(On, Clock + When * Seconds, Share))
					{
						break;
					}
				}
				const double Then = Clock + When * Seconds, Strong = 0.35 + 0.65 * FSomaSplashTears::Hills(51u, 0.4 * On.X / Tears.Wide, 0.4 * On.Y / Tears.Wide, 0.25 * Then / Tears.Lasts);
				const FVector Out = Front * FMath::Cos(Leaves) + Side * FMath::Sin(Leaves), Round = Side * FMath::Cos(Leaves) - Front * FMath::Sin(Leaves);
				const double Fast = 0.85 * Pace * Strong;
				Says(One.RodAt + One.RodAlong * Far + Out * (One.RodRadius + DropWide * (0.6 + 0.8 * Chance())), One.RodGoes * 0.9 + One.RodAlong * (Fast * C) + Round * (Fast * S) + Out * (0.25 * Fast) + Tears.Stirs(On, Then, Pace), When);
			}
			continue;
		}
		// A torn sheet: more of it, and faster, where it has a finger. The fingers stay for a tenth of a second or so
		const uint32 Seed = uint32(One.Rod) * 7919u + uint32(FMath::FloorToInt32(Clock * 9.0)) * 104729u;
		static constexpr int32 Fingers = 11;
		const double Turn = UE_DOUBLE_TWO_PI * Hashed(Seed);
		for (int32 k = 0; k < Many; ++k)
		{
			const int32 Finger = FMath::Min(int32(Chance() * double(Fingers)), Fingers - 1);
			const double Strong = 0.25 + 0.75 * Hashed(Seed + 17u + uint32(Finger) * 31u);
			const double Angle = Turn + UE_DOUBLE_TWO_PI * (double(Finger) + 0.5 + 0.55 * (Chance() - 0.5) * (1.6 - Strong)) / double(Fingers);
			const double C = FMath::Cos(Angle), S = FMath::Sin(Angle);
			// How far round the capsule it leaves it
			const double Leaves = FMath::Lerp(0.2, 1.35, Chance()) * S;
			const FVector Out = Front * FMath::Cos(Leaves) + Side * FMath::Sin(Leaves);
			const FVector Round = Side * FMath::Cos(Leaves) - Front * FMath::Sin(Leaves);
			const double Fast = Pace * Strong * (0.55 + 0.45 * Chance());
			const FVector From = One.RodAt + One.RodAlong * (One.Wide * C * (0.5 + 0.7 * Chance())) + Out * (One.RodRadius + DropWide * (0.6 + 0.8 * Chance()));
			const FVector Any(Chance() - 0.5, Chance() - 0.5, Chance() - 0.5);
			Says(From, One.RodGoes * 0.9 + One.RodAlong * (Fast * C) + Round * (Fast * S) + Out * (Fast * 0.35 * Chance()) + Any * (0.22 * Pace), Chance());
		}
	}
}
