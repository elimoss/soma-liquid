#include "SomaFluidTextbookCommandlet.h"

#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "SomaFluidComponent.h"
#include "SomaFluidSolver.h"
#include "SomaLiquidStage.h"
#include "SomaLiquids.h"
#include "SomaSpoutComponent.h"

namespace SomaFluidTextbook
{
	constexpr double Falls = 980.0;
	/** The surface tension over the density (cm3/s2) that FSomaFluidStuff::Coheres 1 stands for. */
	constexpr double TensionOfOne = 109.0;

	/** Some liquid and what is solid round it, by the solver alone: no world, no component. */
	struct FScene
	{
		FSomaFluidSolver Sim;
		FSomaFluidSolids Solids;
		FRandomStream Rand{ 12345 };

		FScene(float Spacing, float Thick, float Viscosity, float Coheres)
		{
			const FSomaLiquidBehaviour Is = USomaLiquids::BehaviourOfThickness(Thick);
			FSomaFluidStuff& Stuff = Sim.Stuffs.AddDefaulted_GetRef();
			Stuff.Viscosity = Viscosity;
			Stuff.Coheres = Coheres;
			Stuff.Clings = Is.Clings;
			Stuff.Drags = Is.Drags;
			Stuff.Pins = Is.Pins;
			Stuff.Wets = Is.Wets;
			Stuff.Stays = Is.Stays;
			Sim.Spacing = Spacing;
			Sim.MostParticles = 400000;
			Sim.StepsASecond = Sim.FewestSteps();
			Sim.MostSteps = 16;
		}

		void Box(const FVector3f& Middle, const FVector3f& Half)
		{
			FSomaFluidSolids::FShape& Is = Solids.Shapes.AddDefaulted_GetRef();
			Is.Kind = FSomaFluidSolids::FShape::EKind::Box;
			Is.Middle = Middle;
			Is.Half = Half;
			Solids.Sort(Sim.Reach());
		}

		/**
		 * A tank open at the top: a floor whose upper side is the plane z = 0, and four walls of the height High round a square of twice HalfWide. Floor and walls are 10 cm thick, because a particle that a
		 * splash throws more than half way through a thinner one is pushed out on its far side, and a check that counts the particles in the tank then fails for a splash and not for what it is about.
		 */
		void Tank(float HalfWide, float High)
		{
			constexpr float Half = 5.f;
			const float Round = HalfWide + 2.f * Half;
			Box(FVector3f(0.f, 0.f, -Half), FVector3f(Round, Round, Half));
			for (const float Side : { -1.f, 1.f })
			{
				Box(FVector3f(Side * (HalfWide + Half), 0.f, 0.5f * High - 2.f), FVector3f(Half, Round, 0.5f * High + 2.f));
				Box(FVector3f(0.f, Side * (HalfWide + Half), 0.5f * High - 2.f), FVector3f(Round, Half, 0.5f * High + 2.f));
			}
		}

		/** One more particle about a place, so much of its own width off it at the most. */
		void Put(const FVector3f& Where, const FVector3f& Going, float Shake)
		{
			const auto Off = [&]() { return (Rand.FRand() - 0.5f) * Shake * Sim.Spacing; };
			const FVector3f At = Where + FVector3f(Off(), Off(), Off());
			const int32 Is = Sim.Add(At, Going, 0);
			Solids.Nearest(At, At, Sim.Reach(), Sim.Touches[Is]);
		}

		/** Liquid at rest in as much of a box as it is wanted in. */
		void Fill(const FVector3f& From, const FVector3f& To, float Shake, TFunctionRef<bool(const FVector3f&)> bIn)
		{
			for (float z = From.Z; z <= To.Z; z += Sim.Spacing)
			{
				for (float y = From.Y; y <= To.Y; y += Sim.Spacing)
				{
					for (float x = From.X; x <= To.X; x += Sim.Spacing)
					{
						if (bIn(FVector3f(x, y, z)))
						{
							Put(FVector3f(x, y, z), FVector3f::ZeroVector, Shake);
						}
					}
				}
			}
		}

