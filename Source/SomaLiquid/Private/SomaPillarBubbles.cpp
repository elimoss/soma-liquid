#include "SomaPillarBubbles.h"

namespace
{
	/** The flow is stepped so often (s), with so many rounds for its pressure. */
	constexpr double BubblesFlowStep = 1.0 / 20.0;
	constexpr int32 BubblesRounds = 7;
	constexpr float BubblesOver = 1.65f;
	/** The liquid's own weight and that of the air (cm/s2), and its surface tension over its density (cm3/s2). */
	constexpr double BubblesWeight = 980.0;
	constexpr double BubblesSkin = 73.0;
	/** So quickly a bubble takes on the velocity that it is to have (s). */
	constexpr double BubblesFollow = 0.07;
	/** Never more of them than this. */
	constexpr int32 BubblesMost = 1200;

	/** A bubble's terminal velocity by its radius (cm, cm/s). */
	double BubblesRise(double Size)
	{
		const double Across = FMath::Max(2.0 * Size, 0.12);
		return FMath::Sqrt(2.14 * BubblesSkin / Across + 0.505 * BubblesWeight * Across);
	}

	/** Closer to an eye than so (cm) none is seen, and from so far on whole. */
	constexpr double BubblesGoneAt = 14.0, BubblesWholeAt = 34.0;

	/** A ball of 12 corners, or a rounder one of 42. Seen from outside its triangles go round with the clock, as Unreal wants them: the other way round it draws the inside of the far half, and a bubble looks like a white pebble. */
	struct FSomaBubbleBall
	{
		TArray<FVector> Corners;
		TArray<int32> Triangles = { 0, 5, 11, 0, 1, 5, 0, 7, 1, 0, 10, 7, 0, 11, 10, 1, 9, 5, 5, 4, 11, 11, 2, 10, 10, 6, 7, 7, 8, 1, 3, 4, 9, 3, 2, 4, 3, 6, 2, 3, 8, 6, 3, 9, 8, 4, 5, 9, 2, 11, 4, 6, 10, 2, 8, 7, 6, 9, 1, 8 };
		explicit FSomaBubbleBall(bool bRound)
		{
			const double T = (1.0 + FMath::Sqrt(5.0)) * 0.5, L = 1.0 / FMath::Sqrt(1.0 + T * T);
			const double By[12][3] = { { -1, T, 0 }, { 1, T, 0 }, { -1, -T, 0 }, { 1, -T, 0 }, { 0, -1, T }, { 0, 1, T }, { 0, -1, -T }, { 0, 1, -T }, { T, 0, -1 }, { T, 0, 1 }, { -T, 0, -1 }, { -T, 0, 1 } };
			for (const double (&Each)[3] : By)
			{
				Corners.Add(FVector(Each[0], Each[1], Each[2]) * L);
			}
			if (!bRound)
			{
				return;
			}
			// (each of its sides in four)
			const TArray<int32> Whole = MoveTemp(Triangles);
			Triangles.Reset();
			int32 Halves[12][12];
			for (int32 (&Row)[12] : Halves)
			{
				for (int32& Each : Row)
				{
					Each = INDEX_NONE;
				}
			}
			const auto Half = [this, &Halves](int32 A, int32 B)
			{
				int32& Is = Halves[FMath::Min(A, B)][FMath::Max(A, B)];
				if (Is == INDEX_NONE)
				{
					const FVector Between = (Corners[A] + Corners[B]).GetSafeNormal();
					Is = Corners.Add(Between);
				}
				return Is;
			};
			for (int32 k = 0; k < Whole.Num(); k += 3)
			{
				const int32 A = Whole[k], B = Whole[k + 1], C = Whole[k + 2], AB = Half(A, B), BC = Half(B, C), CA = Half(C, A);
				Triangles.Append({ A, AB, CA, B, BC, AB, C, CA, BC, AB, BC, CA });
			}
		}
	};
	const FSomaBubbleBall& SomaBubbleBall(bool bRound)
	{
		static const FSomaBubbleBall Plain(false), Round(true);
		return bRound ? Round : Plain;
	}
}

