#include "SomaPillarSheet.h"

#include "SomaLiquids.h"

namespace
{
	/** The waves go in steps of this length (s), so many at the most in one call. */
	constexpr double StepOf = 1.0 / 120.0;
	constexpr int32 StepsMost = 12;
	/** The profile begins so far below its foot (cm): no floor is quite even. */
	constexpr double PillarBelow = 2.0;
	/** The swell: the wave length in the middle of its spectrum (cm), the width of that spectrum (of the logarithm), and the share of its peak below which a mode has none. */
	constexpr double SwellLong = 70.0;
	constexpr double SwellWide = 0.42;
	constexpr double SwellFrom = 0.04;
	/** Depths for which it is tabled what a body does to the surface over it (cm). */
	constexpr int32 DepthsNum = 7;
	constexpr double Depths[DepthsNum] = { 4.0, 7.0, 11.0, 17.0, 26.0, 40.0, 60.0 };
	/** The waves together are at most about so high (root mean square, share of the radius): more than that is damped away. */
	constexpr double WavesMost = 0.14;
	/** Waves break: where the surface is steeper than this as a whole (root mean square slope), it has an eddy viscosity of so much (cm2/s) for each such part more, which takes the short waves first. */
	constexpr double SteepMost = 0.16;
	constexpr double SteepEddies = 26.0;
	/** Liquid that stretches out: how fast it goes at the most (cm/s), how fast it gets there (cm/s2), and how thick it lies over what it covers (cm). */
	constexpr double ReachFast = 900.0;
	constexpr double ReachQuick = 9000.0;
	/** And how fast it still is as it is there (cm/s), which it falls back from. */
	constexpr double ReachStops = 60.0;
	constexpr double ReachOver = 3.0;
	/** What it covers has a slope round it down to the column, out to so many times its radius. */
	constexpr double ReachBeyond = 1.7;
	/** Share of the volume that has stretched out which is missing in the column, and of the speed at which it falls back that the column's surface takes on. */
	constexpr double ReachTakes = 0.6;
	constexpr double ReachLands = 0.3;
	/** A wave shorter than about this many spans of the grid isn't drawn. */
	constexpr double SpansSeen = 1.8;
	/** Where the surface is steeper than this (the cosine of its slope), how far off it something is goes by the surface about that place, as far as so many cm, and not by the slope there. */
	constexpr double OffSteep = 0.6;
	constexpr double OffWithin = 40.0;
	/** A column that falls and runs out: the way that it has to come down until the sheet at its foot is as deep as it gets, and the width of the bend from its side into that sheet, both as shares of its radius. */
	constexpr double SpillComes = 0.5;
	constexpr double SpillBend = 0.22;
	/** The sheet's edge is round over so many times its depth and so much more (cm), and it is by so much deeper right behind that, for it runs up on what the floor holds back. */
	constexpr double SpillEdge = 1.5;
	constexpr double SpillEdgeLeast = 1.5;
	constexpr double SpillHead = 0.45;
	/** An open top closes to a dome of so many radii as it comes off what it ended in, over so much of its way down (cm). */
	constexpr double SpillCloses = 0.7;
	constexpr double SpillClosesOver = 35.0;

	float Smooth(float X)
	{
		X = FMath::Clamp(X, 0.f, 1.f);
		return X * X * (3.f - 2.f * X);
	}
}

FSomaPillarSheet::FHow FSomaPillarSheet::FHow::Of(const FSomaLiquidBehaviour& Is, double Pulls, double Swell)
{
	FHow How;
	How.Pulls = FMath::Max(Pulls, 1.0);
	How.Skin = 109.0 * double(Is.Coheres);
	How.Thick = FMath::Max(double(Is.Viscosity), 0.0);
	// (what is as thick as oil has little of a swell, honey has none)
	How.Swell = Swell / (1.0 + 0.4 * How.Thick);
	return How;
}

void FSomaPillarSheet::Lays(const FShape& Is, int32 InRound, double InApart)
{
	Shape = Is;
	Shape.Radius = FMath::Max(Shape.Radius, 5.0);
	Shape.Dome = FMath::Clamp(Shape.Dome, 0.0, 3.0 * Shape.Radius);
	Shape.High = FMath::Max(Shape.High, Shape.Dome + Shape.Radius);
	Shape.Foot = FMath::Max(Shape.Foot, 0.0);
	Shape.FootOver = FMath::Max(Shape.FootOver, 1.0);
	Round = FMath::Clamp((InRound + 3) / 4 * 4, 16, 256);
	Between = FMath::Clamp(InApart, 1.0, 20.0);
	const double R = Shape.Radius, D = Shape.Dome;

	// The rounded top is a quarter of an ellipse: its rows lie evenly along it
	constexpr int32 Fine = 256;
	TArray<double> Arc;
	Arc.SetNumUninitialized(Fine + 1);
	Arc[0] = 0.0;
	for (int32 k = 1; k <= Fine; ++k)
	{
		const double One = UE_DOUBLE_HALF_PI * double(k - 1) / Fine, Two = UE_DOUBLE_HALF_PI * double(k) / Fine;
		Arc[k] = Arc[k - 1] + FMath::Sqrt(FMath::Square(R * (FMath::Cos(Two) - FMath::Cos(One))) + FMath::Square(D * (FMath::Sin(Two) - FMath::Sin(One))));
	}
	const double Straight = Shape.High - D + PillarBelow + (D > 0.0 ? 0.0 : PillarBelow);
	const int32 OnTop = D > 0.0 ? FMath::Max(FMath::RoundToInt32(Arc[Fine] / Between), 4) : 0;
	int32 OnSide = FMath::Max(FMath::RoundToInt32(Straight / Between), 4);
	// (a number of spans that can be halved twice)
	OnSide += (4 - (OnSide + OnTop) % 4) % 4;
	Rows = OnSide + OnTop + 1;
	FirstDome = OnSide;
	Profile.SetNum(Rows);
	for (int32 r = 0; r < Rows; ++r)
	{
		FRow& Row = Profile[r];
		if (r <= OnSide)
		{
			const double Z = -PillarBelow + Straight * double(r) / double(OnSide);
			Row.High = Z;
			Row.Wide = R + Shape.Foot * FMath::Exp(-FMath::Max(Z, 0.0) / Shape.FootOver);
			if (D <= 0.0)
			{
				Row.Wide += Shape.Foot * FMath::Exp(-FMath::Max(Shape.High - Z, 0.0) / Shape.FootOver);
			}
			Row.OutR = 1.0;
			Row.OutZ = 0.0;
			Row.From = Z;
			Row.Off = Row.Wide;
			Row.Far = Z + PillarBelow;
			continue;
		}
		const double Want = Arc[Fine] * double(r - OnSide) / double(OnTop);
		int32 k = 1;
		while (k < Fine && Arc[k] < Want)
		{
			++k;
		}
		const double Angle = r == Rows - 1 ? UE_DOUBLE_HALF_PI : UE_DOUBLE_HALF_PI * (double(k - 1) + (Want - Arc[k - 1]) / FMath::Max(Arc[k] - Arc[k - 1], 1.e-9)) / Fine;
		const double X = r == Rows - 1 ? 0.0 : R * FMath::Cos(Angle), Z = D * FMath::Sin(Angle);
		const double Length = FMath::Sqrt(FMath::Square(X / (R * R)) + FMath::Square(Z / (D * D)));
		Row.Wide = X;
		Row.High = Shape.High - D + Z;
		Row.OutR = X / (R * R * Length);
		Row.OutZ = Z / (D * D * Length);
		Row.Off = R * R * Length;
		Row.From = Row.High - Row.Off * Row.OutZ;
		Row.Far = Straight + Want;
	}
	Long = Profile[Rows - 1].Far;

	Halves = FMath::Clamp(FMath::RoundToInt32(Long / (1.5 * Between)), 8, 64);
	Turns = 2 * FMath::Clamp(Round / 4, 4, 24) + 1;
	const int32 Every = Halves * Turns, Points = Rows * Round;
	for (TArray<float>* Each : { &Much, &Goes, &Numbers, &Norms, &Step[0], &Step[1], &Step[2], &Step[3] })
	{
		Each->Init(0.f, Every);
	}
	for (TArray<float>* Each : { &Wave, &Out, &OutGoes, &Wants, &Solid, &Stirred, &Field, &Lands, &Scratch })
	{
		Each->Init(0.f, Points);
	}
	Lengthwise.SetNumUninitialized(Halves * Rows);
	for (int32 n = 0; n < Halves; ++n)
	{
		const double K = UE_DOUBLE_PI * double(n) / Long;
		for (int32 r = 0; r < Rows; ++r)
		{
			Lengthwise[n * Rows + r] = float(FMath::Cos(K * Profile[r].Far));
		}
		for (int32 t = 0; t < Turns; ++t)
		{
			const double M = double((t + 1) / 2);
			Numbers[n * Turns + t] = float(FMath::Sqrt(K * K + M * M / (R * R)));
			Norms[n * Turns + t] = float(1.0 / (R * Long * (n > 0 ? 0.5 : 1.0) * UE_DOUBLE_TWO_PI * (t > 0 ? 0.5 : 1.0)));
		}
	}
	Fades.SetNumUninitialized(Rows * Turns);
	for (int32 r = 0; r < Rows; ++r)
	{
		const double Share = FMath::Clamp(Profile[r].Wide / R, 0.0, 1.0);
		for (int32 t = 0; t < Turns; ++t)
		{
			const int32 M = (t + 1) / 2;
			Fades[r * Turns + t] = float(r <= FirstDome || M == 0 ? 1.0 : M == 1 ? Share : M == 2 ? Share * Share : Share * Share * Share);
		}
	}
	// What a body at a depth d does to the surface over it: of the wave number K the share exp(-K d), and K times that for what goes along the normal
	Lifts.SetNumUninitialized(DepthsNum * Every);
	Shoves.SetNumUninitialized(DepthsNum * Every);
	for (int32 b = 0; b < DepthsNum; ++b)
	{
		for (int32 j = 0; j < Every; ++j)
		{
			const double K = double(Numbers[j]), Of = UE_DOUBLE_TWO_PI * FMath::Exp(-K * Depths[b]) * double(Norms[j]);
			Lifts[b * Every + j] = float(j > 0 ? Of * K : 0.0);
			Shoves[b * Every + j] = float(j > 0 ? Of : 0.0);
		}
	}
	bLearnt = false;
	bSwells = false;
	Owed = 0.0;
	TopHalf = Halves;
	TopTurn = Turns;
	WaveEvery = 0;
	bOut = bSolid = false;
	bCalm = true;
	MostOut = 0.0;
	MostStirred = 0.f;
	Quiet = 10.0;
	Fuller = 0.0;
	Thrown.Reset();
	Touches.Reset();
	Toward = 0.0;
	Closer = 0.0;
	Faces(0.0, 1.0);
}