		/** So many frames of a game, at sixty a second or as many as said. */
		void Go(int32 Frames, float FramesASecond = 60.f)
		{
			for (; Frames > 0; --Frames)
			{
				Sim.Step(1.f / FramesASecond, Solids);
				Sim.Shape(true, &Solids);
			}
		}

		/** How far it has gone in the next second: the furthest of its parts 3 cm across, each on the whole. (Particles that only tremble take none of it anywhere.) */
		double Flows()
		{
			const TArray<FVector3f> Was = Sim.At;
			Go(60);
			TMap<FIntPoint, FVector4d> Parts;
			for (int32 i = 0; i < Was.Num(); ++i)
			{
				const FVector3f By = Sim.At[i] - Was[i];
				Parts.FindOrAdd(FIntPoint(FMath::FloorToInt32(Was[i].X / 3.f), FMath::FloorToInt32(Was[i].Y / 3.f)), FVector4d(0.0, 0.0, 0.0, 0.0)) += FVector4d(By.X, By.Y, By.Z, 1.0);
			}
			double Furthest = 0.0;
			for (const TPair<FIntPoint, FVector4d>& Each : Parts)
			{
				Furthest = FMath::Max(Furthest, FVector(Each.Value.X, Each.Value.Y, Each.Value.Z).Size() / Each.Value.W);
			}
			return Furthest;
		}

		double MeanSpeed() const
		{
			double Sum = 0.0;
			for (const FVector3f& Each : Sim.Going)
			{
				Sum += Each.Size();
			}
			return Sum / FMath::Max(Sim.Num(), 1);
		}
	};

	/** Liquid in a box 12 cm wide, after so long: how far it still flows in a second (cm), and how deep it stands, of how deep it would with nothing pressed together and no gaps. */
	void Rests(FSomaLiquidStage& On, const TCHAR* What, float Spacing, float Thick, float Viscosity, float Coheres, float Deep, double Seconds, double Most)
	{
		constexpr float W = 6.f;
		FScene Is(Spacing, Thick, Viscosity, Coheres);
		Is.Tank(W, 14.f);
		Is.Fill(FVector3f(0.5f * Spacing - W, 0.5f * Spacing - W, 0.5f * Spacing), FVector3f(W - 0.45f * Spacing, W - 0.45f * Spacing, Deep), 0.1f, [](const FVector3f&) { return true; });
		const int32 Had = Is.Sim.Num();
		Is.Go(FMath::RoundToInt32((Seconds - 1.0) * 60.0));
		const double Flows = Is.Flows();
		double High = 0.0;
		int32 Inside = 0;
		for (const FVector3f& Each : Is.Sim.At)
		{
			High += Each.Z;
			Inside += FMath::Abs(Each.X) < W && FMath::Abs(Each.Y) < W && Each.Z > 0.f;
		}
		const double Stands = 2.0 * High / FMath::Max(Had, 1) / (Had * double(Is.Sim.Volume()) / (4.0 * W * W));
		On.Finds(Flows < Most && Is.Sim.Fastest < 30.0 * Most, FString::Printf(TEXT("%s in a box, %d particles of %.0f mm, is at rest after %.0f s: in the last of them no part of it went further than %.3f cm (may be %.2f; its particles tremble at %.3f cm/s on the whole, the fastest at %.2f)"),
			What, Had, 10.f * Spacing, Seconds, Flows, Most, Is.MeanSpeed(), Is.Sim.Fastest));
		On.Finds(Inside == Had && FMath::Abs(Stands - 1.0) < 0.08, FString::Printf(TEXT("and stands %.3f times as deep as there is of it, all of it in the box (%d of %d)"), Stands, Inside, Had));
	}