void FSomaPillarBubbles::Lays(const FSomaPillarSheet::FShape& Is)
{
	if (IsLaid() && Is == Shape)
	{
		return;
	}
	Shape = Is;
	const double R = FMath::Max(Shape.Radius, 5.0), High = FMath::Max(Shape.High, R);
	// (about eleven cells across, and never more than some 6000 in all)
	Wide = FMath::Max(R / 5.5, FMath::Pow(4.0 * R * R * High / 6000.0, 1.0 / 3.0));
	CellsX = CellsY = FMath::CeilToInt32(2.0 * R / Wide) + 2;
	CellsZ = FMath::CeilToInt32(High / Wide) + 2;
	Corner = FVector(-0.5 * double(CellsX) * Wide, -0.5 * double(CellsY) * Wide, -Wide);
	const int32 All = CellsX * CellsY * CellsZ;
	Open.Init(0.f, All);
	Press.Init(0.f, All);
	Was.Init(0.f, All);
	for (int32 k = 0; k < 3; ++k)
	{
		Along[k].Init(0.f, All);
		Next[k].Init(0.f, All);
	}
	Wet.Reset();
	TArray<int32> Others;
	for (int32 z = 1; z + 1 < CellsZ; ++z)
	{
		for (int32 y = 1; y + 1 < CellsY; ++y)
		{
			for (int32 x = 1; x + 1 < CellsX; ++x)
			{
				const FVector P = Corner + FVector(double(x) + 0.5, double(y) + 0.5, double(z) + 0.5) * Wide;
				const double Over = Shape.Dome > 0.0 ? FMath::Max(P.Z - (High - Shape.Dome), 0.0) / Shape.Dome : 0.0;
				if (P.X * P.X + P.Y * P.Y < R * R * (1.0 - Over * Over) && P.Z < High)
				{
					Open[Cell(x, y, z)] = 1.f;
					((x + y + z) & 1 ? Others : Wet).Add(Cell(x, y, z));
				}
			}
		}
	}
	FirstColor = Wet.Num();
	Wet.Append(Others);
	Owed = 0.0;
}

float FSomaPillarBubbles::Of(const TArray<float>& Is, double X, double Y, double Z) const
{
	X = FMath::Clamp(X, 0.0, double(CellsX) - 1.001);
	Y = FMath::Clamp(Y, 0.0, double(CellsY) - 1.001);
	Z = FMath::Clamp(Z, 0.0, double(CellsZ) - 1.001);
	const int32 x = int32(X), y = int32(Y), z = int32(Z), At = Cell(x, y, z), Up = CellsX * CellsY;
	const float A = float(X - double(x)), B = float(Y - double(y)), C = float(Z - double(z));
	const float* const I = Is.GetData() + At;
	const float L = (I[0] * (1.f - A) + I[1] * A) * (1.f - B) + (I[CellsX] * (1.f - A) + I[CellsX + 1] * A) * B;
	const float H = (I[Up] * (1.f - A) + I[Up + 1] * A) * (1.f - B) + (I[Up + CellsX] * (1.f - A) + I[Up + CellsX + 1] * A) * B;
	return L + (H - L) * C;
}

FVector FSomaPillarBubbles::FlowAt(const FVector& P) const
{
	if (!IsLaid())
	{
		return FVector::ZeroVector;
	}
	const FVector Q = (P - Corner) / Wide;
	return FVector(double(Of(Along[0], Q.X, Q.Y - 0.5, Q.Z - 0.5)), double(Of(Along[1], Q.X - 0.5, Q.Y, Q.Z - 0.5)), double(Of(Along[2], Q.X - 0.5, Q.Y - 0.5, Q.Z)));
}