double FSomaPillarSheet::PointOf(double Angle) const
{
	double Half = 0.5 * (Angle - Toward);
	Half -= UE_DOUBLE_PI * FMath::FloorToDouble(Half / UE_DOUBLE_PI + 0.5);
	// (Half is within a quarter turn of 0 now)
	const double U = Closer == 1.0 ? Half : FMath::Atan2(Closer * FMath::Sin(Half), FMath::Cos(Half));
	const double Point = U / UE_DOUBLE_PI * double(Round);
	return Point < 0.0 ? Point + double(Round) : Point;
}

double FSomaPillarSheet::AngleOf(double Point) const
{
	double U = Point / double(Round);
	U -= FMath::FloorToDouble(U + 0.5);
	const double Half = UE_DOUBLE_PI * U;
	return Toward + 2.0 * (Closer == 1.0 ? Half : FMath::Atan2(FMath::Sin(Half), Closer * FMath::Cos(Half)));
}

void FSomaPillarSheet::Faces(double InToward, double InCloser)
{
	InCloser = FMath::Clamp(InCloser, 1.0, 4.0);
	const double By = InToward - Toward - UE_DOUBLE_TWO_PI * FMath::FloorToDouble((InToward - Toward) / UE_DOUBLE_TWO_PI + 0.5);
	if (Angles.Num() == Round && FMath::Abs(InCloser - Closer) < 0.004 && (FMath::Abs(By) < 0.004 || (InCloser < 1.01 && Closer < 1.01)))
	{
		return;
	}
	// What lies on the grid goes over to the new places
	const bool bHad = Angles.Num() == Round && Closer > 0.0;
	TArray<int32> From;
	TArray<float> Share;
	const double NewToward = Toward + By;
	if (bHad && (bOut || bSolid || MostStirred > 0.f))
	{
		From.SetNumUninitialized(Round);
		Share.SetNumUninitialized(Round);
		for (int32 i = 0; i < Round; ++i)
		{
			double U = double(i) / double(Round);
			U -= FMath::FloorToDouble(U + 0.5);
			const double Half = UE_DOUBLE_PI * U;
			const double Point = PointOf(NewToward + 2.0 * FMath::Atan2(FMath::Sin(Half), InCloser * FMath::Cos(Half)));
			const int32 One = FMath::FloorToInt32(Point);
			From[i] = One % Round;
			Share[i] = float(Point - double(One));
		}
		for (TArray<float>* Each : { &Out, &OutGoes, &Stirred })
		{
			for (int32 r = 0; r < Rows; ++r)
			{
				const float* const Was = Each->GetData() + r * Round;
				float* const Is = Scratch.GetData() + r * Round;
				for (int32 i = 0; i < Round; ++i)
				{
					const float A = Was[From[i]], B = Was[From[i] + 1 < Round ? From[i] + 1 : 0];
					Is[i] = A + (B - A) * Share[i];
				}
			}
			Swap(*Each, Scratch);
		}
	}
	Toward = NewToward;
	Closer = InCloser;
	Angles.SetNumUninitialized(Round);
	Cosines.SetNumUninitialized(Round);
	Sines.SetNumUninitialized(Round);
	Spans.SetNumUninitialized(Round);
	for (int32 i = 0; i < Round; ++i)
	{
		const double Angle = AngleOf(double(i));
		Angles[i] = float(Angle);
		Cosines[i] = float(FMath::Cos(Angle));
		Sines[i] = float(FMath::Sin(Angle));
		// (the derivative of the angle by the point)
		const double Half = UE_DOUBLE_PI * double(i) / double(Round), C = FMath::Cos(Half), S = FMath::Sin(Half);
		Spans[i] = float(UE_DOUBLE_TWO_PI / double(Round) * Closer / (Closer * Closer * C * C + S * S));
	}
	// The functions about the axis, those left out that the points there are too far apart for
	Crosswise.SetNumUninitialized(Turns * Round);
	TArray<float> C, S;
	C.Init(1.f, Round);
	S.Init(0.f, Round);
	for (int32 i = 0; i < Round; ++i)
	{
		Crosswise[i] = 1.f;
	}
	for (int32 m = 1; 2 * m <= Turns - 1; ++m)
	{
		float* const Cos = Crosswise.GetData() + (2 * m - 1) * Round;
		float* const Sin = Crosswise.GetData() + 2 * m * Round;
		for (int32 i = 0; i < Round; ++i)
		{
			const float NewC = C[i] * Cosines[i] - S[i] * Sines[i];
			S[i] = S[i] * Cosines[i] + C[i] * Sines[i];
			C[i] = NewC;
			const float Wide = float(m) * Spans[i] / float(SpansSeen);
			const float Seen = FMath::Exp(-FMath::Square(FMath::Square(Wide)));
			Cos[i] = C[i] * Seen;
			Sin[i] = S[i] * Seen;
		}
	}
	Compact.Reset();
	WaveEvery = 0;
}