	/**
	 * Checks that water in a tank is calm: over the last Over of so many Seconds the speed of its particles (root of the mean square, cm/s) has to be less than Most, with one step in each frame. bStirs: for the
	 * first second a stream of 0.8 litres a second falls into the tank. Water that is left alone from the start can stay calm with a solver that doesn't bring it to rest again once something has stirred it.
	 * Returns how deep the water stands, divided by how deep it would stand if nothing pressed it together.
	 */
	double Calms(FSomaLiquidStage& On, const TCHAR* What, float Spacing, float HalfWide, float Deep, bool bStirs, float FramesASecond, double Seconds, double Over, double Most)
	{
		constexpr float Flow = 800.f, Speed = 300.f, Wide = 1.5f;
		FScene Is(Spacing, 0.f, 0.01f, 0.16f);
		// (as USomaFluidComponent has it: with 0 a few drops that are quick have all of it take a second step, and that calms it)
		Is.Sim.MayBeQuick = 0.005f;
		Is.Tank(HalfWide, 60.f);
		// (and as far off as a quick particle can go in a step, or drops of the stream go through the walls)
		Is.Solids.Sort(Is.Sim.Reach(), Is.Sim.LongestHop());
		Is.Fill(FVector3f(0.5f * Spacing - HalfWide, 0.5f * Spacing - HalfWide, 0.5f * Spacing), FVector3f(HalfWide - 0.45f * Spacing, HalfWide - 0.45f * Spacing, Deep), 0.1f, [](const FVector3f&) { return true; });
		const int32 Second = FMath::RoundToInt32(FramesASecond), Frames = FMath::RoundToInt32(Seconds * FramesASecond), Last = FMath::RoundToInt32(Over * FramesASecond);
		float Owed = 0.f;
		double Square = 0.0, High = 0.0;
		int32 Steps = 0;
		for (int32 n = 0; n < Frames; ++n)
		{
			if (bStirs && n < Second)
			{
				for (Owed += Flow / (FramesASecond * Is.Sim.Volume()); Owed >= 1.f; Owed -= 1.f)
				{
					Is.Put(FVector3f(Is.Rand.FRandRange(-Wide, Wide), Is.Rand.FRandRange(-Wide, Wide), Deep + 15.f - Is.Rand.FRand() * Speed / FramesASecond), FVector3f(0.f, 0.f, -Speed), 0.f);
				}
			}
			Is.Go(1, FramesASecond);
			if (n >= Frames - Last)
			{
				Steps = FMath::Max(Steps, Is.Sim.LastSteps);
				for (int32 i = 0; i < Is.Sim.Num(); ++i)
				{
					Square += Is.Sim.Going[i].SizeSquared();
					High += Is.Sim.At[i].Z;
				}
			}
		}
		int32 Inside = 0;
		for (const FVector3f& Each : Is.Sim.At)
		{
			Inside += FMath::Abs(Each.X) < HalfWide && FMath::Abs(Each.Y) < HalfWide && Each.Z > 0.f;
		}
		const int32 Num = Is.Sim.Num();
		const double Goes = FMath::Sqrt(Square / (double(Num) * Last)), Has = Num * double(Is.Sim.Volume()) / (4.0 * HalfWide * HalfWide);
		On.Finds(Goes < Most && Inside == Num && Steps == 1, FString::Printf(TEXT("%s, %.0f cm deep in particles of %.0f mm, at %.0f frames a second with one step in each: in the last %.0f of %.0f s its particles go at %.2f cm/s on average (may be %.1f; %d of %d are in the tank, steps in a frame: %d)"),
			What, Has, 10.f * Spacing, FramesASecond, Over, Seconds, Goes, Most, Inside, Num, Steps));
		return 2.0 * High / (double(Num) * Last) / Has;
	}