void FSomaPillarBubbles::Flows(double Seconds, TConstArrayView<FSomaPillarSheet::FRod> Rods, const FHow& How)
{
	const int32 Beside[3] = { 1, CellsX, CellsX * CellsY };
	const double Per = Seconds / Wide;
	// (what flows slows down by itself: by its viscosity, and by the eddies that are finer than the grid)
	const float Calms = float(FMath::Exp(-Seconds * (0.22 + 2.0 * How.Thick * FMath::Square(3.0 / Shape.Radius))));

	// Along the flow
	for (int32 k = 0; k < 3; ++k)
	{
		float* const To = Next[k].GetData();
		for (const int32 At : Wet)
		{
			if (Open[At - Beside[k]] == 0.f)
			{
				To[At] = 0.f;
				continue;
			}
			const int32 z = At / Beside[2], y = (At - z * Beside[2]) / CellsX, x = At - z * Beside[2] - y * CellsX;
			const FVector Q = FVector(double(x) + (k == 0 ? 0.0 : 0.5), double(y) + (k == 1 ? 0.0 : 0.5), double(z) + (k == 2 ? 0.0 : 0.5));
			// (the mean of the four faces beside it, for the other two components)
			double Goes[3];
			for (int32 j = 0; j < 3; ++j)
			{
				const float* const I = Along[j].GetData() + At;
				Goes[j] = double(j == k ? I[0] : 0.25f * (I[0] + I[-Beside[k]] + I[Beside[j]] + I[Beside[j] - Beside[k]]));
			}
			const FVector From = Q - FVector(Goes[0], Goes[1], Goes[2]) * Per;
			To[At] = Calms * Of(Along[k], From.X - (k == 0 ? 0.0 : 0.5), From.Y - (k == 1 ? 0.0 : 0.5), From.Z - (k == 2 ? 0.0 : 0.5));
		}
	}
	for (int32 k = 0; k < 3; ++k)
	{
		Swap(Along[k], Next[k]);
	}

	// The bubbles' buoyancy, on the faces above and below each
	const double Lifts = BubblesWeight * How.Drives * Seconds / (Wide * Wide * Wide) * 4.0 / 3.0 * UE_DOUBLE_PI;
	for (const FBubble& Each : Bubbles)
	{
		const FVector Q = (Each.At - Corner) / Wide - FVector(0.5, 0.5, 0.0);
		const int32 x = FMath::Clamp(FMath::FloorToInt32(Q.X), 0, CellsX - 2), y = FMath::Clamp(FMath::FloorToInt32(Q.Y), 0, CellsY - 2), z = FMath::Clamp(FMath::FloorToInt32(Q.Z), 1, CellsZ - 2);
		const float A = float(Q.X - double(x)), B = float(Q.Y - double(y)), C = float(Q.Z - double(z)), Much = float(Lifts * double(Each.Size) * double(Each.Size) * double(Each.Size));
		for (int32 n = 0; n < 8; ++n)
		{
			const int32 At = Cell(x + (n & 1), y + ((n >> 1) & 1), z + (n >> 2));
			if (Open[At] > 0.f && Open[At - Beside[2]] > 0.f)
			{
				Along[2][At] += Much * (n & 1 ? A : 1.f - A) * (n & 2 ? B : 1.f - B) * (n & 4 ? C : 1.f - C);
			}
		}
	}

	// What bodies are in goes as they go
	for (const FSomaPillarSheet::FRod& Rod : Rods)
	{
		if (Rod.bGhost)
		{
			continue;
		}
		const double Most = FMath::Max(Rod.Radius, Rod.RadiusB) + 0.35 * Wide;
		const FVector Low = (FVector(FMath::Min(Rod.A.X, Rod.B.X), FMath::Min(Rod.A.Y, Rod.B.Y), FMath::Min(Rod.A.Z, Rod.B.Z)) - FVector(Most, Most, Most) - Corner) / Wide;
		const FVector High = (FVector(FMath::Max(Rod.A.X, Rod.B.X), FMath::Max(Rod.A.Y, Rod.B.Y), FMath::Max(Rod.A.Z, Rod.B.Z)) + FVector(Most, Most, Most) - Corner) / Wide;
		const FVector AB = Rod.B - Rod.A;
		const double Long2 = FMath::Max(AB.SizeSquared(), 1.e-6);
		for (int32 z = FMath::Max(FMath::FloorToInt32(Low.Z), 1); z <= FMath::Min(FMath::CeilToInt32(High.Z), CellsZ - 2); ++z)
		{
			for (int32 y = FMath::Max(FMath::FloorToInt32(Low.Y), 1); y <= FMath::Min(FMath::CeilToInt32(High.Y), CellsY - 2); ++y)
			{
				for (int32 x = FMath::Max(FMath::FloorToInt32(Low.X), 1); x <= FMath::Min(FMath::CeilToInt32(High.X), CellsX - 2); ++x)
				{
					const int32 At = Cell(x, y, z);
					if (Open[At] == 0.f)
					{
						continue;
					}
					for (int32 k = 0; k < 3; ++k)
					{
						const FVector P = Corner + FVector(double(x) + (k == 0 ? 0.0 : 0.5), double(y) + (k == 1 ? 0.0 : 0.5), double(z) + (k == 2 ? 0.0 : 0.5)) * Wide;
						const double Share = FMath::Clamp(((P - Rod.A) | AB) / Long2, 0.0, 1.0), Off = FVector::Dist(P, Rod.A + AB * Share);
						const float In = float(FMath::Clamp((Most - Off) / (0.5 * Wide), 0.0, 1.0));
						if (In > 0.f && Open[At - Beside[k]] > 0.f)
						{
							const FVector Goes = Rod.GoesA + (Rod.GoesB - Rod.GoesA) * Share;
							const float Is = float(FMath::Clamp(k == 0 ? Goes.X : k == 1 ? Goes.Y : Goes.Z, -300.0, 300.0));
							Along[k][At] += (Is - Along[k][At]) * In;
						}
					}
				}
			}
		}
	}

	// Nothing is lost or made anywhere: the pressure sees to that. (Its beginning is what it was in the step before.)
	const float* const Is = Open.GetData();
	float* const P = Press.GetData();
	float* const Div = Was.GetData();
	for (const int32 At : Wet)
	{
		float Out = 0.f;
		for (int32 k = 0; k < 3; ++k)
		{
			const float* const I = Along[k].GetData() + At;
			Out += Is[At + Beside[k]] * I[Beside[k]] - Is[At - Beside[k]] * I[0];
		}
		Div[At] = Out;
	}
	for (int32 Turn = 0; Turn < 2 * BubblesRounds; ++Turn)
	{
		const int32 From = Turn & 1 ? FirstColor : 0, To = Turn & 1 ? Wet.Num() : FirstColor;
		for (int32 n = From; n < To; ++n)
		{
			const int32 At = Wet[n];
			float Open6 = 0.f, Sum = 0.f;
			for (int32 k = 0; k < 3; ++k)
			{
				const float A = Is[At - Beside[k]], B = Is[At + Beside[k]];
				Open6 += A + B;
				Sum += A * P[At - Beside[k]] + B * P[At + Beside[k]];
			}
			if (Open6 > 0.f)
			{
				P[At] += BubblesOver * ((Sum - Div[At]) / Open6 - P[At]);
			}
		}
	}
	for (const int32 At : Wet)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			float& Goes = Along[k][At];
			Goes = Is[At - Beside[k]] > 0.f ? Goes - (P[At] - P[At - Beside[k]]) : 0.f;
		}
	}
}