void FSomaPillarSheet::Learns(const FHow& How)
{
	if (bLearnt && How == Now)
	{
		return;
	}
	Now = How;
	bLearnt = true;
	const double R = Shape.Radius;
	const int32 Most = (Turns - 1) / 2;
	TArray<double> Ratios;
	Ratios.SetNumUninitialized(Most + 1);
	Swells.Reset();
	double Sum = 0.0;
	for (int32 n = 0; n < Halves; ++n)
	{
		const double K = UE_DOUBLE_PI * double(n) / Long, X = K * R;
		// I(m + 1) / I(m), by their continued fraction from far up downwards
		double Of = 0.0;
		for (int32 m = Most + 24 + int32(X); m >= 0; --m)
		{
			Of = X > 0.0 ? 1.0 / (2.0 * double(m + 1) / X + Of) : 0.0;
			if (m <= Most)
			{
				Ratios[m] = Of;
			}
		}
		for (int32 t = 0; t < Turns; ++t)
		{
			const int32 j = n * Turns + t;
			if (j == 0)
			{
				Step[0][j] = Step[1][j] = Step[2][j] = Step[3][j] = 0.f;
				continue;
			}
			const double M = double((t + 1) / 2);
			const double Feels = K * Ratios[(t + 1) / 2] + M / R;
			const double Beat2 = FMath::Max((How.Pulls + How.Skin * (K * K + (M * M - 1.0) / (R * R))) * Feels, 0.25);
			const double Number = double(Numbers[j]);
			const double Damps = 2.0 * How.Thick * Number * Number + How.Calms;
			// x'' + 2 Damps x' + Beat2 x = 0, over one step
			const double Rest = Beat2 - Damps * Damps, Keeps = FMath::Exp(-Damps * StepOf);
			double C, S;
			if (Rest > 1.e-6)
			{
				const double Q = FMath::Sqrt(Rest);
				C = FMath::Cos(Q * StepOf) * Keeps;
				S = FMath::Sin(Q * StepOf) / Q * Keeps;
			}
			else
			{
				const double Q = FMath::Sqrt(FMath::Max(-Rest, 1.e-6)), Up = FMath::Exp((Q - Damps) * StepOf), Down = FMath::Exp((-Q - Damps) * StepOf);
				C = 0.5 * (Up + Down);
				S = 0.5 * (Up - Down) / Q;
			}
			Step[0][j] = float(C + Damps * S);
			Step[1][j] = float(S);
			Step[2][j] = float(-Beat2 * S);
			Step[3][j] = float(C - Damps * S);
			const double Off = FMath::Loge(Number * SwellLong / UE_DOUBLE_TWO_PI) / SwellWide, Share = FMath::Exp(-Off * Off);
			if (How.Swell > 0.0 && Share > SwellFrom)
			{
				Sum += Share * (n > 0 ? 0.5 : 1.0) * (t > 0 ? 0.5 : 1.0);
				FSwell& One = Swells.AddDefaulted_GetRef();
				One.Mode = j;
				One.High = float(Share);
				One.Beat = float(FMath::Sqrt(Beat2));
				One.Kick = float(FMath::Sqrt(4.0 * Damps * StepOf));
			}
		}
	}
	for (FSwell& One : Swells)
	{
		// (kicks of the variance q in a second hold a mode at the mean square height q / (4 Damps Beat2))
		One.High = float(How.Swell * FMath::Sqrt(double(One.High) / FMath::Max(Sum, 1.e-9)));
		One.Kick *= One.Beat * One.High;
	}
}

void FSomaPillarSheet::Limits(double Shortest, int32& OutHalf, int32& OutTurn) const
{
	const double K = UE_DOUBLE_TWO_PI / FMath::Max(Shortest, 0.1);
	OutHalf = FMath::Clamp(FMath::CeilToInt32(K * Long / UE_DOUBLE_PI) + 1, 1, Halves);
	OutTurn = FMath::Clamp(2 * FMath::CeilToInt32(K * Shape.Radius) + 1, 1, Turns);
}

void FSomaPillarSheet::Crosses(double Angle, float* C, float* D) const
{
	const float One = float(FMath::Cos(Angle)), Two = float(FMath::Sin(Angle));
	float Cos = 1.f, Sin = 0.f;
	C[0] = 1.f;
	D[0] = 0.f;
	for (int32 m = 1; 2 * m < Turns; ++m)
	{
		const float Next = Cos * One - Sin * Two;
		Sin = Sin * One + Cos * Two;
		Cos = Next;
		C[2 * m - 1] = Cos;
		C[2 * m] = Sin;
		D[2 * m - 1] = -float(m) * Sin;
		D[2 * m] = float(m) * Cos;
	}
}

FSomaPillarSheet::FOn FSomaPillarSheet::FindsOn(const FVector& P) const
{
	FOn On;
	const double Flat = FMath::Sqrt(P.X * P.X + P.Y * P.Y);
	On.Angle = Flat > 1.e-6 ? FMath::Atan2(P.Y, P.X) : Toward;
	On.Point = PointOf(On.Angle);
	const double C = FMath::Cos(On.Angle), S = FMath::Sin(On.Angle);
	const double Side = Profile[FirstDome].High;
	if (P.Z <= Side || FirstDome >= Rows - 1)
	{
		const double Bottom = Profile[0].High;
		On.Row = FMath::Clamp((P.Z - Bottom) / FMath::Max(Side - Bottom, 1.e-6), 0.0, 1.0) * double(FirstDome);
		On.Dist = Flat;
		On.Out = FVector(C, S, 0.0);
		return On;
	}
	// On the rounded top: the row whose direction from the axis goes through it
	const auto Beside = [this, Flat, &P](int32 r) { return Profile[r].OutR * (P.Z - Profile[r].From) - Profile[r].OutZ * Flat; };
	int32 Low = FirstDome, High = Rows - 1;
	while (High - Low > 1)
	{
		const int32 Mid = (Low + High) / 2;
		(Beside(Mid) > 0.0 ? Low : High) = Mid;
	}
	const double A = Beside(Low), B = Beside(High), Share = FMath::Clamp(A / FMath::Max(A - B, 1.e-9), 0.0, 1.0);
	const FRow& One = Profile[Low];
	const FRow& Two = Profile[High];
	double R = FMath::Lerp(One.OutR, Two.OutR, Share), Z = FMath::Lerp(One.OutZ, Two.OutZ, Share);
	const double Length = FMath::Sqrt(R * R + Z * Z);
	R /= Length;
	Z /= Length;
	On.Row = double(Low) + Share;
	On.Dist = R * Flat + Z * (P.Z - FMath::Lerp(One.From, Two.From, Share));
	On.Out = FVector(R * C, R * S, Z);
	return On;
}

float FSomaPillarSheet::Shown(int32 Row, int32 Point) const
{
	const int32 At = Row * Round + Point;
	// (a wave is never so deep that it would come near the axis)
	const float W = Wave[At], Most = 0.55f * float(Shape.Radius);
	const float Waves = W / FMath::Sqrt(1.f + FMath::Square(W / Most));
	const float Is = Out[At] + Waves + float(Fuller);
	const float Thin = float((1.0 - FMath::Sqrt(Filled)) * Profile[Row].Off);
	return (bSolid ? FMath::Max(Is, Solid[At]) : Is) - Thin;
}

double FSomaPillarSheet::OffFrom(const FVector& P, FVector* OutWay) const
{
	if (!IsLaid())
	{
		return UE_BIG_NUMBER;
	}
	const FOn On = FindsOn(P);
	const int32 Every = FMath::Max(WaveEvery, 1);
	const int32 R = FMath::Clamp(FMath::RoundToInt32(On.Row / Every) * Every, 0, Rows - 1), R0 = FMath::Max(R - Every, 0), R1 = FMath::Min(R + Every, Rows - 1);
	const int32 I = (FMath::RoundToInt32(On.Point / Every) * Every) % Round, I0 = (I + Round - Every) % Round, I1 = (I + Every) % Round;
	const double Is = double(Shown(R, I));
	const double Off = FMath::Lerp(Profile[FMath::FloorToInt32(On.Row)].Off, Profile[FMath::Min(FMath::FloorToInt32(On.Row) + 1, Rows - 1)].Off, On.Row - FMath::FloorToDouble(On.Row));
	const double Gap = On.Dist - Off - Is;
	// (measured square to the surface, where that is steep)
	const double Up = double(Shown(R1, I) - Shown(R0, I)) / FMath::Max(Profile[R1].Far - Profile[R0].Far, 0.1);
	const double Wide = FMath::Max(Off + Is, 1.0);
	const double Round2 = double(Shown(R, I1) - Shown(R, I0)) / (2.0 * double(Every) * double(Spans[I]) * Wide);
	const double Steep = 1.0 / FMath::Sqrt(1.0 + Up * Up + Round2 * Round2);
	if (OutWay)
	{
		const FVector About(-FMath::Sin(On.Angle), FMath::Cos(On.Angle), 0.0), Along = On.Out ^ About;
		*OutWay = ((On.Out - Along * Up - About * Round2) * Steep).GetSafeNormal(1.e-8, On.Out);
	}
	const double Over = FMath::Max(-P.Z - PillarBelow, Profile[Rows - 1].OutZ < 0.5 ? P.Z - Profile[Rows - 1].High : -UE_BIG_NUMBER);
	// (the flank of an arm is as steep as can be, and off that the slope says next to nothing: beyond an arm's tip, half a metre was a hand's breadth)
	return FMath::Max(bOut && Gap > 0.0 && Steep < OffSteep ? FMath::Min(Gap, NearestOf(P, Gap * Steep)) : Gap * Steep, Over);
}

