#pragma once

#include "CoreMinimal.h"

/**
 * How liquid that flies is torn. What leaves a surface side by side goes nearly alike, but never quite: each part of it is stirred a little its own way. So as it flies some of it runs together into strands and knots, some of
 * it parts, a sheet of it opens in holes, and it ends as pieces of all sizes. Everything that is thrown goes by this one law, whatever threw it, for it hangs on nothing but the place on the surface and the time: smoothly, so
 * that what leaves next to each other holds together for a while.
 *
 * And where there is less than would fill it, what there is lies along such strands from the start, with nothing in between: not all over, as a fine spray of single drops, nor in one lump.
 */
struct FSomaSplashTears
{
	/** So wide are the larger of its pieces (cm), so long does one of them take to leave (s), and so fast is it stirred (cm/s). There are some within them that are less than half as large. */
	double Wide = 5.0;
	double Lasts = 0.03;
	double Pace = 50.0;

	/** For drops so wide (cm), in a liquid that is drawn back so hard (cm/s2). */
	FSomaSplashTears(double Size, double Falls) : Wide(4.0 * Size), Lasts(0.4 * FMath::Sqrt(Wide / Falls)), Pace(0.8 * FMath::Sqrt(Wide * Falls)) {}

	/** How what leaves at a place at a time goes beside the rest of it (cm/s), if that goes so fast. */
	FVector Stirs(const FVector& At, double When, double Goes) const
	{
		const auto One = [&](uint32 Seed)
		{
			const double X = At.X / Wide, Y = At.Y / Wide, Z = When / Lasts;
			return 2.0 * FMath::Lerp(Hills(Seed, X, Y, Z), Hills(Seed + 7u, Less * X, Less * Y, Less * Z), Fine) - 1.0;
		};
		return FVector(One(11u), One(12u), One(13u)) * FMath::Min(Pace, 0.4 * Goes);
	}

	/** Whether what leaves there is in a strand, if only so large a share of it is to leave (0 to 1). There is always some air in it. */
	bool IsIn(const FVector& At, double When, double Share) const { return Holds(At.X / Wide, At.Y / Wide, When / Lasts) >= Over(FMath::Min(Share, Fullest)); }
	static constexpr double Fullest = 0.65;

	/** Smooth, from 0 to 1, with about a hill in every two units each way: always the same at the same place. */
	static double Hills(uint32 Seed, double X, double Y, double Z)
	{
		const int32 Ax = FMath::FloorToInt32(X), Ay = FMath::FloorToInt32(Y), Az = FMath::FloorToInt32(Z);
		const auto Eases = [](double A) { return A * A * (3.0 - 2.0 * A); };
		const double U = Eases(X - Ax), V = Eases(Y - Ay), W = Eases(Z - Az);
		double Is = 0.0;
		for (int32 n = 0; n < 8; ++n)
		{
			const uint32 Number = uint32(Ax + (n & 1)) * 73856093u ^ uint32(Ay + (n >> 1 & 1)) * 19349663u ^ uint32(Az + (n >> 2)) * 83492791u;
			Is += ((n & 1) ? U : 1.0 - U) * ((n >> 1 & 1) ? V : 1.0 - V) * ((n >> 2) ? W : 1.0 - W) * Which(Seed, Number);
		}
		return Is;
	}

	/** How firmly it holds together at a place: 1 in the middle of a strand, which is where two crumpled sheets cross, and 0 in the middle of a hole. */
	static double Holds(double X, double Y, double Z)
	{
		const auto Sheet = [](double Of) { return 1.0 - FMath::Abs(2.0 * Of - 1.0); };
		const auto Strand = [&](uint32 Seed, double By) { return FMath::Min(Sheet(Hills(Seed, By * X, By * Y, By * Z)), Sheet(Hills(Seed + 31u, By * X, By * Y, By * Z))); };
		return FMath::Lerp(Strand(21u, 1.0), Strand(22u, Less), Fine);
	}

	/** So firmly it holds in this share of it (0 to 1), and less in the rest: counted at four million places. */
	static double Over(double Share)
	{
		static constexpr int32 Steps = 20;
		static constexpr double Of[Steps + 1] = { 0.95, 0.830, 0.789, 0.757, 0.730, 0.706, 0.682, 0.660, 0.638, 0.617, 0.595, 0.572, 0.550, 0.526, 0.500, 0.473, 0.443, 0.408, 0.366, 0.308, 0.0 };
		const double At = FMath::Clamp(Share, 0.0, 1.0) * double(Steps);
		const int32 n = FMath::Min(int32(At), Steps - 1);
		return FMath::Lerp(Of[n], Of[n + 1], At - double(n));
	}

private:
	/** (from 0 to 1) */
	static double Which(uint32 Seed, uint32 Number)
	{
		uint32 Is = Seed ^ (Number * 0x9E3779B9u);
		Is = (Is ^ (Is >> 16)) * 0x85EBCA6Bu;
		Is = (Is ^ (Is >> 13)) * 0xC2B2AE35u;
		return double(Is ^ (Is >> 16)) / 4294967296.0;
	}
	/** So many times smaller are the smaller ones, and so much of it is theirs. */
	static constexpr double Less = 2.3;
	static constexpr double Fine = 0.25;
};

/**
 * What something round strikes out of the surface of a liquid, where it goes in, where it sweeps along in it and where it breaks out of it. Reckoned for a rod with round ends, which is what a part of a body is
 * taken for (USomaSplashComponent throws it, as loose liquid).
 *
 * Whatever goes into a liquid pushes some of it aside, and close under the surface the way out for that is up, right beside the thing. How much it is a second follows from the shape
 * and how it goes: what its sides push, down to as deep under the waterline as it is thick; deeper down it only makes the whole surface swell, which the pool's own waves are for. How fast it rises
 * is taken from a flat plate that strikes water (potential flow, as the books have it): fastest right beside its edge, and hardly at all a little way off,
 *
 *     pace / E * (1 / sqrt(x^2 - 1) - asin(1 / x)),        x: how far from its middle, where the edge is 1,
 *
 * with E = pi / 2 for a round plate and nearly 1 for a long narrow one. At the edge itself that is without end. Here nothing leaves faster than the sides push, so that nothing goes higher than what fell in
 * has fallen from. It leaves up along the sides, as they are at the waterline.
 *
 * Whatever comes up from below takes liquid along in three ways, and here is the reckoning for two of them (the third, what follows behind it, is FSomaSplashTail):
 *   What lies over it is lifted. By the flow round a ball or a rod far from any surface, one that comes from the deep still has 0.34 or 0.69 of its radius of liquid over its top as that gets to where the surface was
 *   (measured over cylinders pulled out of water at 0.1 to 1.3 m/s: 0.3 to 0.6 of the radius, and a little more the faster, https://arxiv.org/abs/2406.16445), and less round its sides, as they face less that way. That
 *   layer leaves the thing where it breaks out: its underside as the liquid at the thing's face goes in the same flow, over the top as fast as the thing and further down its sides more and more outward; its upper side,
 *   which has nothing over it, straight up, less fast there as well. So it opens into a crown.
 *   What is beside its skin is drawn along by friction. That flies on with it, lagging a little, and rains off. As much as a plate that has gone as far has given its own pace to: 0.664 sqrt(nu x / U) thick or, where
 *   that is ragged, 0.036 x (nu / (U x))^0.2. A millimetre or two of water, centimetres of honey.
 *
 * (None of it is tried against the loose liquid itself, FSomaFluidSolver: how much that throws where something quick strikes it hangs on how far the thing goes in a frame.)
 */
struct FSomaSplashSheet
{
	/** A stretch of the waterline round the thing. */
	struct FPlace
	{
		/** Its middle; the way out from the thing there, level; and the way up along its side. */
		FVector At = FVector::ZeroVector;
		FVector Out = FVector::ForwardVector;
		FVector Up = FVector::UpVector;
		/** How long it is (cm). */
		double Wide = 0.0;
		/** How much is pushed aside there (cm3 a second), how fast the side that does it goes (cm/s), and how fast the thing goes that way over the level (cm/s). */
		double Flow = 0.0;
		double Pace = 0.0;
		double Along = 0.0;
		/** So far out from it there is nothing else (cm): what is thrown there has no more room than that. */
		double Room = 1.e6;
		/**
		 * Where the thing comes out of the liquid: how much of its skin does there (cm2 a second), and how that goes (cm/s). What it has lifted leaves it there, in a layer how thick (cm), which way out from its side that
		 * lies, and how the layer's underside and its upper side go (cm/s).
		 */
		double Bares = 0.0;
		FVector Rides = FVector::ZeroVector;
		double Layer = 0.0;
		FVector Lies = FVector::UpVector;
		FVector Goes = FVector::ZeroVector;
		FVector GoesOver = FVector::ZeroVector;
	};
	static constexpr int32 Places = 16;
	FPlace Edge[Places];