void FSomaPillarBubbles::Steps(double Seconds, TConstArrayView<FSomaPillarSheet::FRod> Rods, const FHow& How, bool bFlows, TFunctionRef<double(const FVector&)> Off, TFunctionRef<double()> Chance)
{
	Gone.Reset();
	if (!IsLaid() || !(Seconds > 0.0))
	{
		return;
	}
	Seconds = FMath::Min(Seconds, 0.1);
	Clock += Seconds;
	if (bFlows)
	{
		Owed += Seconds;
		if (Owed >= BubblesFlowStep)
		{
			// (one step for all of it: a frame never works out two of them)
			Flows(FMath::Min(Owed, 0.1), Rods, How);
			Owed = 0.0;
		}
	}

	// New ones out of the foot: in strings, from a few places that wander
	const double Rise = BubblesRise(How.Size) * How.Rises;
	Due += double(How.Many) * (Rise + 14.0) / FMath::Max(Shape.High, 1.0) * Seconds;
	while (Due >= 1.0)
	{
		Due -= 1.0;
		if (Bubbles.Num() >= BubblesMost)
		{
			continue;
		}
		FBubble& One = Bubbles.AddDefaulted_GetRef();
		const int32 Which = FMath::FloorToInt32(Chance() * 6.999);
		const double Turn = 2.4 * double(Which) + 0.6 * FMath::Sin(0.23 * Clock + 1.7 * double(Which)), Far = Shape.Radius * How.From * (0.18 + 0.82 * FMath::Sqrt((double(Which) + 0.5) / 7.0));
		One.At = FVector(Far * FMath::Cos(Turn) + 3.5 * (Chance() - 0.5), Far * FMath::Sin(Turn) + 3.5 * (Chance() - 0.5), 1.0 + 3.0 * Chance());
		// (many small ones, few large ones)
		One.Size = float(How.Size * (0.45 + 1.5 * FMath::Pow(Chance(), 2.2)));
		One.Goes = FVector(0.0, 0.0, 0.6 * Rise);
		One.Phase = float(UE_DOUBLE_TWO_PI * Chance());
		One.Way = float(UE_DOUBLE_TWO_PI * Chance());
	}

	const double Follows = 1.0 - FMath::Exp(-Seconds / BubblesFollow);
	const bool bSwirls = !How.Swirl.Goes.IsZero();
	for (int32 n = Bubbles.Num() - 1; n >= 0; --n)
	{
		FBubble& Each = Bubbles[n];
		Each.Age += float(Seconds);
		const double Size = double(Each.Size), Up = BubblesRise(Size) * How.Rises, Flat = FMath::Sqrt(Each.At.X * Each.At.X + Each.At.Y * Each.At.Y);
		// (it zigzags some 5 times a second, the larger the slower and the wider)
		const double Beat = 34.0 / FMath::Sqrt(0.6 + 2.0 * Size), Swings = 0.26 * Up * FMath::Min(Size / 0.35, 1.0) * FMath::Sin(double(Each.Phase) + Beat * double(Each.Age));
		const double Turn = double(Each.Way) + 0.7 * double(Each.Age);
		FVector Want = bFlows ? FlowAt(Each.At) : FVector::ZeroVector;
		Want += FVector(Swings * FMath::Cos(Turn), Swings * FMath::Sin(Turn), Up);
		const double Drift = Up * How.Outward * FMath::Min(Flat / (0.5 * Shape.Radius), 1.0) / FMath::Max(Flat, 1.0);
		Want.X += Each.At.X * Drift;
		Want.Y += Each.At.Y * Drift;
		if (bSwirls)
		{
			const FVector Beside = Each.At - How.Swirl.At, Line = How.Swirl.Along;
			const double Off2 = (Beside - Line * FMath::Clamp((Beside | Line) / FMath::Max(Line.SizeSquared(), 1.0), -1.0, 1.0)).SizeSquared();
			Want += How.Swirl.Goes * FMath::Exp(-Off2 / FMath::Max(How.Swirl.Wide * How.Swirl.Wide, 1.0));
		}
		Each.Goes += (Want - Each.Goes) * Follows;
		Each.At += Each.Goes * Seconds;
		for (const FSomaPillarSheet::FRod& Rod : Rods)
		{
			if (Rod.bGhost)
			{
				continue;
			}
			const FVector AB = Rod.B - Rod.A;
			const double Share = FMath::Clamp(((Each.At - Rod.A) | AB) / FMath::Max(AB.SizeSquared(), 1.e-6), 0.0, 1.0), Thick = (Rod.RadiusB < 0.0 ? Rod.Radius : FMath::Lerp(Rod.Radius, Rod.RadiusB, Share)) + 0.8 * Size;
			const FVector Away = Each.At - (Rod.A + AB * Share);
			const double Off2 = Away.SizeSquared();
			if (Off2 < Thick * Thick)
			{
				// (round whatever is in its way)
				const FVector Out = Away.GetSafeNormal(1.e-6, FVector(FMath::Cos(Turn), FMath::Sin(Turn), 0.0));
				Each.At = Rod.A + AB * Share + Out * Thick;
				Each.Goes -= Out * FMath::Min(Each.Goes | Out, 0.0);
			}
		}
		if (Off(Each.At) > -0.7 * Size || Each.Age > 40.f)
		{
			if (Each.At.Z > 4.0)
			{
				Gone.Add(Each);
			}
			Bubbles.RemoveAtSwap(n, EAllowShrinking::No);
		}
	}
}