	/** How many steps a frame takes: as many as slow liquid's, unless more than a few particles are quick, or one is so quick that it could pass through something thin (FSomaFluidSolver::MayBeQuick). */
	void Steps(FSomaLiquidStage& On)
	{
		constexpr float Spacing = 0.8f, W = 8.f;
		FScene Is(Spacing, 0.f, 0.01f, 0.16f);
		Is.Tank(W, 14.f);
		Is.Fill(FVector3f(0.5f * Spacing - W, 0.5f * Spacing - W, 0.5f * Spacing), FVector3f(W - 0.45f * Spacing, W - 0.45f * Spacing, 6.f), 0.1f, [](const FVector3f&) { return true; });
		// (so many of those that have others all round them go so fast, in water that has had half a second to lie still)
		const auto With = [&Is](float MayBe, int32 Quick, float Speed)
		{
			Is.Go(30);
			for (int32 i = 0; i < Is.Sim.Num() && Quick > 0; ++i)
			{
				if (Is.Sim.Neighbours[i] >= 8)
				{
					Is.Sim.Going[i] = FVector3f(0.f, 0.f, -Speed);
					--Quick;
				}
			}
			Is.Sim.MayBeQuick = MayBe;
			Is.Go(1);
			return Is.Sim.LastSteps;
		};
		// (300 cm/s is 6 widths in a frame, of which 4 are too many for a step; 1300 is 27, and something thin is felt over 24)
		const int32 Num = Is.Sim.Num(), Slow = With(0.f, 0, 0.f), One = With(0.f, 1, 300.f), Few = With(0.005f, Num / 250, 300.f), Many = With(0.005f, Num / 150, 300.f), Far = With(0.005f, 1, 1300.f);
		On.Finds(Slow == 1 && One == 2 && Few == Slow && Many == One && Far > One, FString::Printf(TEXT("of %d particles %d that go at 3 m/s ask for %d steps in a frame, and slow water for %d; %d for %d, one that goes at 13 m/s for %d, and where none may be quicker than the rest one at 3 m/s for %d"),
			Num, Num / 250, Few, Slow, Num / 150, Many, Far, One));
	}

	/** How fast a coat runs down an upright wall on the whole, of what the formula says. */
	void Coat(FSomaLiquidStage& On, float Spacing, float Deep, float Viscosity)
	{
		FScene Is(Spacing, 1.f, Viscosity, USomaLiquids::BehaviourOfThickness(1.f).Coheres);
		Is.Box(FVector3f(-1.f, 0.f, 0.f), FVector3f(1.f, 40.f, 40.f));
		Is.Fill(FVector3f(0.5f * Spacing, -2.f, -2.5f), FVector3f(Deep, 2.f, 2.5f), 0.3f, [](const FVector3f&) { return true; });
		Is.Go(12);
		double Sum = 0.0;
		int32 Many = 0;
		for (int32 n = 0; n < 6; ++n)
		{
			// (in its middle, away from its edges)
			for (int32 i = 0; i < Is.Sim.Num(); ++i)
			{
				if (FMath::Abs(Is.Sim.At[i].Y) < 1.f && FMath::Abs(Is.Sim.At[i].Z) < 0.8f)
				{
					Sum -= Is.Sim.Going[i].Z;
					++Many;
				}
			}
			Is.Go(3);
		}
		const double Runs = Sum / FMath::Max(Many, 1), Has = Falls * Deep * Deep / (3.0 * Viscosity);
		On.Finds(FMath::Abs(Runs / Has - 1.0) < 0.12, FString::Printf(TEXT("a coat of honey %.0f mm deep runs down a wall at %.3f cm/s, and has to at %.3f: %.2f of it"), 10.f * Deep, Runs, Has, Runs / Has));
	}