double FSomaPillarSheet::NearestOf(const FVector& P, double Else) const
{
	const FOn On = FindsOn(P);
	const int32 Down = FMath::CeilToInt32(OffWithin / Between), Row = FMath::RoundToInt32(On.Row);
	const int32 At = FMath::RoundToInt32(On.Point), Beside = FMath::Min(FMath::CeilToInt32(OffWithin / FMath::Max(Spans[(At % Round + Round) % Round] * FMath::Max(On.Dist, 1.0), 0.1)), Round / 2);
	const auto Place = [this](int32 r, int32 i)
	{
		const FRow& Is = Profile[r];
		const double Out2 = Is.Off + double(Shown(r, i));
		return FVector(Is.OutR * Out2 * double(Cosines[i]), Is.OutR * Out2 * double(Sines[i]), Is.From + Is.OutZ * Out2);
	};
	double Least = FMath::Square(FMath::Max(OffWithin, Else));
	for (int32 r = FMath::Max(Row - Down, 0); r <= FMath::Min(Row + Down, Rows - 1); ++r)
	{
		FVector Before = Place(r, ((At - Beside) % Round + Round) % Round);
		for (int32 k = 1 - Beside; k <= Beside; ++k)
		{
			// (from point to point: a flank lies between two of them)
			const FVector Next = Place(r, ((At + k) % Round + Round) % Round);
			Least = FMath::Min(Least, FMath::PointDistToSegmentSquared(P, Before, Next));
			Before = Next;
		}
	}
	return FMath::Sqrt(Least);
}

void FSomaPillarSheet::Stirs(double Row, double Point, double Over, float Up)
{
	const int32 Down = FMath::Max(FMath::CeilToInt32(Over / Between), 1);
	const int32 Middle = FMath::RoundToInt32(Row), At = FMath::RoundToInt32(Point);
	const double Wide = double(Spans[(At % Round + Round) % Round]) * FMath::Max(Profile[FMath::Clamp(Middle, 0, Rows - 1)].Wide, 1.0);
	const int32 Beside = FMath::Clamp(FMath::CeilToInt32(Over / FMath::Max(Wide, 0.1)), 1, Round / 2);
	for (int32 r = FMath::Max(Middle - Down, 0); r <= FMath::Min(Middle + Down, Rows - 1); ++r)
	{
		for (int32 k = -Beside; k <= Beside; ++k)
		{
			const double Far2 = FMath::Square(double(r - Middle) * Between / Over) + FMath::Square(double(k) * Wide / Over);
			if (Far2 < 1.0)
			{
				float& Is = Stirred[r * Round + ((At + k) % Round + Round) % Round];
				Is = FMath::Min(Is + Up * float(1.0 - Far2), 1.f);
			}
		}
	}
	MostStirred = FMath::Max(MostStirred, Up);
}

void FSomaPillarSheet::Strikes(const FVector& At, double Pace, double Height, double Over)
{
	if (!IsLaid())
	{
		return;
	}
	const FOn On = FindsOn(At);
	Over = FMath::Max(Over, Between);
	int32 Half, Turn;
	Limits(UE_DOUBLE_TWO_PI * Over / 2.6, Half, Turn);
	float C[64], D[64];
	Crosses(On.Angle, C, D);
	const float* const Fade = Fades.GetData() + FMath::RoundToInt32(On.Row) * Turns;
	const double Far = Profile[FMath::RoundToInt32(On.Row)].Far, Volume = UE_DOUBLE_TWO_PI * Over * Over;
	for (int32 n = 0; n < Half; ++n)
	{
		const float Along = float(FMath::Cos(UE_DOUBLE_PI * double(n) / Long * Far) * Volume);
		for (int32 t = 0; t < Turn; ++t)
		{
			const int32 j = n * Turns + t;
			const float By = j > 0 ? Along * C[t] * Fade[t] * Norms[j] * FMath::Exp(-0.5f * FMath::Square(Numbers[j] * float(Over))) : 0.f;
			Goes[j] += By * float(Pace);
			Much[j] += By * float(Height);
		}
	}
	Quiet = 0.0;
	WaveEvery = 0;
}

void FSomaPillarSheet::Foams(const FVector& At, double Over, double Up)
{
	if (IsLaid())
	{
		const FOn On = FindsOn(At);
		Stirs(On.Row, On.Point, Over, float(Up));
	}
}

void FSomaPillarSheet::Takes(const FVector& At, const FVector& Going, double Volume)
{
	const FOn On = FindsOn(At);
	Stirs(On.Row, On.Point, 5.0, 0.16f);
	const double In = -(Going | On.Out);
	if (In > 40.0)
	{
		Strikes(At, -FMath::Min(6.0 * Volume * In / (UE_DOUBLE_TWO_PI * FMath::Cube(5.0)), 70.0), 0.0, 5.0);
	}
}

void FSomaPillarSheet::Projects(const TArray<float>& From, double Over, TArray<float>& Into)
{
	int32 Half, Turn;
	Limits(UE_DOUBLE_TWO_PI * Over / 2.6, Half, Turn);
	Modes.Init(0.f, Half * Turn);
	float Sum[64];
	const float High = float(Long / double(Rows - 1));
	for (int32 r = 0; r < Rows; ++r)
	{
		const float* const Has = From.GetData() + r * Round;
		float Any = 0.f;
		for (int32 i = 0; i < Round; ++i)
		{
			Any += FMath::Abs(Has[i]);
		}
		if (Any < 1.e-3f)
		{
			continue;
		}
		const float* const Fade = Fades.GetData() + r * Turns;
		const float Wide = float(FMath::Min(Profile[r].Wide, Shape.Radius)) * High * (r == 0 || r == Rows - 1 ? 0.5f : 1.f);
		for (int32 t = 0; t < Turn; ++t)
		{
			const float* const About = Crosswise.GetData() + t * Round;
			float Is = 0.f;
			for (int32 i = 0; i < Round; ++i)
			{
				Is += Has[i] * About[i] * Spans[i];
			}
			Sum[t] = Is * Fade[t] * Wide;
		}
		for (int32 n = 0; n < Half; ++n)
		{
			const float Along = Lengthwise[n * Rows + r];
			float* const To = Modes.GetData() + n * Turn;
			for (int32 t = 0; t < Turn; ++t)
			{
				To[t] += Along * Sum[t];
			}
		}
	}
	for (int32 n = 0; n < Half; ++n)
	{
		for (int32 t = n > 0 ? 0 : 1; t < Turn; ++t)
		{
			const int32 j = n * Turns + t;
			Into[j] += Modes[n * Turn + t] * Norms[j] * FMath::Exp(-0.5f * FMath::Square(Numbers[j] * float(Over)));
		}
	}
}