void FSomaPillarBubbles::Fills(const FHow& How, TFunctionRef<double()> Chance)
{
	Bubbles.Reset();
	for (int32 n = 0; n < FMath::Min(How.Many, BubblesMost); ++n)
	{
		FBubble& One = Bubbles.AddDefaulted_GetRef();
		const double Share = Chance(), Turn = UE_DOUBLE_TWO_PI * Chance(), Far = Shape.Radius * (How.From + (0.85 - How.From) * Share) * FMath::Sqrt(Chance());
		One.At = FVector(Far * FMath::Cos(Turn), Far * FMath::Sin(Turn), 2.0 + (Shape.High - 0.6 * Shape.Dome - 4.0) * Share);
		One.Size = float(How.Size * (0.45 + 1.5 * FMath::Pow(Chance(), 2.2)));
		One.Goes = FVector(0.0, 0.0, BubblesRise(double(One.Size)) * How.Rises);
		One.Phase = float(UE_DOUBLE_TWO_PI * Chance());
		One.Way = float(UE_DOUBLE_TWO_PI * Chance());
	}
}

void FSomaPillarBubbles::Bursts(const FVector& At, const FVector& Going, double Over, int32 Many, double Size, TFunctionRef<double()> Chance)
{
	for (int32 n = 0; n < Many && Bubbles.Num() < BubblesMost; ++n)
	{
		FBubble& One = Bubbles.AddDefaulted_GetRef();
		const double Z = 2.0 * Chance() - 1.0, Turn = UE_DOUBLE_TWO_PI * Chance(), Side = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0)), Far = Over * FMath::Pow(Chance(), 1.0 / 3.0);
		One.At = At + FVector(Side * FMath::Cos(Turn), Side * FMath::Sin(Turn), Z) * Far;
		One.Goes = Going * (0.4 + 0.6 * Chance());
		One.Size = float(Size * (0.35 + 1.6 * FMath::Pow(Chance(), 2.0)));
		One.Phase = float(UE_DOUBLE_TWO_PI * Chance());
		One.Way = float(Turn);
	}
}