	/** The hole that it makes in the surface: its middle, and how wide it is (cm2). */
	FVector Middle = FVector::ZeroVector;
	double Hole = 0.0;
	/** (E, above) */
	double Narrow = UE_DOUBLE_HALF_PI;
	/** How much is pushed aside all round (cm3 a second), and how much of its skin comes out (cm2 a second). */
	double Flow = 0.0;
	double Bares = 0.0;
	/** How far it has come through the liquid on its way up (cm). */
	double Came = 0.0;

	/** Of what is pushed aside at a place, the fastest Share (0 to 1) leaves with at least this much of its pace (0 to 1). */
	double PaceOf(double Share) const
	{
		const double S = FMath::Clamp(Share, 1.e-4, 1.0);
		// (the plate's own, by how much rises within x and not by x: to within some 4 %)
		const double Rises = 4.0 / UE_DOUBLE_PI * FMath::Cube(1.0 - S) * (1.0 + S * (1.3 + 1.1 * S)) / (S * Narrow);
		return Rises / FMath::Sqrt(1.0 + Rises * Rises);
	}

	/** Which share of it leaves faster than so much of its pace. */
	double ShareOver(double Pace) const
	{
		if (Pace >= 1.0)
		{
			return 0.0;
		}
		double Less = 0.0, More = 1.0;
		for (int32 n = 0; n < 12; ++n)
		{
			const double Half = 0.5 * (Less + More);
			(PaceOf(Half) > Pace ? Less : More) = Half;
		}
		return Less;
	}

	/** Of a thick liquid less is thrown, and slower: what is left of how much, by how large its pace times how wide the thing is beside how thick it is (cm2/s). The root of that is left of how fast. */
	static double Leaves(double Pace, double Across, double Viscosity)
	{
		const double Has = FMath::Max(Pace * Across, 0.0);
		return Has / (Has + 100.0 * FMath::Max(Viscosity, 1.e-3));
	}

	/**
	 * Of a rod from A to B, whose ends go so (cm/s), in a surface that stands at this height, for so long (s). Risen: how far it has come up through the liquid (cm: how deep its lowest has been). False: it isn't cut by the
	 * surface, or nothing goes up beside it.
	 */
	bool Of(const FVector& A, const FVector& B, double Radius, const FVector& GoesA, const FVector& GoesB, double Level, double Seconds, double Risen = 0.0)
	{
		Flow = Bares = Hole = 0.0;
		Came = Risen;
		constexpr int32 Layers = 4;
		const FVector Axis = B - A;
		const double Long = Axis.Size();
		const FVector Way = Long > 1.e-6 ? Axis / Long : FVector::UpVector;
		// The stretch of the axis that is near enough to a height for the rod to be cut there, and the middle of that.
		const auto MiddleAt = [&](double Height, FVector& Out)
		{
			double From = 0.0, To = 1.0;
			if (FMath::Abs(Axis.Z) > 1.e-6)
			{
				const double One = (Height - Radius - A.Z) / Axis.Z, Other = (Height + Radius - A.Z) / Axis.Z;
				From = FMath::Clamp(FMath::Min(One, Other), 0.0, 1.0);
				To = FMath::Clamp(FMath::Max(One, Other), 0.0, 1.0);
			}
			Out = A + Axis * (0.5 * (From + To));
			const bool bCut = FMath::Abs(Out.Z - Height) < Radius;
			Out.Z = Height;
			return bCut;
		};
		if (!MiddleAt(Level, Middle))
		{
			return false;
		}
		// From a place in it out to its side, a level way.
		const auto OnAxis = [&](const FVector& P) { return FMath::Clamp(FVector::DotProduct(P - A, Way), 0.0, Long); };
		const auto FarTo = [&](const FVector& From, const FVector& Out)
		{
			const FVector In = From - A;
			const double AlongIn = FVector::DotProduct(In, Way), AlongOut = FVector::DotProduct(Out, Way);
			const FVector Off = In - Way * AlongIn, Goes = Out - Way * AlongOut;
			const double Aa = Goes.SizeSquared(), Bb = FVector::DotProduct(Off, Goes), Cc = Off.SizeSquared() - Radius * Radius;
			double At = AlongOut >= 0.0 ? Long + 1.0 : -1.0;
			if (Aa > 1.e-9)
			{
				const double Far = (FMath::Sqrt(FMath::Max(Bb * Bb - Aa * Cc, 0.0)) - Bb) / Aa;
				At = AlongIn + AlongOut * Far;
				if (At >= 0.0 && At <= Long)
				{
					return Far;
				}
			}
			const FVector FromEnd = From - (At < 0.0 ? A : A + Way * Long);
			const double Bs = FVector::DotProduct(FromEnd, Out), Cs = FromEnd.SizeSquared() - Radius * Radius;
			return FMath::Sqrt(FMath::Max(Bs * Bs - Cs, 0.0)) - Bs;
		};
		// The ways out: closer together toward the ends of a long hole, so that the stretches between them are alike.
		const FVector Lies = FVector(Way.X, Way.Y, 0.0).GetSafeNormal(1.e-6, FVector::ForwardVector), Across(-Lies.Y, Lies.X, 0.0);
		const double HalfLong = FMath::Max(0.5 * (FarTo(Middle, Lies) + FarTo(Middle, -Lies)), 1.e-3), HalfWide = FMath::Max(FarTo(Middle, Across), 1.e-3);
		FVector Outs[Places], Now[Places], Below[Places], Faces[Places];
		double Sweeps[Places] = {}, Pushes[Places] = {}, By[Places] = {};
		double Longest = 0.0, Round = 0.0;
		for (int32 k = 0; k < Places; ++k)
		{
			const double Turn = 2.0 * UE_DOUBLE_PI * (double(k) + 0.5) / double(Places);
			Outs[k] = (Lies * (HalfLong * FMath::Cos(Turn)) + Across * (HalfWide * FMath::Sin(Turn))).GetSafeNormal();
			const double Far = FarTo(Middle, Outs[k]);
			Now[k] = Middle + Outs[k] * Far;
			Longest = FMath::Max(Longest, Far);
			FPlace& Each = Edge[k];
			Each = FPlace();
			Each.At = Now[k];
			Faces[k] = (Now[k] - (A + Way * OnAxis(Now[k]))) / Radius;
			Each.Out = FVector(Faces[k].X, Faces[k].Y, 0.0).GetSafeNormal(1.e-3, Outs[k]);
			// (Straight under it there is no way up along it: out then.)
			Each.Up = (FVector::UpVector - Faces[k] * Faces[k].Z).GetSafeNormal(1.e-3, Each.Out);
			// (and once its widest is under, the liquid closes over it)
			Sweeps[k] = FMath::Clamp(1.0 - 2.0 * Faces[k].Z, 0.0, 1.0);
		}
		const auto WideAt = [](const FVector (&Of)[Places], int32 k) { return 0.5 * (FVector::Dist(Of[(k + Places - 1) % Places], Of[k]) + FVector::Dist(Of[k], Of[(k + 1) % Places])); };
		for (int32 k = 0; k < Places; ++k)
		{
			const FVector& Next = Now[(k + 1) % Places];
			Hole += 0.5 * ((Now[k].X - Middle.X) * (Next.Y - Middle.Y) - (Now[k].Y - Middle.Y) * (Next.X - Middle.X));
			Edge[k].Wide = WideAt(Now, k);
			Round += Edge[k].Wide;
			Bares += Comes(Edge[k], Faces[k], FMath::Lerp(GoesA, GoesB, Long > 1.e-6 ? OnAxis(Now[k]) / Long : 0.0), Way, Long, Radius, Seconds, Risen - FMath::Abs(Axis.Z) - 2.0 * Radius);
		}
		Narrow = FMath::Clamp(Round / (4.0 * FMath::Max(Longest, 1.e-3)), 1.0, UE_DOUBLE_HALF_PI);
		// What its sides push, a layer after the other from the waterline down.
		for (int32 j = 1; j <= Layers; ++j)
		{
			FVector There;
			const double Height = Level - Radius * double(j) / double(Layers);
			const bool bCut = MiddleAt(Height, There);
			for (int32 k = 0; k < Places; ++k)
			{
				// (under its bottom: to that)
				Below[k] = bCut ? There + Outs[k] * FarTo(There, Outs[k]) : A + Way * OnAxis(Now[k]) - FVector(0.0, 0.0, Radius);
			}
			for (int32 k = 0; k < Places; ++k)
			{
				const FVector Goes = FMath::Lerp(GoesA, GoesB, Long > 1.e-6 ? OnAxis(Now[k]) / Long : 0.0);
				const double Deep = FMath::Max(Now[k].Z - Below[k].Z, 0.0), Widens = FVector::DotProduct(Now[k] - Below[k], Edge[k].Out), Wide = 0.5 * (WideAt(Now, k) + WideAt(Below, k));
				Pushes[k] += Wide * (FVector::DotProduct(Goes, Edge[k].Out) * Deep - Goes.Z * Widens);
				By[k] += Wide * FMath::Sqrt(Deep * Deep + Widens * Widens);
			}
			if (!bCut)
			{
				break;
			}
			for (int32 k = 0; k < Places; ++k)
			{
				Now[k] = Below[k];
			}
		}
		for (int32 k = 0; k < Places; ++k)
		{
			FPlace& Each = Edge[k];
			if (Pushes[k] <= 0.0 || By[k] <= 1.e-6 || Sweeps[k] <= 0.0)
			{
				continue;
			}
			Each.Flow = Pushes[k] * Sweeps[k];
			Each.Pace = Pushes[k] / By[k];
			Each.Along = FMath::Max(FVector::DotProduct(FMath::Lerp(GoesA, GoesB, Long > 1.e-6 ? OnAxis(Each.At) / Long : 0.0), Each.Out), 0.0);
			Flow += Each.Flow;
		}
		if (Flow <= 0.0)
		{
			return Bares > 0.0;
		}
		// How deep what leaves lies beside the edge up to the fastest so much of it, over how deep it would if all of it left as fast as the sides push.
		for (int32 n = 0; n < Steps; ++n)
		{
			LiesTo[n + 1] = LiesTo[n] + 1.0 / (double(Steps) * FMath::Max(PaceOf((double(n) + 0.5) / double(Steps)), 1.e-3));
		}
		return true;
	}