void FSomaPillarSheet::Meets(double Seconds, TConstArrayView<FRod> Rods)
{
	double Inside = 0.0;
	float C[64], D[64], L[64], LD[64];
	for (int32 Which = 0; Which < Rods.Num(); ++Which)
	{
		const FRod& Rod = Rods[Which];
		if (Rod.bGhost)
		{
			continue;
		}
		const double WideB = Rod.RadiusB < 0.0 ? Rod.Radius : Rod.RadiusB, Least = FMath::Max(FMath::Min(Rod.Radius, WideB), 1.0);
		const FVector Along = Rod.B - Rod.A;
		const double Length = Along.Size();
		const FVector Way = Along.GetSafeNormal(1.e-6, FVector::UpVector);
		const int32 Many = FMath::Clamp(FMath::CeilToInt32(Length / (1.5 * Least)), 1, 8);
		FTouch Touch;
		for (int32 k = 0; k < Many; ++k)
		{
			const double Share = (double(k) + 0.5) / double(Many), Wide = FMath::Lerp(Rod.Radius, WideB, Share);
			const FVector P = Rod.A + Along * Share, Going = Rod.GoesA + (Rod.GoesB - Rod.GoesA) * Share;
			// (cheaply first: nowhere near it)
			if (P.Z < -Wide - PillarBelow || P.Z > Shape.High + MostOut + Wide || FMath::Sqrt(P.X * P.X + P.Y * P.Y) > Shape.Radius + Shape.Foot + MostOut + Wide + 30.0)
			{
				continue;
			}
			const FOn On = FindsOn(P);
			const int32 R = FMath::RoundToInt32(On.Row), I = FMath::RoundToInt32(On.Point) % Round, At = R * Round + I;
			const double Off = Profile[R].Off, Reach = double(Out[At]);
			const double Deep = Off + Reach + double(Wave[At]) - On.Dist;
			if (Deep < -Wide)
			{
				continue;
			}
			const double Piece = Length / double(Many) + 4.0 / 3.0 * Wide / double(Many), Volume = UE_DOUBLE_PI * Wide * Wide * Piece;
			const double Wetted = double(Smooth(float((Deep + Wide) / (2.0 * Wide))));
			Inside += Volume * Wetted;
			if (Deep + Wide > Touch.Deep)
			{
				Touch.Rod = Which;
				Touch.At = P;
				Touch.Goes = Going;
				Touch.Out = On.Out;
				Touch.Deep = Deep + Wide;
			}
			const FVector About(-FMath::Sin(On.Angle), FMath::Cos(On.Angle), 0.0), Up = On.Out ^ About;
			const double Fast = Going.Size();
			if (Fast < 4.0)
			{
				continue;
			}
			Quiet = 0.0;
			// Liquid struck out where it goes through the surface. (What is under it by more than that, and moves there, only swells it.)
			if (Deep > -Wide && Deep < 0.4 * Wide)
			{
				const float Hard = Smooth(float((Fast - 90.0) / 260.0));
				Stirs(On.Row, On.Point, 1.6 * Wide + 3.0, FMath::Min(float(Fast * Seconds) * 0.05f, 0.5f) * (0.3f + Hard) * FrothyAtRods);
				if (Hard > 0.f)
				{
					FThrown& One = Thrown.AddDefaulted_GetRef();
					One.At = P;
					One.Along = Way;
					One.Wide = FMath::Max(0.5 * Piece, 0.6 * Wide);
					One.Much = 0.035 * double(Hard) * 2.0 * Wide * Piece * Fast * Seconds;
					One.Stirred = 0.55 * Fast;
					One.Rod = Which;
					One.RodAt = P;
					One.RodAlong = Way;
					One.RodRadius = Wide;
					One.RodGoes = Going;
				}
			}
			// The flow round it, as that of a dipole under a surface that gives way: what is ahead of it rises, what is behind it sinks. (Under what stretches out of the column its waves don't show.)
			const double Under = FMath::Clamp(Deep + Reach, 0.6 * Wide, Depths[DepthsNum - 1]);
			int32 Bin = 0;
			while (Bin + 1 < DepthsNum && Under > FMath::Sqrt(Depths[Bin] * Depths[Bin + 1]))
			{
				++Bin;
			}
			int32 Half, Turn;
			Limits(UE_DOUBLE_TWO_PI * Depths[Bin] / 3.0, Half, Turn);
			Crosses(On.Angle, C, D);
			const double Far = FMath::Lerp(Profile[FMath::FloorToInt32(On.Row)].Far, Profile[FMath::Min(FMath::FloorToInt32(On.Row) + 1, Rows - 1)].Far, On.Row - FMath::FloorToDouble(On.Row));
			const double Turned = UE_DOUBLE_PI / Long * Far;
			for (int32 n = 0; n < Half; ++n)
			{
				L[n] = float(FMath::Cos(Turned * double(n)));
				LD[n] = float(-UE_DOUBLE_PI * double(n) / Long * FMath::Sin(Turned * double(n)));
			}
			const float* const Fade = Fades.GetData() + R * Turns;
			// (never more than what goes its own radius at once)
			const double Strong = 0.75 * Volume / UE_DOUBLE_PI * Wetted * FMath::Min(Seconds, Wide / Fast);
			const float Out3 = float(Strong * (Going | On.Out)), Up3 = float(Strong * (Going | Up)), About3 = float(Strong * (Going | About) / FMath::Max(On.Dist, 0.3 * Shape.Radius));
			const float* const Lift = Lifts.GetData() + Bin * Halves * Turns;
			const float* const Shove = Shoves.GetData() + Bin * Halves * Turns;
			for (int32 n = 0; n < Half; ++n)
			{
				float* const To = Much.GetData() + n * Turns;
				const float* const A = Lift + n * Turns;
				const float* const B = Shove + n * Turns;
				const float Outs = Out3 * L[n], Ups = Up3 * LD[n], Abouts = About3 * L[n];
				for (int32 t = 0; t < Turn; ++t)
				{
					To[t] += Fade[t] * (Outs * A[t] * C[t] + B[t] * (Ups * C[t] + Abouts * D[t]));
				}
			}
		}
		if (Touch.Rod != INDEX_NONE)
		{
			Touches.Add(Touch);
		}
	}
	// What is in it takes room
	const double Want = Inside / (UE_DOUBLE_TWO_PI * Shape.Radius * Long);
	Fuller += (Want - Fuller) * (1.0 - FMath::Exp(-Seconds / 0.35));
}

void FSomaPillarSheet::Covers(const FVector& At, double Wide, double Beyond, double Share, TArray<float>& Into)
{
	const double Most = Wide * Beyond, Flat = FMath::Sqrt(At.X * At.X + At.Y * At.Y), Angle = Flat > 1.e-6 ? FMath::Atan2(At.Y, At.X) : 0.0;
	const float CosA = float(FMath::Cos(Angle)), SinA = float(FMath::Sin(Angle));
	for (int32 r = 0; r < Rows; ++r)
	{
		const FRow& Row = Profile[r];
		const double Z = At.Z - Row.From, Straight = Row.OutZ * Z, Side = Row.OutR * Flat, Far2 = Flat * Flat + Z * Z;
		const double Best = Side + Straight;
		if (Best + Most <= Row.Off || Far2 - Best * Best > Most * Most)
		{
			continue;
		}
		// How far to both sides it is met, about the axis
		double Turn = UE_DOUBLE_PI;
		if (Far2 > Most * Most && Side > 1.e-3)
		{
			const double Least = (FMath::Sqrt(Far2 - Most * Most) - Straight) / Side;
			Turn = Least >= 1.0 ? 0.0 : Least <= -1.0 ? UE_DOUBLE_PI : FMath::Acos(Least);
		}
		int32 First = 0, Many = Round;
		if (Turn < 0.95 * UE_DOUBLE_PI)
		{
			const double From = PointOf(Angle - Turn), To = PointOf(Angle + Turn);
			First = FMath::FloorToInt32(From);
			Many = FMath::CeilToInt32(To) - First;
			Many = FMath::Min(Many < 0 ? Many + Round : Many, Round - 1) + 1;
		}
		float* const Is = Into.GetData() + r * Round;
		const float Wide2 = float(Wide * Wide), Most2 = float(Most * Most), Far2F = float(Far2), OffF = float(Row.Off), SideF = float(Side), StraightF = float(Straight), ShareF = float(Share);
		for (int32 k = 0; k < Many; ++k)
		{
			const int32 i = (First + k) % Round;
			const float To = SideF * (Cosines[i] * CosA + Sines[i] * SinA) + StraightF;
			const float Off2 = Far2F - To * To;
			if (To <= 0.f || Off2 >= Most2)
			{
				continue;
			}
			float High;
			if (Off2 < Wide2)
			{
				High = To + FMath::Sqrt(Wide2 - FMath::Max(Off2, 0.f)) - OffF;
			}
			else
			{
				const float Down = (FMath::Sqrt(Off2) - float(Wide)) / float(Most - Wide);
				High = (To - OffF) * FMath::Square(1.f - Down) * (1.f + 2.f * Down);
			}
			Is[i] = FMath::Max(Is[i], High * ShareF);
		}
	}
}