	/** The surface tension there really is, by how fast a drop that was drawn out becomes round. */
	void Tension(FSomaLiquidStage& On, float Spacing, double Asked)
	{
		constexpr float Viscosity = 20.f, Radius = 1.f, Long = 1.3f;
		FScene Is(Spacing, 1.f, Viscosity, float(Asked / TensionOfOne));
		Is.Sim.Gravity = FVector3f::ZeroVector;
		Is.Fill(FVector3f(-2.f * Radius), FVector3f(2.f * Radius), 0.1f, [](const FVector3f& At) { return (At.X * At.X + At.Y * At.Y) * Long + At.Z * At.Z / (Long * Long) < Radius * Radius; });
		// How much longer than wide it is (the logarithm): from the squares of how far its particles lie from its middle.
		const auto Drawn = [&Is]()
		{
			FVector Middle(0.0), Square(0.0);
			for (const FVector3f& Each : Is.Sim.At)
			{
				Middle += FVector(Each);
				Square += FVector(Each) * FVector(Each);
			}
			Square = Square / Is.Sim.Num() - (Middle / Is.Sim.Num()) * (Middle / Is.Sim.Num());
			return 0.5 * FMath::Loge(Square.Z / (0.5 * (Square.X + Square.Y)));
		};
		const double First = Drawn();
		double Now = First;
		int32 Frames = 0;
		while (Now > 0.4 * First && Frames < 60)
		{
			Is.Go(6);
			Frames += 6;
			Now = Drawn();
		}
		const double Pulls = 0.95 * Viscosity * Radius * FMath::Loge(First / FMath::Max(Now, 1.e-4)) / (Frames / 60.0);
		On.Finds(FMath::Abs(Pulls / Asked - 1.0) < 0.12, FString::Printf(TEXT("a drawn-out drop goes round as by a surface tension of %.1f, where %.0f is asked for (%.2f to %.2f in %.1f s)"), Pulls, Asked, First, Now, Frames / 60.0));
	}

	/**
	 * What a row of particles down an upright rod is drawn as: a layer on it if the rod is flat enough for that, and drops if a layer would stand out on both sides of it. (All of them face the same way, so none can tell by the
	 * others.) Drops have to lie on the rod, wherever the particles come to rest. Radius 0: down a cloth of two sides instead, which is flat although it faces both ways.
	 */
	void Row(FSomaLiquidStage& On, const TCHAR* What, float Spacing, float Radius, bool bLayer)
	{
		FScene Is(Spacing, 1.f, 100.f, 0.55f);
		Is.Sim.Gravity = FVector3f::ZeroVector;
		FSomaFluidSolids::FCloud& Body = Is.Solids.AddCloud();
		Body.Covers = 2.f * Spacing;
		const auto Point = [&Body](const FVector3f& At, const FVector3f& Faces)
		{
			Body.At.Add(At);
			Body.Faces.Add(Faces);
			Body.Going.Add(FVector3f::ZeroVector);
		};
		constexpr float Thin = 0.4f;
		const float Apart = FMath::Min(0.25f * Spacing, 1.f);
		const int32 Round = FMath::CeilToInt32((Radius > 0.f ? 2.f * UE_PI * Radius : 8.f * Spacing) / Apart), High = FMath::CeilToInt32(8.f * Spacing / Apart);
		for (int32 h = -High; h <= High; ++h)
		{
			for (int32 n = 0; n < Round; ++n)
			{
				if (Radius > 0.f)
				{
					const float A = 2.f * UE_PI * n / Round;
					const FVector3f Way(FMath::Cos(A), FMath::Sin(A), 0.f);
					Point(Way * Radius + FVector3f(0.f, 0.f, h * Apart), Way);
					continue;
				}
				for (const float Side : { 0.f, 1.f })
				{
					Point(FVector3f(-Thin * Side, (n - 0.5f * Round) * Apart, h * Apart), FVector3f(1.f - 2.f * Side, 0.f, 0.f));
				}
			}
		}
		Is.Solids.Sort(Is.Sim.Reach());
		for (int32 n = -3; n <= 3; ++n)
		{
			Is.Put(FVector3f(Radius + Is.Sim.Stands(), 0.f, n * Spacing), FVector3f::ZeroVector, 0.f);
		}
		Is.Go(6);
		int32 Layers = 0;
		double Out = 0.0, Off = 0.0;
		for (int32 i = 0; i < Is.Sim.Num(); ++i)
		{
			const FSomaFluidLayer& Layer = Is.Sim.Layered[i];
			const FVector3f& Drop = Is.Sim.Shaped[i].At;
			if (Layer.Share > 0.01f)
			{
				++Layers;
				Out = FMath::Max(Out, FMath::Sqrt(double(Radius * Radius + Layer.Reach * Layer.Reach)) - Radius);
			}
			else
			{
				Off = FMath::Max(Off, FMath::Sqrt(double(Drop.X * Drop.X + Drop.Y * Drop.Y)) - Radius);
			}
		}
		const int32 Num = Is.Sim.Num(), Has = bLayer ? Num : 0;
		On.Finds(Layers == Has && (Radius == 0.f || Out < Spacing) && Off < 0.5 * Spacing, FString::Printf(TEXT("of %d particles of %.0f mm in a row down %s %d are drawn as a layer, and have to be %d; it stands out %.2f cm at its edges, and the middle of a drop %.2f"),
			Num, 10.f * Spacing, What, Layers, Has, Radius > 0.f ? Out : 0.0, Off));
	}