	/** How it is to be told as drops. */
	struct FTold
	{
		/** For how long (s), of how thick a liquid (cm2/s), and how wide a drop is (cm: it stands for that much liquid cubed). */
		double Seconds = 0.0;
		double Viscosity = 0.0;
		double Size = 1.0;
		/** Only what goes higher than this (cm), as it falls back so hard (cm/s2). */
		double Least = 8.0;
		double Falls = 981.0;
		/** So many times as much. */
		double Strikes = 1.0;
		/** How wide the thing is across (cm), and into how many strips each place's stretch of the edge is parted (StripsOf). */
		double Across = 1.0;
		int32 Strips = 1;
		/** Only this share of it is thrown (0 to 1), where there is more than there may be drops. */
		double Keeps = 1.0;
	};
	/** So many drops lie one beside the other at the most, from the edge out. What is pushed up further out than that only heaves the surface, and that is the pool's own waves'. */
	static constexpr int32 Deepest = 4;
	/**
	 * How much of the next drop there is already, for each strip of the edge and how far out, of what is pushed aside, what is lifted and what is drawn along: kept from one time to the next, for as long as the
	 * same thing goes in or out. So they leave one behind the other, as liquid does, and not by chance.
	 */
	static int32 NumOwed(int32 Strips) { return Kinds * Places * Strips * Deepest; }
	static constexpr int32 Kinds = 3;

	/** Into how many strips, each about as wide as a drop, a place's stretch of the edge parts, for a rod so long and wide. */
	static int32 StripsOf(double Long, double Radius, double Size)
	{
		return FMath::Clamp(FMath::CeilToInt32((2.0 * Long + 2.0 * UE_DOUBLE_PI * Radius) / (double(Places) * 1.1 * FMath::Max(Size, 0.05))), 1, 16);
	}

	/** How much of it there is to throw in that time (cm3). */
	double Throws(const FTold& Told) const
	{
		double All = 0.0;
		for (const FPlace& Each : Edge)
		{
			const FThrown Its = Thrown(Each, Told);
			All += Its.Flow * Its.Share;
			FVector Goes;
			const double Skin = Drawn(Each, Told);
			for (int32 d = 0, Rows = RowsOf(Each, Each.Layer, Told); d < Rows; ++d)
			{
				All += Shed(Each, Told, d, Rows, Goes);
			}
			for (int32 d = 0, Rows = RowsOf(Each, Skin, Told); d < Rows; ++d)
			{
				All += Trail(Each, Told, Skin, Rows, Goes);
			}
		}
		return All * Told.Seconds;
	}

	/**
	 * The same as drops. Owed: NumOwed of them, from the time before. Chance(): a number from 0 to 1. Says(where it leaves, how it goes: cm/s, how long before the end of that time: s, which share of those that are said there is to
	 * be thrown: 0 to 1) is asked for each that there would be if every layer were full.
	 */
	template <typename FChance, typename FSays>
	void Throw(const FTold& Told, TArrayView<float> Owed, FChance&& Chance, FSays&& Says) const
	{
		// A row of strips, beside each other along the edge there, with so many drops to each in this time. In each of them one leaves close behind the other.
		const auto Leave = [&](int32 k, int32 Row, double Many, const FVector& From, const FVector& Goes)
		{
			const FPlace& Each = Edge[k];
			const FVector Side(-Each.Out.Y, Each.Out.X, 0.0);
			const double Long = Goes.Size() * Told.Seconds / Told.Size;
			for (int32 t = 0; t < Told.Strips && Many > 0.0 && Long > 1.e-9; ++t)
			{
				const int32 This = (k * Told.Strips + t) * Kinds * Deepest + Row;
				if (!Owed.IsValidIndex(This))
				{
					continue;
				}
				double Owes = double(Owed[This]) + Long;
				for (; Owes >= 1.0; Owes -= 1.0)
				{
					const FVector At = From + Side * (Each.Wide * ((double(t) + 0.35 + 0.3 * Chance()) / double(Told.Strips) - 0.5));
					Says(At + FVector(0.0, 0.0, 0.5 * Told.Size), Goes * (0.98 + 0.04 * Chance()), Told.Seconds * (Owes - 1.0) / Long, Told.Keeps * Many / Long);
				}
				Owed[This] = float(Owes);
			}
		};
		const double One = FMath::Cube(Told.Size) * double(Told.Strips);
		for (int32 k = 0; k < Places; ++k)
		{
			const FPlace& Each = Edge[k];
			const FThrown Its = Thrown(Each, Told);
			double Before = 0.0;
			for (int32 d = 0; d < Deepest && Before < Its.Share; ++d)
			{
				const double Until = FMath::Min(ShareWithin(Told.Size * double(d + 1) / Its.Deep), Its.Share);
				Leave(k, d, Its.Flow * (Until - Before) * Told.Seconds / One, Each.At + Each.Out * (Told.Size * (double(d) + 0.5)), (Each.Up * (Its.Pace * PaceOf(0.5 * (Before + Until))) + Each.Out * Each.Along) * 0.86);
				Before = Until;
			}
			// (What is lifted has the thing right under it: it goes no slower than that, and some of it ahead. What is drawn along lags behind it.)
			FVector Goes;
			const double Skin = Drawn(Each, Told);
			for (int32 d = 0, Rows = RowsOf(Each, Each.Layer, Told); d < Rows; ++d)
			{
				const double Many = Shed(Each, Told, d, Rows, Goes) * Told.Seconds / One;
				Leave(k, Deepest + d, Many, Each.At + Each.Lies * (Told.Size * (double(d) + 0.5)), Goes * 1.07);
			}
			for (int32 d = 0, Rows = RowsOf(Each, Skin, Told); d < Rows; ++d)
			{
				const double Many = Trail(Each, Told, Skin, Rows, Goes) * Told.Seconds / One;
				Leave(k, 2 * Deepest + d, Many, Each.At + Each.Lies * (Told.Size * (double(d) + 0.5)), Goes * 0.85);
			}
		}
	}

private:
	/**
	 * What the thing lifts and leaves at a place of its waterline, where its face looks that way (Faces) and it goes so (cm/s): into the place, and how much of its skin comes out there (cm2 a second). Way, Long: its axis; Under: how deep its top has been. The flow
	 * is that round a ball for a short one and round a rod for a long one, as far as it goes broadside, and as far as it goes along its axis that round a ball at its ends, and none along its sides.
	 */
	static double Comes(FPlace& Each, const FVector& Faces, const FVector& Goes, const FVector& Way, double Long, double Radius, double Seconds, double Under)
	{
		if (Goes.Z <= 0.0 || Seconds <= 0.0)
		{
			return 0.0;
		}
		// So long a stretch of its side comes out, from the waterline up.
		const double Rises = 0.5 * Goes.Z * Seconds / Radius;
		Each.Bares = Each.Wide * Radius * (FMath::Acos(FMath::Clamp(Faces.Z - Rises, -1.0, 1.0)) - FMath::Acos(FMath::Clamp(Faces.Z + Rises, -1.0, 1.0))) / Seconds;
		Each.Rides = Goes;
		Each.Lies = Faces;
		if (Under <= 0.0 || Faces.Z <= 0.0)
		{
			return Each.Bares;
		}
		const double Rod = Long / (Long + 2.0 * Radius), Deep = Under / Radius;
		const FVector Along = Way * FVector::DotProduct(Goes, Way), Across = Goes - Along;
		const double AlongIn = FVector::DotProduct(Along, Faces), AcrossIn = FVector::DotProduct(Across, Faces);
		// Out with the face, and past it the other way than the thing goes.
		Each.Goes = Faces * (AlongIn + AcrossIn) - (Across - Faces * AcrossIn) * (0.5 + 0.5 * Rod) - (Along - Faces * AlongIn) * (0.5 * FMath::Lerp(1.0, FMath::Abs(FVector::DotProduct(Faces, Way)), Rod));
		// (2 z (1 - s^2) / (1 + s^2)^2 for a rod and something close to that for a ball, s of its radius from its middle: near enough to its face's slope squared, and no faster than itself)
		Each.GoesOver = FVector(0.0, 0.0, Goes.Z * Faces.Z * Faces.Z);
		Each.Layer = Radius * FMath::Abs(AlongIn * 0.34 + AcrossIn * (0.34 + 0.35 * Rod)) / Goes.Size() * Deep / (Deep + 0.3 + 0.5 * Rod);
		return Each.Bares;
	}