void FSomaPillarSheet::Blurs(TArray<float>& Is, float Share)
{
	const float Side = 0.25f * Share, Mid = 1.f - 2.f * Side;
	for (int32 r = 0; r < Rows; ++r)
	{
		const float* const Has = Is.GetData() + r * Round;
		float* const To = Scratch.GetData() + r * Round;
		To[0] = Mid * Has[0] + Side * (Has[Round - 1] + Has[1]);
		To[Round - 1] = Mid * Has[Round - 1] + Side * (Has[Round - 2] + Has[0]);
		for (int32 i = 1; i + 1 < Round; ++i)
		{
			To[i] = Mid * Has[i] + Side * (Has[i - 1] + Has[i + 1]);
		}
	}
	for (int32 r = 0; r < Rows; ++r)
	{
		const float* const Has = Scratch.GetData() + r * Round;
		const float* const Low = Scratch.GetData() + FMath::Max(r - 1, 0) * Round;
		const float* const High = Scratch.GetData() + FMath::Min(r + 1, Rows - 1) * Round;
		float* const To = Is.GetData() + r * Round;
		for (int32 i = 0; i < Round; ++i)
		{
			To[i] = Mid * Has[i] + Side * (Low[i] + High[i]);
		}
	}
}

void FSomaPillarSheet::Reaches(double Seconds, TConstArrayView<FRod> Rods, const FHow& How)
{
	const int32 Points = Rows * Round;
	bool bWants = false, bWasSolid = bSolid;
	bSolid = false;
	for (const FRod& Rod : Rods)
	{
		if (!(Rod.Held > 0.01))
		{
			continue;
		}
		if (!bWants)
		{
			FMemory::Memzero(Wants.GetData(), sizeof(float) * size_t(Points));
			bWants = true;
		}
		const double WideB = Rod.RadiusB < 0.0 ? Rod.Radius : Rod.RadiusB, Least = FMath::Max(FMath::Min(Rod.Radius, WideB), 2.0);
		const FVector Along = Rod.B - Rod.A;
		const int32 Many = FMath::Clamp(FMath::CeilToInt32(Along.Size() / (0.7 * Least)) + 1, 1, 24);
		const float Firm = Rod.bGhost ? 0.f : Smooth(float(Rod.Held) * 2.f - 1.f);
		if (Firm > 0.f && !bSolid)
		{
			FMemory::Memzero(Solid.GetData(), sizeof(float) * size_t(Points));
			bSolid = true;
		}
		for (int32 k = 0; k < Many; ++k)
		{
			const double Share = Many > 1 ? double(k) / double(Many - 1) : 0.0, Wide = FMath::Lerp(Rod.Radius, WideB, Share);
			const FVector P = Rod.A + Along * Share;
			double Lies = 1.0;
			if (Rod.OutTo > 0.0)
			{
				const FOn On = FindsOn(P);
				const int32 Row = FMath::FloorToInt32(On.Row);
				const double Off = On.Dist - FMath::Lerp(Profile[Row].Off, Profile[FMath::Min(Row + 1, Rows - 1)].Off, On.Row - double(Row));
				Lies = 1.0 - double(Smooth(float(Off / Rod.OutTo)));
				if (Lies < 0.01)
				{
					continue;
				}
			}
			Covers(P, Wide + ReachOver, ReachBeyond, Rod.Held * Lies, Wants);
			if (Firm > 0.f && Lies > 0.5)
			{
				Covers(P, Wide + 0.6 * ReachOver, 1.0001, double(Firm) * (2.0 * Lies - 1.0), Solid);
			}
		}
	}
	if (!bWants && !bOut)
	{
		if (bWasSolid)
		{
			FMemory::Memzero(Solid.GetData(), sizeof(float) * size_t(Points));
		}
		MostOut = 0.0;
		return;
	}
	if (bWants)
	{
		Blurs(Wants, 1.f);
	}
	Quiet = 0.0;
	const float Dt = float(Seconds), Quick = float(ReachQuick) * Dt, Fast = float(ReachFast), Pull = float(How.Pulls) * Dt;
	const float Eases = 1.f / 0.035f;
	bool bLands = false;
	MostOut = 0.0;
	float High = 0.f;
	for (int32 r = 0; r < Rows; ++r)
	{
		const float Off = float(Profile[r].Off), Deep = float(Profile[r].Wide * (Long / double(Rows - 1)));
		for (int32 i = 0; i < Round; ++i)
		{
			const int32 At = r * Round + i;
			const float Want = !bWants ? 0.f : bSolid ? FMath::Max(Wants[At], Solid[At]) : Wants[At];
			const float Was = Out[At];
			Field[At] = 0.f;
			Lands[At] = 0.f;
			if (Was <= 0.f && Want <= 0.f)
			{
				OutGoes[At] = 0.f;
				continue;
			}
			float Is = Was, Pace = OutGoes[At];
			if (Want > Is)
			{
				// It is drawn out
				const float Aims = FMath::Min((Want - Is) * Eases, Fast);
				Pace += FMath::Clamp(Aims - Pace, -Quick, Quick);
				Is += FMath::Max(Pace, 0.f) * Dt;
				if (Is >= Want)
				{
					// (what drew it out has it there: it comes to a stop, and flies no further)
					Is = Want;
					Pace = FMath::Min(Pace, float(ReachStops));
				}
				if (Is > Was)
				{
					Stirred[At] = FMath::Min(Stirred[At] + (Is - Was) * 0.012f * Frothy, 0.55f);
				}
			}
			else
			{
				// It falls back
				Pace = FMath::Max(FMath::Min(Pace, float(ReachStops)) - Pull, -Fast);
				Is += Pace * Dt;
				if (Is < Want)
				{
					Is = Want;
					Pace = FMath::Max(Pace, -60.f);
				}
				Stirred[At] = FMath::Min(Stirred[At] - Pace * Dt * 0.008f * Frothy, 0.8f);
			}
			if (Is <= 0.f)
			{
				Is = 0.f;
				if (Pace < 0.f)
				{
					Lands[At] = float(ReachLands) * Pace;
					bLands = true;
					// Some of it leaps off the surface again: one place in so many tells of its neighbours too
					if ((i & 3) == 2 && (r & 3) == 2 && Pace < -110.f)
					{
						FThrown& One = Thrown.AddDefaulted_GetRef();
						const FRow& Row = Profile[r];
						const FVector Way(Row.OutR * double(Cosines[i]), Row.OutR * double(Sines[i]), Row.OutZ);
						One.At = FVector(0.0, 0.0, Row.From) + Way * (Row.Off + 1.0);
						One.Along = Way;
						One.Wide = 6.0;
						One.Goes = Way * (-0.35 * double(Pace));
						One.Much = 16.0 * double(Deep * Spans[i]) * 0.006 * double(-Pace - 60.f);
						One.Stirred = 0.7 * double(-Pace);
					}
				}
				Pace = 0.f;
			}
			Out[At] = Is;
			OutGoes[At] = Pace;
			High = FMath::Max(High, Is);
			Field[At] = float(-ReachTakes) * (Is - Was) * (1.f + 0.5f * (Is + Was) / Off);
		}
	}
	MostStirred = FMath::Max(MostStirred, 0.3f);
	if (Rows - 1 > FirstDome)
	{
		// (the pole is one place)
		float Mean = 0.f, Pace = 0.f;
		for (int32 i = 0; i < Round; ++i)
		{
			Mean += Out[(Rows - 1) * Round + i];
			Pace += OutGoes[(Rows - 1) * Round + i];
		}
		for (int32 i = 0; i < Round; ++i)
		{
			Out[(Rows - 1) * Round + i] = Mean / float(Round);
			OutGoes[(Rows - 1) * Round + i] = Pace / float(Round);
		}
	}
	// (it rounds itself off)
	const float Rounds = FMath::Min(Dt * 14.f, 0.6f);
	Blurs(Out, Rounds);
	Blurs(OutGoes, Rounds);
	Projects(Field, 0.44 * Shape.Radius, Much);
	if (bLands)
	{
		Projects(Lands, 0.24 * Shape.Radius, Goes);
	}
	MostOut = double(High);
	bOut = MostOut > 0.05;
	if (!bOut)
	{
		FMemory::Memzero(Out.GetData(), sizeof(float) * size_t(Points));
		FMemory::Memzero(OutGoes.GetData(), sizeof(float) * size_t(Points));
		MostOut = 0.0;
	}
}