	/** How wide a ball lies on an upright wall a tenth of a second after it struck it. */
	void Splat(FSomaLiquidStage& On, float Spacing, float Viscosity)
	{
		constexpr float Wide = 5.f, Speed = 250.f, Coheres = 0.5f, Off = 0.5f * Wide + 1.f;
		FScene Is(Spacing, 1.f, Viscosity, Coheres);
		// (so thick a liquid at such a blow takes many rounds)
		Is.Sim.MostRounds = 200;
		Is.Box(FVector3f(-1.f, 0.f, 0.f), FVector3f(1.f, 40.f, 40.f));
		// (shell by shell, each spread evenly)
		const int32 Shells = FMath::Max(int32(0.5f * Wide / Spacing), 1);
		const float Thick = 0.5f * Wide / (Shells + 0.5f);
		Is.Put(FVector3f(Off, 0.f, 0.f), FVector3f(-Speed, 0.f, 0.f), 0.1f);
		for (int32 k = 1; k <= Shells; ++k)
		{
			const float A = k * Thick;
			const int32 Many = FMath::RoundToInt32(4.f * UE_PI * A * A * Thick / Is.Sim.Volume());
			for (int32 n = 0; n < Many; ++n)
			{
				const float X = 1.f - (2.f * n + 1.f) / Many, T = 2.39996323f * n + 1.7f * k, U = FMath::Sqrt(FMath::Max(1.f - X * X, 0.f));
				Is.Put(FVector3f(Off + A * X, A * U * FMath::Cos(T), A * U * FMath::Sin(T)), FVector3f(-Speed, 0.f, 0.f), 0.1f);
			}
		}
		Is.Go(7);
		// As wide as an even disc whose particles lie as far from its middle, of what is within a centimetre of the wall.
		double Y = 0.0, Z = 0.0, Square = 0.0;
		int32 Many = 0, Behind = 0;
		for (const FVector3f& Each : Is.Sim.At)
		{
			Behind += Each.X < 0.f;
			if (Each.X < 1.f)
			{
				Y += Each.Y;
				Z += Each.Z;
				Square += Each.Y * Each.Y + Each.Z * Each.Z;
				++Many;
			}
		}
		Many = FMath::Max(Many, 1);
		const double Lies = 2.0 * FMath::Sqrt(2.0 * (Square / Many - FMath::Square(Y / Many) - FMath::Square(Z / Many)));
		const double Re = Speed * Wide / Viscosity, We = Speed * Speed * Wide / (TensionOfOne * Coheres), Has = Wide * (0.87 * FMath::Pow(Re, 0.2) - 0.40 * FMath::Pow(Re, 0.4) / FMath::Sqrt(We));
		On.Finds(FMath::Abs(Lies / Has - 1.0) < 0.1 && Behind == 0, FString::Printf(TEXT("a ball of %.0f cm at %.0f cm/s, of viscosity %.0f, lies %.2f cm wide on the wall it struck, and real ones %.2f (%d particles went through the wall)"), Wide, Speed, Viscosity, Lies, Has, Behind));
	}