	/** A layer that leaves it there is thrown in so many rows, one over the other. */
	static int32 RowsOf(const FPlace& Each, double Thick, const FTold& Told)
	{
		return Each.Bares > 0.0 && Thick > 0.0 && Each.Room >= Told.Size ? FMath::Clamp(FMath::RoundToInt32(Thick / Told.Size), 1, Deepest) : 0;
	}

	/** How thick what its skin draws along is there (cm). */
	double Drawn(const FPlace& Each, const FTold& Told) const
	{
		const double Pace = Each.Rides.Size(), Whirls = Pace * Came / FMath::Max(Told.Viscosity, 1.e-3);
		return Whirls > 1.0 ? FMath::Min(Came * FMath::Max(0.664 / FMath::Sqrt(Whirls), 0.036 / FMath::Pow(Whirls, 0.2)), 0.25 * Told.Across) : 0.0;
	}

	/** How much is thrown in one of them (cm3 a second), and how that goes: less and slower in a thick liquid, and nothing if it wouldn't go high enough. */
	static double Shed(const FPlace& Each, const FTold& Told, int32 Row, int32 Rows, FVector& OutGoes)
	{
		OutGoes = FMath::Lerp(Each.Goes, Each.GoesOver, (double(Row) + 0.5) / double(Rows));
		const double Left = Leaves(OutGoes.Size(), Told.Across, Told.Viscosity);
		OutGoes = OutGoes * FMath::Sqrt(Left);
		return OutGoes.Z > FMath::Sqrt(2.0 * Told.Falls * Told.Least) ? Each.Bares * FMath::Min(Each.Layer, double(Deepest) * Told.Size) * Left * Told.Strikes / double(Rows) : 0.0;
	}
	/** The same of what is drawn along, which goes as the thing itself. */
	static double Trail(const FPlace& Each, const FTold& Told, double Thick, int32 Rows, FVector& OutGoes)
	{
		const double Left = Leaves(Each.Rides.Size(), Told.Across, Told.Viscosity);
		OutGoes = Each.Rides * FMath::Sqrt(Left);
		return OutGoes.Z > FMath::Sqrt(2.0 * Told.Falls * Told.Least) ? Each.Bares * Thick * Left * Told.Strikes / double(Rows) : 0.0;
	}

	/** What a place throws: how much goes off there in all (cm3 a second), how fast at most (cm/s), how deep it would lie beside the edge if all of it went so fast (cm), and which share of it is thrown, the fastest first. */
	struct FThrown
	{
		double Flow = 0.0;
		double Pace = 0.0;
		double Deep = 1.0;
		double Share = 0.0;
	};
	FThrown Thrown(const FPlace& Each, const FTold& Told) const
	{
		FThrown Its;
		if (Each.Flow <= 0.0 || Each.Wide <= 1.e-3 || Each.Room < Told.Size)
		{
			return Its;
		}
		const double Left = Leaves(Each.Pace, Told.Across, Told.Viscosity);
		Its.Flow = Each.Flow * Left * Told.Strikes;
		Its.Pace = Each.Pace * FMath::Sqrt(Left);
		Its.Deep = FMath::Max(Its.Flow / (Each.Wide * FMath::Max(Its.Pace, 1.e-3)), 1.e-6);
		const double Rises = Its.Pace * Each.Up.Z;
		Its.Share = Rises > 1.e-6 ? FMath::Min(ShareOver(FMath::Sqrt(2.0 * Told.Falls * Told.Least) / Rises), ShareWithin(FMath::Min(Each.Room, double(Deepest) * Told.Size) / Its.Deep)) : 0.0;
		return Its;
	}

	/** (of LiesTo: which share lies within so far of the edge) */
	double ShareWithin(double Far) const
	{
		int32 n = 0;
		while (n < Steps && LiesTo[n + 1] < Far)
		{
			++n;
		}
		return n >= Steps ? 1.0 : (double(n) + (Far - LiesTo[n]) / (LiesTo[n + 1] - LiesTo[n])) / double(Steps);
	}
	static constexpr int32 Steps = 20;
	double LiesTo[Steps + 1] = {};
};

/** Streams beside each other, as close as drops lie. How much of the next drop of each there is already is kept from one time to the next, so that they leave one behind the other. */
struct FSomaSplashStreams
{
	/** (no more of them than that beside each other) */
	static constexpr int32 Most = 4000;
	TArray<float> Owed;
	uint32 Seed = 0;

	template <typename FChance>
	void Anew(FChance&& Chance)
	{
		Seed = uint32(Chance() * 4294967295.0);
		Owed.Reset();
	}

	/**
	 * What comes in so many seconds out of a stretch of the surface: so far to either side of its middle (Reaches, level) and so wide across from there (cm), going so (cm/s), in drops so wide. Quickest in its middle; only
	 * what goes higher than Least (cm) as it falls back so hard (Falls: cm/s2), and only this share of it (0 to 1). Chance and Says: as for a sheet. Jets: at one place it goes once as fast, a few drops further on up to so many
	 * times as fast (1 or more), somewhere else after each Beat, and its outer parts a little to their side.
	 */
	template <typename FChance, typename FSays>
	void Throw(const FVector& Middle, const FVector& Reaches, double Wide, const FVector& Goes, double Seconds, double Size, double Least, double Falls, double Share, FChance&& Chance, FSays&& Says, double Jets = 1.0, double Beat = 0.0)
	{
		const double Fits = FMath::Min(FMath::Sqrt(double(Most) * 0.87 * Size * Size / ((UE_DOUBLE_PI * Wide + 4.0 * Reaches.Size()) * Wide + 1.e-6)), 1.0), Reach = Fits * Reaches.Size(), High = 2.0 * Falls * Least;
		Wide *= Fits;
		const FVector Way = Reach > 1.e-6 ? Reaches * (Fits / Reach) : FVector::ForwardVector, Side(-Way.Y, Way.X, 0.0);
		const int32 Rows = FMath::FloorToInt32(Wide / (0.87 * Size) + 0.5), Each = FMath::FloorToInt32((Wide + Reach) / Size + 0.5);
		int32 Stream = 0;
		for (int32 r = -Rows; r <= Rows; ++r)
		{
			for (int32 n = -Each; n <= Each; ++n)
			{
				const double On = (double(n) + (r % 2 != 0 ? 0.5 : 0.0)) * Size, Off = double(r) * 0.87 * Size;
				const double Past = FMath::Max(FMath::Abs(On) - Reach, 0.0);
				if (Past * Past + Off * Off > FMath::Square(Wide + 0.25 * Size))
				{
					continue;
				}
				const int32 This = Stream++;
				if (This >= Owed.Num())
				{
					Owed.Add(float(Chance()));
				}
				const double Quick = FMath::Clamp(2.0 * FSomaSplashTears::Hills(Seed, 0.5 * double(n), 0.5 * double(r), Beat) - 0.5, 0.0, 1.0);
				const double Its = 0.88 * (1.0 - 0.45 * (FMath::Square(On / (Wide + Reach + Size)) + FMath::Square(Off / (Wide + Size)))) * (1.0 + (Jets - 1.0) * Quick), Aside = 0.35 * (1.0 - 1.0 / Jets) * On / (Wide + Reach + Size);
				if (Its * Goes.Z <= 0.0 || FMath::Square(Its * Goes.Z) < High)
				{
					continue;
				}
				const double Many = Its * Goes.Z * Seconds / Size;
				double Owes = double(Owed[This]) + Many;
				for (; Owes >= 1.0; Owes -= 1.0)
				{
					Says(Middle + Way * On + Side * Off + FVector(0.0, 0.0, 0.5 * Size), (Goes + Way * (Aside * Goes.Z)) * (Its * (0.98 + 0.04 * Chance())), Seconds * (Owes - 1.0) / Many, Share);
				}
				Owed[This] = float(Owes);
			}
		}
	}
};