void FSomaPillarSheet::Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, TFunctionRef<double()> Chance)
{
	Thrown.Reset();
	Touches.Reset();
	if (!IsLaid() || !(Seconds > 0.0))
	{
		return;
	}
	Seconds = FMath::Min(Seconds, 0.1);
	Learns(How);
	const auto Any = [this]
	{
		// (Xorshift; two evenly spread numbers added up, of the variance 1)
		float Sum = -1.f;
		for (int32 k = 0; k < 2; ++k)
		{
			Seed ^= Seed << 13;
			Seed ^= Seed >> 17;
			Seed ^= Seed << 5;
			Sum += float(Seed >> 8) * (1.f / 16777216.f);
		}
		return Sum * 2.4494897f;
	};
	if (!bSwells)
	{
		bSwells = true;
		Seed = uint32(Chance() * 4294967000.0) | 1u;
		for (const FSwell& One : Swells)
		{
			Much[One.Mode] += One.High * Any();
			Goes[One.Mode] += One.High * One.Beat * Any();
		}
	}
	Clock += Seconds;
	Quiet += Seconds;
	if (WaveEvery != 1 && Rods.Num() > 0)
	{
		Waves(WaveEvery > 0 ? WaveEvery : 2);
	}
	Meets(Seconds, Rods);
	Reaches(Seconds, Rods, How);

	Owed += Seconds;
	int32 Many = FMath::FloorToInt32(Owed / StepOf);
	Owed -= double(Many) * StepOf;
	Many = FMath::Min(Many, StepsMost);
	const int32 All = Halves * Turns;
	float* RESTRICT const X = Much.GetData();
	float* RESTRICT const V = Goes.GetData();
	const float* RESTRICT const S0 = Step[0].GetData();
	const float* RESTRICT const S1 = Step[1].GetData();
	const float* RESTRICT const S2 = Step[2].GetData();
	const float* RESTRICT const S3 = Step[3].GetData();
	for (int32 k = 0; k < Many; ++k)
	{
		for (int32 j = 0; j < All; ++j)
		{
			const float Is = X[j], Pace = V[j];
			X[j] = S0[j] * Is + S1[j] * Pace;
			V[j] = S2[j] * Is + S3[j] * Pace;
		}
		for (const FSwell& One : Swells)
		{
			V[One.Mode] += One.Kick * Any();
		}
	}
	// How high the waves are together, and the shortest that still count
	float Sum = 0.f, Slopes = 0.f;
	TopHalf = TopTurn = 0;
	const float* RESTRICT const K = Numbers.GetData();
	for (int32 n = 0; n < Halves; ++n)
	{
		int32 Last = -1;
		float Of = 0.f, Steep = 0.f;
		for (int32 t = 0; t < Turns; ++t)
		{
			const float Is = FMath::Abs(X[n * Turns + t]);
			const float Part = Is * Is * (t > 0 ? 0.5f : 1.f);
			Of += Part;
			Steep += Part * FMath::Square(K[n * Turns + t]);
			Last = Is > 0.012f ? t : Last;
		}
		Sum += Of * (n > 0 ? 0.5f : 1.f);
		Slopes += Steep * (n > 0 ? 0.5f : 1.f);
		if (Last >= 0)
		{
			TopHalf = n + 1;
			TopTurn = FMath::Max(TopTurn, Last + 1);
		}
	}
	TopTurn = FMath::Min(TopTurn | 1, Turns);
	const double High = FMath::Sqrt(double(Sum)), Most = WavesMost * Shape.Radius, Steep = FMath::Sqrt(double(Slopes));
	if (High > Most || Steep > SteepMost)
	{
		const float Even = float(Seconds * 7.0 * FMath::Max(High / Most - 1.0, 0.0)), Eddies = float(Seconds * 2.0 * SteepEddies * FMath::Max(Steep / SteepMost - 1.0, 0.0));
		for (int32 j = 0; j < All; ++j)
		{
			const float Of = Even + Eddies * K[j] * K[j], By = 1.f / (1.f + Of * (1.f + 0.5f * Of));
			X[j] *= By;
			V[j] *= By;
		}
	}
	WaveEvery = 0;

	if (MostStirred > 0.f)
	{
		const float Settles = float(FMath::Exp(-Seconds * 1.1));
		MostStirred = 0.f;
		for (float& Is : Stirred)
		{
			Is = Is < 0.01f ? 0.f : Is * Settles;
			MostStirred = FMath::Max(MostStirred, Is);
		}
	}
	bCalm = !bOut && !bSolid && MostStirred < 0.04f && Quiet > 2.5;
}

void FSomaPillarSheet::Waves(int32 Every)
{
	if (WaveEvery == Every)
	{
		return;
	}
	const int32 Across = Round / Every;
	const float* About = Crosswise.GetData();
	if (Every > 1)
	{
		// (every so many-th point alone, side by side)
		if (Compact.Num() != Turns * Across)
		{
			Compact.SetNumUninitialized(Turns * Across);
			for (int32 t = 0; t < Turns; ++t)
			{
				for (int32 i = 0; i < Across; ++i)
				{
					Compact[t * Across + i] = Crosswise[t * Round + i * Every];
				}
			}
		}
		About = Compact.GetData();
	}
	float Sum[64];
	TArray<float> Row;
	Row.SetNumUninitialized(Across);
	const float Ahead = float(Owed);
	for (int32 r = 0; r < Rows; r += Every)
	{
		for (int32 t = 0; t < TopTurn; ++t)
		{
			Sum[t] = 0.f;
		}
		for (int32 n = 0; n < TopHalf; ++n)
		{
			const float Along = Lengthwise[n * Rows + r];
			const float* RESTRICT const X = Much.GetData() + n * Turns;
			const float* RESTRICT const V = Goes.GetData() + n * Turns;
			for (int32 t = 0; t < TopTurn; ++t)
			{
				Sum[t] += Along * (X[t] + Ahead * V[t]);
			}
		}
		const float* const Fade = Fades.GetData() + r * Turns;
		float* RESTRICT const Is = Row.GetData();
		for (int32 i = 0; i < Across; ++i)
		{
			Is[i] = 0.f;
		}
		for (int32 t = 0; t < TopTurn; ++t)
		{
			const float Of = Sum[t] * Fade[t];
			const float* RESTRICT const Has = About + t * Across;
			for (int32 i = 0; i < Across; ++i)
			{
				Is[i] += Of * Has[i];
			}
		}
		float* const To = Wave.GetData() + r * Round;
		for (int32 i = 0; i < Across; ++i)
		{
			To[i * Every] = Is[i];
		}
	}
	WaveEvery = Every;
}

void FSomaPillarSheet::LaysMesh(FMesh& Mesh, int32 Every) const
{
	Mesh.Every = Every >= 4 ? 4 : Every >= 2 ? 2 : 1;
	Mesh.Across = Round / Mesh.Every + 1;
	Mesh.Down = (Rows - 1) / Mesh.Every + 1;
	const int32 Many = Mesh.Across * Mesh.Down;
	Mesh.Corners.SetNumUninitialized(Many);
	Mesh.Normals.SetNumUninitialized(Many);
	Mesh.Along.SetNumUninitialized(Many);
	Mesh.Places.SetNumUninitialized(Many);
	Mesh.Stirs.SetNumUninitialized(Many);
	Mesh.Outs.SetNumUninitialized(Many);
	Mesh.Triangles.Reset();
	const bool bPole = Rows - 1 > FirstDome;
	for (int32 r = 0; r + 1 < Mesh.Down; ++r)
	{
		for (int32 i = 0; i + 1 < Mesh.Across; ++i)
		{
			const int32 A = r * Mesh.Across + i, B = A + 1, C = A + Mesh.Across, D = C + 1;
			Mesh.Triangles.Append({ A, C, B });
			if (!bPole || r + 2 < Mesh.Down)
			{
				Mesh.Triangles.Append({ B, C, D });
			}
		}
	}
}

void FSomaPillarSheet::Spills(const FSpill* Is)
{
	if (Is)
	{
		Spill = *Is;
	}
	else
	{
		Spill.Reset();
	}
}

double FSomaPillarSheet::DeepAt(double Far) const
{
	const double R = Shape.Radius;
	return Spill->Deep * (1.0 - FMath::Exp(-Spill->Down / (SpillComes * R))) * 0.5 * R * R / FMath::Max(Far, R);
}