	/**
	 * How fast a thread that is let out at its top goes so far down (cm/s): the one way for it to go that neither stops nor runs away further down. (Its weight draws it out, its
	 * viscosity holds against that, and what it gains in speed takes some of the pull: 3 viscosity (v'/v)' = v' - g/v, by trying how hard it is drawn at its top.)
	 */
	double Thread(double Viscosity, double Top, double Down)
	{
		const auto Shoot = [Viscosity, Top, Down](double Drawn, double& OutSpeed)
		{
			constexpr double Step = 0.002;
			double V = Top, W = Drawn;
			for (double z = 0.0; z < 200.0; z += Step)
			{
				if (z <= Down)
				{
					OutSpeed = V;
				}
				const auto Bends = [Viscosity](double AtV, double AtW) { return (AtW * AtV - Falls / AtV) / (3.0 * Viscosity); };
				const double V2 = V + 0.5 * Step * W * V, W2 = W + 0.5 * Step * Bends(V, W);
				V += Step * W2 * V2;
				W += Step * Bends(V2, W2);
				if (W < 0.0)
				{
					return false;
				}
				if (V > 4.0 * FMath::Sqrt(Top * Top + 2.0 * Falls * z) + 20.0)
				{
					return true;
				}
			}
			return false;
		};
		double Least = 0.0, Most = 200.0, Speed = 0.0;
		for (int32 n = 0; n < 60; ++n)
		{
			const double Tries = 0.5 * (Least + Most);
			(Shoot(Tries, Speed) ? Most : Least) = Tries;
		}
		return Speed;
	}

	/** How far down from the first of them particles hang together (cm): each no further from another than two that are next to each other can be. */
	double Whole(TArray<FVector> At, double Top, double Links)
	{
		At.Sort([](const FVector& A, const FVector& B) { return A.Z > B.Z; });
		TArray<int32> Look;
		TBitArray<> Seen(false, At.Num());
		for (int32 i = 0; i < At.Num() && At[i].Z > Top - 0.3; ++i)
		{
			Seen[i] = true;
			Look.Add(i);
		}
		double Lowest = Top;
		while (Look.Num() > 0)
		{
			const int32 i = Look.Pop(EAllowShrinking::No);
			Lowest = FMath::Min(Lowest, At[i].Z);
			const auto Try = [&](int32 k)
			{
				if (!Seen[k] && FVector::DistSquared(At[i], At[k]) < Links * Links)
				{
					Seen[k] = true;
					Look.Add(k);
				}
			};
			for (int32 k = i - 1; k >= 0 && At[k].Z - At[i].Z < Links; --k)
			{
				Try(k);
			}
			for (int32 k = i + 1; k < At.Num() && At[i].Z - At[k].Z < Links; ++k)
			{
				Try(k);
			}
		}
		return Top - Lowest;
	}