/**
 * The column that rises where something has gone under. Behind what goes in fast there is a hole down to it. The liquid closes that from all sides, meets in the middle, and has nowhere to go but up: a thin stream, quick
 * at first and slower and thicker after. It comes some 2.1 sqrt(R / g) after the thing went under, and begins with some 0.6 to 0.7 of the pace at which that struck (measured for balls:
 * https://arxiv.org/html/2412.16508v2). Behind something long that went in flat the hole closes along a line: there it is as long, highest in the middle.
 */
struct FSomaSplashColumn
{
	/** The middle of the hole at the surface; half of how much longer it is than wide, that way; and how wide across from its middle (cm). */
	FVector Middle = FVector::ZeroVector;
	FVector Reaches = FVector::ZeroVector;
	double Radius = 0.0;
	/** How fast the thing struck (cm/s), when it was under, when the column begins (on whatever clock), and how long it rises for (s). */
	double Pace = 0.0;
	double UnderAt = 0.0;
	double Begins = 0.0;
	double Lasts = 0.0;
	/** What a thick liquid leaves of it (FSomaSplashSheet::Leaves). */
	double Left = 1.0;
	/** How hard the liquid is drawn back into its surface (cm/s2): set it before Set. */
	double Gravity = 981.0;
	/** 1: it comes as fast as that was measured. More: parts of it up to so many times as fast, others some twenty times a second. It is ragged for that, and comes apart as it flies. */
	double Jets = 1.0;
	/** So much of it comes (1: all of it). Less than all: it reaches less far, and if that isn't enough it is thinner. More: it is wider. */
	double Keeps = 1.0;
	/** What comes of it goes no higher than about this (cm; 0: as high as it goes; FSomaSplashes::FRod::Highest). */
	double Highest = 0.0;
	bool bBegun = false;
	FSomaSplashStreams Streams;

	double Hole() const { return UE_DOUBLE_PI * Radius * Radius + 4.0 * Radius * Reaches.Size(); }

	/** Something went under: from here to there, so wide across from its axis, having struck so fast. */
	void Set(const FVector& A, const FVector& B, double InRadius, double InPace, double Now, double Viscosity)
	{
		Middle = (A + B) * 0.5;
		Reaches = (B - A) * 0.5;
		Reaches.Z = 0.0;
		Radius = InRadius;
		Pace = InPace;
		UnderAt = Now;
		Settle(Viscosity);
	}

	/** Whether this hole and that one are one: they meet. */
	bool Meets(const FSomaSplashColumn& Other) const
	{
		// (as rounds along each, near enough)
		for (int32 n = -2; n <= 2; ++n)
		{
			const FVector At = Middle + Reaches * (0.5 * double(n));
			const double Long = Other.Reaches.SizeSquared(), On = Long > 1.e-6 ? FMath::Clamp(FVector::DotProduct(At - Other.Middle, Other.Reaches) / Long, -1.0, 1.0) : 0.0;
			const FVector Off = At - (Other.Middle + Other.Reaches * On);
			if (Off.X * Off.X + Off.Y * Off.Y < FMath::Square(1.1 * (Radius + Other.Radius)))
			{
				return true;
			}
		}
		return false;
	}

	/** Then it is this: as wide as both together, about the middle of both, and as long as from the one's far end to the other's. */
	void Take(const FSomaSplashColumn& Other, double Viscosity)
	{
		const double Mine = Hole(), Its = Other.Hole(), All = FMath::Max(Mine + Its, 1.e-6);
		const FVector Ends[4] = { Middle - Reaches, Middle + Reaches, Other.Middle - Other.Reaches, Other.Middle + Other.Reaches };
		FVector Longest = FVector::ZeroVector;
		for (int32 n = 0; n < 6; ++n)
		{
			static constexpr int32 One[6] = { 0, 0, 0, 1, 1, 2 }, Two[6] = { 1, 2, 3, 2, 3, 3 };
			const FVector Goes = Ends[Two[n]] - Ends[One[n]];
			Longest = Goes.SizeSquared() > Longest.SizeSquared() ? Goes : Longest;
		}
		Middle = (Middle * Mine + Other.Middle * Its) / All;
		Pace = (Pace * Mine + Other.Pace * Its) / All;
		Highest = Highest > 0.0 && Other.Highest > 0.0 ? FMath::Max(Highest, Other.Highest) : 0.0;
		UnderAt = FMath::Max(UnderAt, Other.UnderAt);
		const double Long = 0.5 * Longest.Size();
		Reaches = Longest * 0.5;
		Radius = (FMath::Sqrt(16.0 * Long * Long + 4.0 * UE_DOUBLE_PI * All) - 4.0 * Long) / (2.0 * UE_DOUBLE_PI);
		Settle(Viscosity);
	}

	/** Whether there is a column behind that at all: only if the hole was open for a while, and the liquid isn't so thick that it only creeps back. */
	bool IsAny() const { return Left > 0.6 && Pace > 2.0 * FMath::Sqrt(Gravity * Radius); }

	/** At a time after its beginning, as a share of how long it lasts: how fast it comes, and how wide it is across from its middle. */
	double PaceAt(double Share) const { return Pace * FMath::Sqrt(Left) * FMath::Lerp(0.65, 0.2, FMath::Sqrt(FMath::Clamp(Share, 0.0, 1.0))); }
	double RadiusAt(double Share) const { return Radius * Left * FMath::Lerp(0.1, 0.3, FMath::Clamp(Share, 0.0, 1.0)); }

	/** How much of it goes higher than that (cm), all together (cm3). */
	double Holds(double Least) const
	{
		double All = 0.0;
		constexpr int32 Parts = 10;
		for (int32 n = 0; n < Parts; ++n)
		{
			const double Share = (double(n) + 0.5) / double(Parts), Comes = PaceAt(Share) * 0.5 * (1.0 + Jets), Wide = RadiusAt(Share);
			All += Comes * Comes > 2.0 * Gravity * Least ? (UE_DOUBLE_PI * Wide * Wide + 3.0 * Wide * Reaches.Size()) * Comes * Lasts / double(Parts) : 0.0;
		}
		return All;
	}

	/** What comes of it from one time to another, in drops so wide: only what goes higher than Least (cm). Chance and Says: as for a sheet. */
	template <typename FChance, typename FSays>
	void Throw(double From, double To, double Size, double Least, FChance&& Chance, FSays&& Says)
	{
		const double First = FMath::Max(From, Begins), Last = FMath::Min(To, Begins + Lasts), Seconds = Last - First;
		if (Seconds <= 0.0)
		{
			return;
		}
		// (less of it: first less long, down to as long as it is wide, and then less wide; and more of it is wider)
		// (with Jets it is less full in place of that; and there is always some air in it, so it comes from more of the hole)
		const double Some = FMath::Min(FMath::Pow(FMath::Clamp(Keeps, 1.e-3, 1.0), 1.0 - 1.0 / Jets), FSomaSplashTears::Fullest);
		const double Share = (0.5 * (First + Last) - Begins) / Lasts, Full = RadiusAt(Share), Long = Reaches.Size();
		const double Area = Keeps / Some * (UE_DOUBLE_PI * Full * Full + 3.0 * Full * Long), Round = UE_DOUBLE_PI * Full * Full;
		const bool bWider = Keeps > Some;
		const double Wide = Area < Round ? FMath::Sqrt(Area / UE_DOUBLE_PI) : bWider ? (FMath::Sqrt(9.0 * Long * Long + 4.0 * UE_DOUBLE_PI * Area) - 3.0 * Long) / (2.0 * UE_DOUBLE_PI) : Full;
		const double Reach = Area < Round ? 0.0 : bWider ? Long : (Area - Round) / (3.0 * Full);
		Streams.Throw(Middle, Reaches.GetSafeNormal() * Reach, Wide, FVector(0.0, 0.0, PaceAt(Share)), Seconds, Size, Least, Gravity, Some, Chance,
			[&](const FVector& At, const FVector& Goes, double Ago, double Which) { Says(At, Goes, To - Last + Ago, Which); }, Jets, (Last - Begins) / 0.05);
	}

private:
	void Settle(double Viscosity)
	{
		Left = FSomaSplashSheet::Leaves(Pace, 2.0 * Radius, Viscosity);
		// (one that closes along a line takes longer: less comes from the sides)
		const double Long = Reaches.Size(), Time = FMath::Sqrt(Radius / Gravity);
		Begins = UnderAt + (2.1 + 0.9 * Long / (Long + Radius)) * Time;
		Lasts = 1.5 * Time;
	}
};