double FSomaPillarSheet::AwayOf(double High, double& OutOver, double& OutLies) const
{
	// The way past the bend, less than 0 for what still stands. The path of a point that comes down the column's side and goes out along the floor is a hyperbola of two straight lines, near enough: ln(1 + e^x) and x lie as such a curve does to its two lines.
	const double R = Shape.Radius, Past = Spill->Down - High, Bend = FMath::Max(SpillBend * R * (1.0 - FMath::Exp(-Spill->Down / (SpillComes * R))), 0.02), X = Past / Bend;
	const double Away = X > 40.0 ? Past : X < -40.0 ? 0.0 : Bend * FMath::Loge(1.0 + FMath::Exp(X));
	OutOver = Away - Past;
	OutLies = X > 40.0 ? 1.0 : X < -40.0 ? 0.0 : 1.0 / (1.0 + FMath::Exp(-X));
	return Away * (Spill->Down > 1.e-3 ? Spill->Out / Spill->Down : 1.0);
}

double FSomaPillarSheet::GetEdge(int32 Point, double& OutDeep) const
{
	double Over = 0.0, Lies = 0.0;
	OutDeep = 0.0;
	if (!Spill.IsSet() || !IsLaid())
	{
		return Shape.Radius + Shape.Foot;
	}
	const double Share = Spill->Shares.IsValidIndex(Point) ? double(Spill->Shares[Point]) : 1.0;
	double Edge = (Shape.Radius + Shape.Foot) * (1.0 + AwayOf(0.0, Over, Lies) * Share / Shape.Radius);
	Edge = Spill->Ends.IsValidIndex(Point) ? FMath::Min(Edge, double(Spill->Ends[Point])) : Edge;
	OutDeep = DeepAt(Edge);
	return Edge;
}

FVector FSomaPillarSheet::Spilt(const FRow& Row, int32 Point, double Off, double& OutDeep) const
{
	const double R = Shape.Radius, C = double(Cosines[Point]), S = double(Sines[Point]);
	const double High = FMath::Clamp(Row.High, 0.0, Shape.High), Share = Spill->Shares.IsValidIndex(Point) ? double(Spill->Shares[Point]) : 1.0;
	double Flat = Row.Wide;
	if (Shape.Dome <= 0.0)
	{
		// (it ended in something, and is open there)
		const double Gone = Smooth(float(Spill->Down / SpillClosesOver)), Cap = SpillCloses * R * Gone;
		if (const double Left = Shape.High - High; Cap > 0.1 && Left < Cap)
		{
			Flat *= FMath::Sqrt(FMath::Max(1.0 - FMath::Square(1.0 - Left / Cap), 0.0));
		}
	}
	double Over = 0.0, Lies = 0.0, OverFoot = 0.0, LiesFoot = 0.0;
	const double Away = AwayOf(High, Over, Lies), Foot = AwayOf(0.0, OverFoot, LiesFoot);
	double Far = Flat * (1.0 + Away * Share / R);
	const double Edge = (R + Shape.Foot) * (1.0 + Foot * Share / R);
	const double Deep = DeepAt(Far), Behind = FMath::Max(Edge - Far, 0.0) / (SpillEdge * Deep + SpillEdgeLeast), Lip = FMath::Min(Behind, 1.0);
	// (the head only where there is a sheet: about the axis every direction ends in one and the same corner)
	const double Head = 1.0 + SpillHead * Lies * FMath::Exp(-FMath::Square((Behind - 1.6) / 1.1)) * double(Smooth(float((Far - 0.5 * R) / (0.8 * R))));
	const double Tall = Deep * Head * FMath::Sqrt(FMath::Max(Lip * (2.0 - Lip), 0.0));
	// (waves go square to the surface: out of the column's side, and up out of the sheet, the less the shallower that is)
	const double Up = Off * (1.0 - Lies) * Row.OutZ + FMath::Max(Off * Lies * FMath::Min(Tall / (0.5 * R), 1.0), -0.75 * Tall);
	Far = FMath::Max(Far + Off * (1.0 - Lies) * Row.OutR, 0.0);
	double Z = Over + Tall + Up - Spill->Sunk;
	if (const double End = Spill->Ends.IsValidIndex(Point) ? double(Spill->Ends[Point]) : UE_BIG_NUMBER; Far > End)
	{
		// (over an edge of the floor it runs down, and against a wall it stops)
		const double Falls = Spill->Falls.IsValidIndex(Point) ? double(Spill->Falls[Point]) : 0.0, More = Far - End;
		Far = End + (Falls > 0.0 ? 2.5 * (1.0 - FMath::Exp(-More / 5.0)) : 0.0);
		Z -= Falls > 0.0 ? FMath::Min(FMath::Square(More) / (More + 12.0), Falls) : 0.0;
	}
	OutDeep = FMath::Lerp(2.0 * R * FMath::Sqrt(Filled), FMath::Max(1.4 * Tall, 0.3), double(Smooth(float(Lies))));
	return FVector(Far * C, Far * S, Z);
}

void FSomaPillarSheet::Shows(FMesh& Mesh)
{
	const int32 Every = Mesh.Every, Across = Mesh.Across, Down = Mesh.Down;
	Waves(Every);
	const bool bPole = Rows - 1 > FirstDome, bSpilt = Spill.IsSet();
	Mesh.Deeps.SetNumUninitialized(bSpilt ? Across * Down : 0);
	for (int32 d = 0; d < Down; ++d)
	{
		const int32 r = d * Every;
		const FRow& Row = Profile[r];
		const FVector From(0.0, 0.0, Row.From);
		for (int32 a = 0; a < Across; ++a)
		{
			const int32 i = a + 1 < Across ? a * Every : 0, To = d * Across + a;
			const double Off = Row.Off + double(Shown(r, i));
			Mesh.Corners[To] = From + FVector(Row.OutR * double(Cosines[i]), Row.OutR * double(Sines[i]), Row.OutZ) * Off;
			if (bSpilt)
			{
				double Deep = 0.0;
				Mesh.Corners[To] = Spilt(Row, i, Off - Row.Off, Deep);
				Mesh.Deeps[To] = float(Deep);
			}
			Mesh.Stirs[To] = Stirred[r * Round + i];
			Mesh.Outs[To] = bSolid ? FMath::Max(Out[r * Round + i], Solid[r * Round + i]) : Out[r * Round + i];
			// (round from the point opposite to the closest one, so that its seam is where the points are furthest apart)
			Mesh.Places[To] = FVector2D(Row.Far, a + 1 < Across ? double(Angles[i]) + (2 * i >= Round ? UE_DOUBLE_TWO_PI : 0.0) : double(Angles[0]) + UE_DOUBLE_TWO_PI);
		}
	}
	for (int32 d = 0; d < Down; ++d)
	{
		const int32 D0 = FMath::Max(d - 1, 0), D1 = FMath::Min(d + 1, Down - 1);
		for (int32 a = 0; a + 1 < Across; ++a)
		{
			const int32 To = d * Across + a, Left = d * Across + (a > 0 ? a - 1 : Across - 2), Right = To + 1;
			const FVector Up = Mesh.Corners[D1 * Across + a] - Mesh.Corners[D0 * Across + a];
			FVector Normal = (Mesh.Corners[Right] - Mesh.Corners[Left]) ^ Up;
			const FRow& Row = Profile[d * Every];
			const int32 i = a * Every;
			const FVector Way(Row.OutR * double(Cosines[i]), Row.OutR * double(Sines[i]), Row.OutZ);
			if (bPole && d == Down - 1)
			{
				Normal = Mesh.Normals[D0 * Across + a];
			}
			// (what has run out against a wall lies in one line there)
			Mesh.Normals[To] = Normal.GetSafeNormal(1.e-10, bSpilt ? FVector::UpVector : Way);
			Mesh.Along[To] = (Up - Mesh.Normals[To] * (Up | Mesh.Normals[To])).GetSafeNormal(1.e-10, FVector::UpVector);
		}
		if (bPole && d == Down - 1)
		{
			FVector Mean = FVector::ZeroVector;
			for (int32 a = 0; a + 1 < Across; ++a)
			{
				Mean += Mesh.Normals[d * Across + a];
			}
			Mean = Mean.GetSafeNormal(1.e-10, FVector::UpVector);
			for (int32 a = 0; a + 1 < Across; ++a)
			{
				Mesh.Normals[d * Across + a] = Mean;
			}
		}
		Mesh.Normals[d * Across + Across - 1] = Mesh.Normals[d * Across];
		Mesh.Along[d * Across + Across - 1] = Mesh.Along[d * Across];
	}
}