void FSomaPillarBubbles::LaysMesh(FMesh& Mesh, int32 Most) const
{
	const FSomaBubbleBall& Ball = SomaBubbleBall(Mesh.bRound);
	const int32 Num = Ball.Corners.Num();
	Mesh.Most = FMath::Clamp(Most, 1, BubblesMost);
	Mesh.Corners.Init(FVector::ZeroVector, Num * Mesh.Most);
	Mesh.Normals.Init(FVector::UpVector, Num * Mesh.Most);
	Mesh.Triangles.Reset();
	Mesh.Triangles.Reserve(Ball.Triangles.Num() * Mesh.Most);
	for (int32 n = 0; n < Mesh.Most; ++n)
	{
		for (const int32 At : Ball.Triangles)
		{
			Mesh.Triangles.Add(Num * n + At);
		}
	}
}

void FSomaPillarBubbles::Shows(FMesh& Mesh, const FVector* Eye) const
{
	const FSomaBubbleBall& Ball = SomaBubbleBall(Mesh.bRound);
	const int32 Num = Ball.Corners.Num();
	for (int32 n = 0; n < Mesh.Most; ++n)
	{
		FVector* const To = Mesh.Corners.GetData() + Num * n;
		if (n >= Bubbles.Num())
		{
			for (int32 k = 0; k < Num; ++k)
			{
				To[k] = FVector::ZeroVector;
			}
			continue;
		}
		const FBubble& Each = Bubbles[n];
		// A bubble of some size is flat, across the way that it goes, and quivers
		const double Size = double(Each.Size), Flat = FMath::Clamp((Size - 0.1) * 1.1, 0.0, 0.42) * (1.0 + 0.35 * FMath::Sin(41.0 * double(Each.Age) + double(Each.Phase)));
		const FVector Up = Each.Goes.GetSafeNormal(1.0, FVector::UpVector), Side = (Up ^ FVector(0.31, 0.95, 0.05)).GetSafeNormal(1.e-6, FVector(1.0, 0.0, 0.0)), Other = Up ^ Side;
		// (it grows out of the foot. And it is none that would fill the picture of an eye that is among them)
		const double Grown = FMath::Min(double(Each.Age) * 9.0, 1.0) * (Eye ? FMath::SmoothStep(BubblesGoneAt, BubblesWholeAt, FVector::Dist(Each.At, *Eye)) : 1.0), Across = Size * Grown * (1.0 + 0.45 * Flat), Down = Size * Grown * (1.0 - Flat);
		// (it is lit as a ball is, whatever its shape: what faces the eye is a window and what is slanted to it a mirror, and a flat one seen from its side would have hardly any window)
		FVector* const Out = Mesh.Normals.GetData() + Num * n;
		for (int32 k = 0; k < Num; ++k)
		{
			const FVector& Is = Ball.Corners[k];
			To[k] = Each.At + Side * (Is.X * Across) + Other * (Is.Y * Across) + Up * (Is.Z * Down);
			Out[k] = Side * Is.X + Other * Is.Y + Up * Is.Z;
		}
	}
}