/**
 * The tail that something draws up after it as it leaves a liquid. Close behind anything blunt the liquid goes along with it (its wake), and goes on when the thing is out: at first as fast as that, and slower the further
 * back it was. How much there is of it follows from its drag on the way up, with a coefficient of 0.5, a ball's: what the liquid has been given by that is taken for a stream nearly as wide as the thing, as fast as it at
 * its back and at rest at the far end. That comes to 0.8 of the way, and less of a long one, for it widens and slows down.
 */
struct FSomaSplashTail
{
	/** The middle of where the thing left; half of how much longer that is than wide, that way (level); and how wide it was across from its middle (cm). */
	FVector Middle = FVector::ZeroVector;
	FVector Reaches = FVector::ZeroVector;
	double Radius = 0.0;
	/** How the thing went (cm/s); when it was out (on whatever clock), and how long the tail comes for (s). */
	FVector Goes = FVector::ZeroVector;
	double Begins = 0.0;
	double Lasts = 0.0;
	/** How far behind the thing the liquid still went along (cm), and how hard it is drawn back into its surface (cm/s2): set that before Set. */
	double Far = 0.0;
	double Gravity = 981.0;
	/** Only this share of it comes (0 to 1). */
	double Keeps = 1.0;
	/** What comes of it goes no higher than about this (cm; 0: as high as it goes; FSomaSplashes::FRod::Highest). */
	double Highest = 0.0;
	bool bBegun = false;
	FSomaSplashStreams Streams;

	/** A rod with round ends left, so wide across from its axis, going so, having come through so much of the liquid (cm). Only what goes higher than Least (cm) counts. */
	void Set(const FVector& A, const FVector& B, double InRadius, const FVector& InGoes, double Now, double Came, double Viscosity, double Least)
	{
		const FVector& Low = A.Z < B.Z ? A : B;
		const FVector Axis = (A.Z < B.Z ? B : A) - Low, Way = Axis.GetSafeNormal();
		const double Pace = InGoes.Size(), Left = FSomaSplashSheet::Leaves(Pace, 2.0 * InRadius, Viscosity);
		// As far as it goes broadside there is a wake behind all of its length, and as far as it goes along its axis only behind its end.
		const double Broad = Pace > 1.e-6 ? FMath::Sqrt(FMath::Max(1.0 - FMath::Square(FVector::DotProduct(InGoes, Way) / Pace), 0.0)) : 0.0;
		Middle = Low + Axis * (0.5 * Broad);
		Middle.Z = 0.0;
		Reaches = FVector(Axis.X, Axis.Y, 0.0) * (0.5 * Broad);
		Radius = InRadius * Left;
		Goes = InGoes * FMath::Sqrt(Left);
		Far = 0.8 * Came / (1.0 + Came / (8.0 * InRadius));
		Begins = Now;
		Lasts = FMath::Max(Far / FMath::Max(Pace, 1.0) * (Goes.Z / FMath::Sqrt(2.0 * Gravity * Least) - 1.0), 0.0);
	}

	/** So long after its beginning (s): which share of the thing's own pace what comes then has, and how wide it is across from its middle (cm). */
	double PaceAt(double Since) const { return 1.0 / (1.0 + Goes.Size() * Since / FMath::Max(Far, 1.e-3)); }
	double RadiusAt(double Since) const { return Radius * (0.4 + 0.4 * PaceAt(Since)); }

	/** How much there is of it (cm3). */
	double Holds() const
	{
		double All = 0.0;
		constexpr int32 Parts = 10;
		for (int32 n = 0; n < Parts; ++n)
		{
			const double Since = Lasts * (double(n) + 0.5) / double(Parts), Wide = RadiusAt(Since);
			All += (UE_DOUBLE_PI * Wide + 4.0 * Reaches.Size()) * Wide * Goes.Z * PaceAt(Since) * Lasts / double(Parts);
		}
		return All;
	}

	/** What comes of it from one time to another. */
	template <typename FChance, typename FSays>
	void Throw(double From, double To, double Size, double Least, FChance&& Chance, FSays&& Says)
	{
		const double First = FMath::Max(From, Begins), Last = FMath::Min(To, Begins + Lasts), Seconds = Last - First;
		if (Seconds > 0.0)
		{
			const double Since = 0.5 * (First + Last) - Begins;
			Streams.Throw(Middle, Reaches, RadiusAt(Since), Goes * PaceAt(Since), Seconds, Size, Least, Gravity, Keeps, Chance, [&](const FVector& At, const FVector& So, double Ago, double Which) { Says(At, So, To - Last + Ago, Which); });
		}
	}
};

/** Places, and whether one is near any of them, without looking at them all: thousands of drops can leave in a frame. */
struct FSomaSplashPlaces
{
	/** None; and near is less than that from now on (cm). */
	void Reset(double InNear)
	{
		if (Places.Num() > 0 || Heads.Num() == 0)
		{
			Places.Reset();
			Heads.SetNum(Cells);
			for (int32& Head : Heads)
			{
				Head = INDEX_NONE;
			}
		}
		Near = FMath::Max(InNear, 1.e-3);
	}

	bool IsNear(const FVector& At) const
	{
		// (Its cells are twice as wide as that is, so what is near is in two of them each way at the most.)
		for (int32 X = CellOf(At.X - Near); X <= CellOf(At.X + Near); ++X)
		{
			for (int32 Y = CellOf(At.Y - Near); Y <= CellOf(At.Y + Near); ++Y)
			{
				for (int32 Z = CellOf(At.Z - Near); Z <= CellOf(At.Z + Near); ++Z)
				{
					for (int32 n = Heads[HeadOf(X, Y, Z)]; n != INDEX_NONE; n = Places[n].Next)
					{
						if (FVector::DistSquared(Places[n].At, At) < Near * Near)
						{
							return true;
						}
					}
				}
			}
		}
		return false;
	}

	void Add(const FVector& At)
	{
		int32& Head = Heads[HeadOf(CellOf(At.X), CellOf(At.Y), CellOf(At.Z))];
		Head = Places.Add({ At, Head });
	}

private:
	static constexpr int32 Cells = 1024;
	struct FPlace
	{
		FVector At;
		/** The next one that has the same head: another cell's may be among them. */
		int32 Next;
	};
	int32 CellOf(double Along) const { return FMath::FloorToInt32(Along / (2.0 * Near)); }
	static int32 HeadOf(int32 X, int32 Y, int32 Z) { return int32((uint32(X) * 73856093u ^ uint32(Y) * 19349663u ^ uint32(Z) * 83492791u) & uint32(Cells - 1)); }
	TArray<FPlace> Places;
	TArray<int32> Heads;
	double Near = 1.0;
};

/** All that goes into one liquid and comes out of it, and what that throws, from frame to frame. It knows nothing of who they are. */
class FSomaSplashes
{
public:
	/** A rod with round ends that may go in: where it is, over the level that the liquid has at rest (Z), and where it was a frame ago. */
	struct FRod
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector WasA = FVector::ZeroVector;
		FVector WasB = FVector::ZeroVector;
		double Radius = 1.0;
		/** What it throws goes no higher than about this (cm; 0: as high as it goes), and nor does what comes after it, a column or a tail. */
		double Highest = 0.0;
		/** Whose it is, for whoever keeps them. */
		int32 Of = 0;
		/** It has come from where it was, and wasn't put where it is. */
		bool bKnown = false;