	/** A thin stream of honey out of a spout, as a game has one. */
	void Stream(FSomaLiquidStage& On, float Spacing, double Least)
	{
		constexpr float Flow = 3.f, Speed = 10.f;
		constexpr double Viscosity = 200.0, Down = 3.0;
		USomaFluidComponent* Loose = USomaFluidComponent::Of(On.World);
		Loose->ParticleSize = Spacing;
		const FVector Mouth(0.0, 0.0, 100.0), Under(0.0, 0.0, 70.0);
		Loose->AddDrain(Under, FVector(20.0, 20.0, 5.0));
		FSomaLiquid Honey = USomaLiquids::Preset(ESomaLiquidPreset::Honey);
		Honey.Behaviour.Viscosity = float(Viscosity);
		USomaSpoutComponent* Spout = USomaSpoutComponent::StandOf(On.Block(Mouth + FVector(0.0, 0.0, 40.0), FVector(1.0), false), Mouth, Under, Flow, Speed, Honey);
		Spout->Wavers = 0.f;
		On.Go(2.5);
		TArray<double> Wholes;
		int32 There = 0;
		constexpr int32 Looks = 25;
		constexpr double Slice = 0.5;
		for (int32 n = 0; n < Looks; ++n)
		{
			TArray<FVector> At;
			TArray<uint8> Of;
			Loose->GetParticles(At, Of);
			// (what is still on its way to the mouth is no stream yet)
			At.RemoveAllSwap([&Mouth](const FVector& Each) { return Each.Z > Mouth.Z; });
			for (const FVector& Each : At)
			{
				There += FMath::Abs(Mouth.Z - Each.Z - Down) < 0.5 * Slice;
			}
			Wholes.Add(Whole(MoveTemp(At), Mouth.Z, 1.667 * Spacing));
			On.Go(0.1);
		}
		Wholes.Sort();
		const double Has = 2.0 * FMath::Sqrt(Flow / Thread(Viscosity, Speed, Down) / UE_DOUBLE_PI), Is = 2.0 * FMath::Sqrt(There * double(Loose->GetParticleVolume()) / Looks / Slice / UE_DOUBLE_PI), Holds = Wholes[Looks / 2];
		On.Finds(FMath::Abs(Is / Has - 1.0) < 0.12, FString::Printf(TEXT("a stream of honey, %.0f cm3 a second in particles of %.0f mm, is %.2f cm thick %.0f cm down, and has to be %.2f"), Flow, 10.f * Spacing, Is, Down, Has));
		On.Finds(Holds > Least, FString::Printf(TEXT("and hangs together for %.1f cm (at least %.1f; %.1f to %.1f)"), Holds, Least, Wholes[0], Wholes.Last()));
	}
}

int32 USomaFluidTextbookCommandlet::Main(const FString& Params)
{
	using namespace SomaFluidTextbook;
	FSomaLiquidStage::Sets(Params);
	FSomaLiquidStage On(TEXT("SomaFluidTextbookWorld"));
	Rests(On, TEXT("honey"), 0.4f, 1.f, 100.f, 0.55f, 2.4f, 5.0, 0.1);
	Rests(On, TEXT("water"), 0.5f, 0.f, 0.01f, 0.16f, 2.9f, 14.0, 0.25);
	const double Stands = Calms(On, TEXT("water that a stream has stirred"), 1.f, 6.f, 12.f, true, 40.f, 5.0, 1.0, 3.0);
	On.Finds(FMath::Abs(Stands - 1.0) < 0.08, FString::Printf(TEXT("and stands %.3f times as deep as there is of it"), Stands));
	// (2.8 cm/s at the most in 40 fillings of this shaft, and 3.9 at the least where FindAirWays counted the directions that the walls close as well)
	Calms(On, TEXT("water in a shaft two particles wide"), 0.5f, 0.5f, 6.f, false, 60.f, 12.0, 10.0, 3.3);
	Steps(On);
	Coat(On, 0.2f, 0.6f, 200.f);
	Tension(On, 0.2f, 60.0);
	Splat(On, 0.3f, 10.f);
	Splat(On, 0.3f, 100.f);
	Row(On, TEXT("a chest"), 4.5f, 15.f, true);
	Row(On, TEXT("a shin"), 4.5f, 5.5f, false);
	Row(On, TEXT("a thin shin"), 4.5f, 3.5f, false);
	Row(On, TEXT("a thin arm"), 4.5f, 2.5f, false);
	Row(On, TEXT("a finger"), 4.5f, 0.8f, false);
	Row(On, TEXT("a cloth"), 4.5f, 0.f, true);
	Row(On, TEXT("a shin"), 0.8f, 5.5f, true);
	Row(On, TEXT("a finger"), 0.8f, 0.8f, false);
	Row(On, TEXT("a cloth"), 0.8f, 0.f, true);
	Stream(On, 0.2f, 4.0);
	return On.Ends(TEXT("FluidTextbook"));
}