		/** (kept from frame to frame) */
		TArray<float> Owed;
		int32 Strips = 0;
		/** How fast it struck (cm/s), since it came to the surface from above. 0: it didn't. */
		double Struck = 0.0;
		/** How deep under the surface its lowest has been a moment ago (cm). */
		double Deep = 0.0;
	};

	struct FHow
	{
		/** So many times as much; no more drops than this a second; only what goes higher than this (cm); how wide a drop is (cm). */
		double Strikes = 1.0;
		double MostDrops = 2000.0;
		double Least = 8.0;
		double Size = 1.5;
		/** How thick the liquid is (cm2/s). */
		double Viscosity = 0.01;
		/** How hard it is drawn back into its surface (cm/s2), and no drop goes higher than about this (cm; 0: as high as it goes). */
		double Falls = 981.0;
		double Reaches = 0.0;
		/** How the column comes that rises where something has gone under (FSomaSplashColumn::Jets; 1 or more), and up to so many times as much of it as is reckoned, if Strikes says so. */
		double Jets = 1.0;
	};

	/** What a frame came to: how much would have been thrown (cm3), how many drops were, about where, and how fast the fastest of what struck the surface or broke out of it went (cm/s). */
	struct FTold
	{
		double Would = 0.0;
		int32 Drops = 0;
		FVector At = FVector::ZeroVector;
		double Pace = 0.0;
	};

	/**
	 * A frame of so long (s). IsIn(where): whether there is liquid at that place of the surface. Chance(): a number from 0 to 1. Says(where it leaves the surface, how it goes: cm/s, how long after
	 * the frame has begun: s): a drop, and whether there was room for it.
	 */
	template <typename FIsIn, typename FChance, typename FSays>
	FTold Step(TArrayView<FRod> Rods, double Dt, const FHow& How, FIsIn&& IsIn, FChance&& Chance, FSays&& Says)
	{
		FTold Told;
		const double From = Clock;
		Clock += Dt;
		Bucket = Bucket < 0.0 ? How.MostDrops : FMath::Min(Bucket + How.MostDrops * Dt, How.MostDrops);
		Cuts.Reset();
		New.Reset(FMath::Sqrt(0.4) * How.Size);
		if (Dt <= 0.0)
		{
			return Told;
		}
		const double Slowest = FMath::Sqrt(2.0 * How.Falls * How.Least), Volume = FMath::Cube(How.Size);
		for (int32 r = 0; r < Rods.Num(); ++r)
		{
			Cut(Rods, r, From, Dt, Slowest, How, IsIn, Chance, Told);
		}
		// No more than there may be: in each frame a share of what is left, so that what comes a moment later finds some as well.
		const FSomaSplashTears Tears(How.Size, How.Falls);
		const auto Put = [&](const FVector& At, const FVector& Leaves, double Ago, double Share)
		{
			if (!Tears.IsIn(At, Clock - Ago, Share))
			{
				return;
			}
			const FVector Goes = Within(Leaves, How.Reaches, How.Falls) + Tears.Stirs(At, Clock - Ago, Leaves.Size());
			// (by where it is at the end of the frame: clear of the others, and of whoever goes in)
			const FVector Is = At + Goes * Ago - FVector(0.0, 0.0, 0.5 * How.Falls * Ago * Ago);
			if (New.IsNear(Is))
			{
				return;
			}
			for (const FRod& Rod : Rods)
			{
				if (Off(Is, Rod.A, Rod.B) < Rod.Radius + 0.3 * How.Size)
				{
					return;
				}
			}
			if (Bucket >= 1.0 && Says(At, Goes, FMath::Max(Dt - Ago, 0.0)))
			{
				New.Add(Is);
				Bucket -= 1.0;
				Told.At += At;
				++Told.Drops;
			}
		};
		const double May = Bucket * (1.0 - FMath::Exp(-Dt / 0.04)) * Volume, Keeps = Told.Would > May ? May / Told.Would : 1.0;
		for (FCut& Each : Cuts)
		{
			Each.Told.Keeps = Keeps;
			Each.Sheet.Throw(Each.Told, MakeArrayView(Rods[Each.Rod].Owed), Chance, [&](const FVector& At, const FVector& Goes, double Ago, double Share) { Put(At, Within(Goes, Rods[Each.Rod].Highest, How.Falls), Ago + Each.Until, Share); });
		}
		// (up to so many times as much as is reckoned is in what comes after something: Jets of it. What Strikes adds over that is the crown's alone.)
		const double After = FMath::Clamp(How.Strikes, 1.0, How.Jets);
		for (int32 c = Columns.Num() - 1; c >= 0; --c)
		{
			FSomaSplashColumn& Each = Columns[c];
			if (Clock < Each.Begins)
			{
				continue;
			}
			if (!Each.bBegun)
			{
				// Whatever stands there or lies close under keeps it from rising. And it takes no more than a good third of what drops there may be.
				Each.bBegun = true;
				const bool bStands = Rods.ContainsByPredicate([&Each](const FRod& Rod) { return Off(Each.Middle, Rod.A, Rod.B) < Rod.Radius + 0.7 * Each.Radius; });
				const double Holds = bStands || !Each.IsAny() || !IsIn(Each.Middle) ? 0.0 : Each.Holds(How.Least) * How.Strikes;
				Each.Lasts = Holds > 0.0 ? Each.Lasts : 0.0;
				Each.Keeps = Holds > 0.0 ? FMath::Min(0.35 * Bucket * Volume / Holds, 1.0) * After * FMath::Min(How.Strikes, 1.0) : 0.0;
				Each.Streams.Anew(Chance);
			}
			Each.Throw(From, Clock, How.Size, How.Least, Chance, [&](const FVector& At, const FVector& Goes, double Ago, double Share) { Put(At, Within(Goes, Each.Highest, How.Falls), Ago, Share); });
			if (Clock >= Each.Begins + Each.Lasts)
			{
				Columns.RemoveAt(c);
			}
		}
		for (int32 t = Tails.Num() - 1; t >= 0; --t)
		{
			FSomaSplashTail& Each = Tails[t];
			if (!Each.bBegun)
			{
				Each.bBegun = true;
				Each.Keeps = IsIn(Each.Middle) ? FMath::Min(0.35 * Bucket * Volume * After / FMath::Max(Each.Holds() * How.Strikes, 1.e-3), 1.0) * FMath::Min(How.Strikes, 1.0) : 0.0;
				Each.Streams.Anew(Chance);
			}
			Each.Throw(From, Clock, How.Size, How.Least, Chance, [&](const FVector& At, const FVector& Goes, double Ago, double Share) { Put(At, Within(Goes, Each.Highest, How.Falls), Ago, Share); });
			if (Clock >= Each.Begins + Each.Lasts || Each.Keeps <= 0.0)
			{
				Tails.RemoveAt(t);
			}
		}
		Told.At = Told.Drops > 0 ? Told.At / double(Told.Drops) : Told.At;
		return Told;
	}

	/** Whether there is anything still to come, though nothing goes in. */
	bool IsBusy() const { return Columns.Num() > 0 || Tails.Num() > 0; }
	int32 NumColumns() const { return Columns.Num(); }

	/** As if nothing had ever gone in. */
	void Reset()
	{
		Columns.Reset();
		Tails.Reset();
		Bucket = -1.0;
	}

private:
	/** How something goes that is to go no higher than about so (cm; 0: as high as it goes), and is drawn back so hard (cm/s2): what is slow goes as it does, and what is fast no faster than that has it go. */
	static FVector Within(const FVector& Leaves, double Highest, double Falls)
	{
		const double Pace = Leaves.Size(), Fastest = FMath::Sqrt(2.0 * Falls * FMath::Max(Highest, 0.0));
		return Fastest > 0.0 && Pace > 1.0 ? Leaves * (Fastest * FMath::Tanh(Pace / Fastest) / Pace) : Leaves;
	}

	/** How far a place is from a line. */
	static double Off(const FVector& At, const FVector& A, const FVector& B)
	{
		const FVector Goes = B - A;
		const double Long = Goes.SizeSquared();
		return FVector::Dist(At, A + Goes * (Long > 1.e-9 ? FMath::Clamp(FVector::DotProduct(At - A, Goes) / Long, 0.0, 1.0) : 0.0));
	}

	/** What one of them pushes aside in this frame, gone through in steps no longer than a third of how thick it is; and whether it has gone under. */
	template <typename FIsIn, typename FChance>
	void Cut(TArrayView<FRod> Rods, int32 r, double From, double Dt, double Slowest, const FHow& How, FIsIn&& IsIn, FChance&& Chance, FTold& Told)
	{
		FRod& Rod = Rods[r];
		const FVector GoesA = (Rod.A - Rod.WasA) / Dt, GoesB = (Rod.B - Rod.WasB) / Dt;
		const double Fastest = FMath::Sqrt(FMath::Max(GoesA.SizeSquared(), GoesB.SizeSquared()));
		if (!Rod.bKnown)
		{
			Rod.Struck = Rod.Deep = 0.0;
			return;
		}
		const double WasLow = FMath::Min(Rod.WasA.Z, Rod.WasB.Z) - Rod.Radius, IsLow = FMath::Min(Rod.A.Z, Rod.B.Z) - Rod.Radius, WasTop = FMath::Max(Rod.WasA.Z, Rod.WasB.Z) + Rod.Radius, IsTop = FMath::Max(Rod.A.Z, Rod.B.Z) + Rod.Radius;
		// (that it came from further down once counts for no longer than a wave as long as it is thick takes)
		Rod.Deep = FMath::Max(Rod.Deep * FMath::Exp(-0.5 * Dt * FMath::Sqrt(How.Falls / Rod.Radius)), -FMath::Min(WasLow, IsLow));
		if (WasTop <= 0.0 && IsTop > 0.0)
		{
			Anew(Rod, Chance);
		}
		if (WasLow < 0.0 && IsLow >= 0.0)
		{
			// It is out, and draws a tail after it.
			const FVector Goes = Rod.A.Z < Rod.B.Z ? GoesA : GoesB;
			if (Goes.Z > Slowest)
			{
				FSomaSplashTail& Tail = Tails.AddDefaulted_GetRef();
				Tail.Gravity = How.Falls;
				Tail.Highest = Rod.Highest;
				Tail.Set(FMath::Lerp(Rod.A, Rod.WasA, IsLow / (IsLow - WasLow)), FMath::Lerp(Rod.B, Rod.WasB, IsLow / (IsLow - WasLow)), Rod.Radius, Goes, From - Dt * WasLow / (IsLow - WasLow), Rod.Deep, How.Viscosity, How.Least);
				Told.Pace = FMath::Max(Told.Pace, Goes.Z);
			}
		}
		if (WasLow >= 0.0 && IsLow < 0.0)
		{
			// It comes to the surface: another splash than the last.
			Rod.Struck = 1.0;
			Anew(Rod, Chance);
		}
		else if (IsLow >= 0.0)
		{
			Rod.Struck = 0.0;
		}
		if (Rod.Struck > 0.0)
		{
			Rod.Struck = FMath::Max(Rod.Struck, -0.5 * (GoesA.Z + GoesB.Z));
			Told.Pace = FMath::Max(Told.Pace, Rod.Struck);
			if (WasTop > 0.0 && IsTop <= 0.0)
			{
				// It is under, and there is a hole behind it: one with those that are there already, where they meet.
				FSomaSplashColumn Hole;
				Hole.Gravity = How.Falls;
				Hole.Jets = How.Jets;
				Hole.Highest = Rod.Highest;
				Hole.Set(FVector(Rod.A.X, Rod.A.Y, 0.0), FVector(Rod.B.X, Rod.B.Y, 0.0), Rod.Radius, Rod.Struck, From + Dt * WasTop / FMath::Max(WasTop - IsTop, 1.e-6), How.Viscosity);
				for (int32 c = 0; c < Columns.Num(); ++c)
				{
					if (!Columns[c].bBegun && Columns[c].Meets(Hole))
					{
						Hole.Take(Columns[c], How.Viscosity);
						Columns.RemoveAt(c);
						c = INDEX_NONE;
					}
				}
				Columns.Add(Hole);
				Rod.Struck = 0.0;
			}
		}
		if (Fastest < Slowest || FMath::Min(WasLow, IsLow) >= 0.0 || FMath::Max(WasTop, IsTop) <= 0.0)
		{
			return;
		}
		if (Rod.Strips == 0)
		{
			Rod.Strips = FSomaSplashSheet::StripsOf((Rod.B - Rod.A).Size(), Rod.Radius, How.Size);
			Rod.Owed.SetNum(FSomaSplashSheet::NumOwed(Rod.Strips));
			for (float& Owes : Rod.Owed)
			{
				Owes = float(Chance());
			}
		}
		// (Whoever has many shapes has most of them out of each other's reach. What is thrown leaves from within twice as far from this one's axis as it is thick.)
		Near.Reset();
		const auto Reaches = [](const FRod& Of) { return 0.5 * FVector::Dist(Of.A, Of.B) + FMath::Max(FVector::Dist(Of.A, Of.WasA), FVector::Dist(Of.B, Of.WasB)); };
		const FVector Middle = (Rod.A + Rod.B) * 0.5;
		const double Mine = Reaches(Rod) + 2.0 * Rod.Radius + (double(FSomaSplashSheet::Deepest) + 3.0) * How.Size;
		for (int32 o = 0; o < Rods.Num(); ++o)
		{
			if (o != r && FVector::Dist(Middle, (Rods[o].A + Rods[o].B) * 0.5) < Mine + Reaches(Rods[o]) + Rods[o].Radius)
			{
				Near.Add(o);
			}
		}
		const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Fastest * Dt / (0.3 * Rod.Radius)), 1, 12);
		for (int32 s = 0; s < Steps; ++s)
		{
			const double Share = (double(s) + 0.5) / double(Steps);
			FCut& Its = Cuts.AddDefaulted_GetRef();
			Its.Rod = r;
			if (!Its.Sheet.Of(FMath::Lerp(Rod.WasA, Rod.A, Share), FMath::Lerp(Rod.WasB, Rod.B, Share), Rod.Radius, GoesA, GoesB, 0.0, Dt / double(Steps), Rod.Deep))
			{
				Cuts.Pop();
				continue;
			}
			// What lies between two of them is shared by both; and beyond the pool's edge there is nothing to throw.
			for (FSomaSplashSheet::FPlace& Each : Its.Sheet.Edge)
			{
				bool bFree = Each.Flow > 0.0 || Each.Bares > 0.0;
				for (int32 n = 0; n < Near.Num() && bFree; ++n)
				{
					const int32 o = Near[n];
					const FVector A = FMath::Lerp(Rods[o].WasA, Rods[o].A, Share), B = FMath::Lerp(Rods[o].WasB, Rods[o].B, Share);
					const double Clear = Rods[o].Radius + 0.3 * How.Size, Far = Off(Each.At, A, B);
					if (Far > Clear + (double(FSomaSplashSheet::Deepest) + 1.0) * How.Size)
					{
						continue;
					}
					bFree = Far >= Clear;
					for (int32 d = 0; d < FSomaSplashSheet::Deepest && bFree; ++d)
					{
						if (Off(Each.At + Each.Out * (How.Size * (double(d) + 0.5)), A, B) < Clear)
						{
							Each.Room = FMath::Min(Each.Room, 0.5 * How.Size * double(d));
							break;
						}
					}
				}
				if (!bFree || !IsIn(Each.At + Each.Out * How.Size))
				{
					Each.Flow = Each.Bares = 0.0;
				}
			}
			Its.Told.Seconds = Dt / double(Steps);
			Its.Until = Dt * (1.0 - double(s + 1) / double(Steps));
			Its.Told.Viscosity = How.Viscosity;
			Its.Told.Size = How.Size;
			Its.Told.Least = How.Least;
			Its.Told.Falls = How.Falls;
			Its.Told.Strikes = How.Strikes;
			Its.Told.Across = 2.0 * Rod.Radius;
			Its.Told.Strips = Rod.Strips;
			const double Would = Its.Sheet.Throws(Its.Told);
			if (Would <= 0.0)
			{
				Cuts.Pop();
				continue;
			}
			Told.Would += Would;
			Told.Pace = FMath::Max(Told.Pace, Its.Sheet.Bares > 0.0 ? 0.5 * (GoesA.Z + GoesB.Z) : 0.0);
		}
	}

	/** Another splash of it than the last. */
	template <typename FChance>
	static void Anew(FRod& Rod, FChance&& Chance)
	{
		for (float& Owes : Rod.Owed)
		{
			Owes = float(Chance());
		}
	}

	struct FCut
	{
		FSomaSplashSheet Sheet;
		FSomaSplashSheet::FTold Told;
		int32 Rod = 0;
		/** How long before the end of the frame it is over (s). */
		double Until = 0.0;
	};
	TArray<FCut> Cuts;
	FSomaSplashPlaces New;
	TArray<int32> Near;
	TArray<FSomaSplashColumn> Columns;
	TArray<FSomaSplashTail> Tails;
	double Clock = 0.0;
	/** How many drops there may be now. Below 0: it hasn't begun. */
	double Bucket = -1.0;
};
