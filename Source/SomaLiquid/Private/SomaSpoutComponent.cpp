#include "SomaSpoutComponent.h"

#include "Engine/World.h"

#include "GameFramework/Actor.h"
#include "SomaFluidComponent.h"
#include "SomaFluidSolver.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidPipelines.h"
#include "SomaLiquids.h"

USomaSpoutComponent::USomaSpoutComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

USomaSpoutComponent* USomaSpoutComponent::Stand(AActor* Owner, FVector At, FVector Toward, float InFlow, float InSpeed, float InWidth, float InThick, UMaterialInterface* InMaterial)
{
	if (!Owner)
	{
		return nullptr;
	}
	USomaSpoutComponent* Made = NewObject<USomaSpoutComponent>(Owner);
	Made->Flow = InFlow;
	Made->Speed = InSpeed;
	Made->Width = InWidth;
	Made->Thick = InThick;
	Made->Material = InMaterial;
	Made->SetUsingAbsoluteLocation(true);
	Made->SetUsingAbsoluteRotation(true);
	Made->SetUsingAbsoluteScale(true);
	Made->RegisterComponent();
	// (its own x toward where it pours; a sheet's width level where that leaves a choice)
	const FVector Along = (Toward - At).GetSafeNormal(1.e-6, FVector::DownVector);
	const FVector Across = FVector::CrossProduct(FVector::UpVector, Along).GetSafeNormal(1.e-6, FVector::RightVector);
	Made->SetWorldLocationAndRotation(At, FRotationMatrix::MakeFromXY(Along, Across).ToQuat());
	return Made;
}

USomaSpoutComponent* USomaSpoutComponent::StandOf(AActor* Owner, FVector At, FVector Toward, float InFlow, float InSpeed, const FSomaLiquid& InLiquid, float InWidth)
{
	USomaSpoutComponent* Made = Stand(Owner, At, Toward, InFlow, InSpeed, InWidth);
	if (Made)
	{
		Made->Preset = ESomaLiquidPreset::Custom;
		Made->Liquid = InLiquid;
	}
	return Made;
}

ESomaLiquidPreset USomaSpoutComponent::Which() const
{
	return LiquidAsset || (Preset == ESomaLiquidPreset::ByThickness && !Material) ? ESomaLiquidPreset::Custom : Preset;
}

FSomaLiquid USomaSpoutComponent::GetLiquid() const
{
	const bool bGoesOver = PartInto > 0.f && Which() != ESomaLiquidPreset::ByThickness;
	return bGoesOver ? USomaLiquids::Between(Mine(), Into, PartInto) : Mine();
}

FSomaLiquid USomaSpoutComponent::Mine() const
{
	FSomaLiquid Is;
	if (LiquidAsset)
	{
		Is = LiquidAsset->GetLiquid();
	}
	else if (Preset == ESomaLiquidPreset::ByThickness)
	{
		// (with no material to draw it in, water to look at: the look that a look comes with)
		Is.Behaviour = USomaLiquids::BehaviourOfThickness(Thick);
		Is.bLeavesFilm = !Material || WetMaterial || WetOverMaterial;
	}
	else
	{
		Is = Preset == ESomaLiquidPreset::Custom ? Liquid : USomaLiquids::Preset(Preset);
	}
	// (a material set here is used in place of the look's)
	if (Material)
	{
		Is.Material = Material;
	}
	if (WetMaterial)
	{
		Is.WetMaterial = WetMaterial;
	}
	if (WetOverMaterial)
	{
		Is.WetOverMaterial = WetOverMaterial;
	}
	return Is;
}

void USomaSpoutComponent::Stops()
{
	// (What it let out last has yet to run out of the pipe and fall. If that is put away it is woken for it, so that nobody comes by later and sees it end.)
	if (USomaFluidComponent* Fluid = bRuns ? ToldTo.Get() : nullptr)
	{
		Fluid->Wake(FBox::BuildAABB(GetComponentLocation(), FVector(1.0)));
	}
	bRuns = false;
}

bool USomaSpoutComponent::Chill_Implementation(const FSomaCold& Cold)
{
	if (Cold.Much < 0.f && Frozen <= 0.f)
	{
		return false;
	}
	// (its mouth, and a little way out of it: it may lie in a wall, where nothing blows)
	const FVector At = GetComponentLocation();
	const FSomaColdReach Reaches(Cold);
	const float Gets = FMath::Max(Reaches.At(At), Reaches.At(At + GetComponentTransform().GetUnitAxis(EAxis::X) * 5.0)) * Cold.Much;
	if (Gets == 0.f)
	{
		return false;
	}
	Frozen = FMath::Clamp(Frozen + Gets * (Gets > 0.f ? Mine().Behaviour.Freezes : 1.f), 0.f, 1.f);
	StaysFrozen = Gets > 0.f ? FMath::Max(StaysFrozen, Cold.StaysFor * Frozen) : StaysFrozen * Frozen;
	ThawsIn = Gets > 0.f ? FMath::Max(Cold.ThawsIn, 0.05f) : ThawsIn;
	return true;
}

void USomaSpoutComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
	USomaColds::Answers(this);
#if WITH_EDITORONLY_DATA
	// Its mouth, and the way its stream takes in its first second if nothing is under it, with a head on it for each quarter of one. Faint: it doesn't pour yet.
	USomaLiquidOutlineComponent::Shows(*this, Outline, GetLiquid().Look, [Pace = double(Speed), Section = double(Flow) / FMath::Max(double(Speed), 1.0), Wide = double(Width), bWaits = !bPours](const FTransform& Stands, USomaLiquidOutlineComponent::FLines& Out)
	{
		const FVector At = Stands.GetLocation(), Along = Stands.GetUnitAxis(EAxis::X), Across = Stands.GetUnitAxis(EAxis::Y), Over = Stands.GetUnitAxis(EAxis::Z);
		TArray<FVector> Mouth;
		if (Wide > 0.0)
		{
			const FVector Side = Across * (0.5 * Wide), Up = Over * (0.5 * Section / Wide);
			Mouth = { At + Side + Up, At - Side + Up, At - Side - Up, At + Side - Up };
		}
		else
		{
			const double Radius = FMath::Sqrt(Section / UE_DOUBLE_PI);
			for (int32 i = 0; i < 16; ++i)
			{
				Mouth.Add(At + (Across * FMath::Cos(UE_DOUBLE_TWO_PI * i / 16.0) + Over * FMath::Sin(UE_DOUBLE_TWO_PI * i / 16.0)) * Radius);
			}
		}
		Out.Around(Mouth, bWaits);
		// (loose liquid falls so, whatever the world's own gravity is)
		const FVector Falls(0.0, 0.0, -980.0);
		const auto After = [&](double Seconds) { return Along * (Pace * Seconds) + Falls * (0.5 * Seconds * Seconds); };
		constexpr int32 Parts = 40;
		for (int32 i = 0; i < Parts; ++i)
		{
			const FVector From = After(double(i) / Parts), To = After(double(i + 1) / Parts);
			Out.Add(At + From, At + To, bWaits);
			if (Wide > 0.0)
			{
				Out.Add(Mouth[0] + From, Mouth[0] + To, true);
				Out.Add(Mouth[1] + From, Mouth[1] + To, true);
			}
			if ((i + 1) % (Parts / 4) == 0)
			{
				const FVector Goes = (To - From).GetSafeNormal(), Size = Goes * FMath::Clamp(0.15 * To.Size(), 3.0, 15.0);
				FVector Left, Up;
				Goes.FindBestAxisVectors(Left, Up);
				for (const FVector& Side : { Left, -Left, Up, -Up })
				{
					Out.Add(At + To, At + To - Size + Side * (0.4 * Size.Size()), bWaits);
				}
			}
		}
	});
#endif
}

void USomaSpoutComponent::OnUnregister()
{
	Stops();
	USomaColds::Answers(this, false);
	Super::OnUnregister();
}

void USomaSpoutComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
#if WITH_EDITORONLY_DATA
	if (Outline)
	{
		Outline->DestroyComponent();
		Outline = nullptr;
	}
#endif
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void USomaSpoutComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (DeltaTime <= 0.f)
	{
		return;
	}
	if (StaysFrozen > 0.f)
	{
		StaysFrozen = FMath::Max(StaysFrozen - DeltaTime, 0.f);
	}
	else if (Frozen > 0.f)
	{
		Frozen = FMath::Max(Frozen - DeltaTime / ThawsIn, 0.f);
	}
	if (!bPours || Flow <= 0.f)
	{
		Stops();
		return;
	}
	USomaFluidComponent* Fluid = IsValid(PoursInto) && PoursInto->IsRegistered() ? PoursInto.Get() : USomaFluidComponent::Of(this);
	if (!Fluid)
	{
		return;
	}
	// Its liquid. The world's loose liquid is told of it when it is first poured and when its description here
	// has changed, not every frame: so a number of that liquid changed from elsewhere while the game runs
	// (USomaFluidComponent::SetLiquid, the console's soma.Liquid) stays changed.
	const FSomaLiquid Pours = Mine();
	if (ToldTo.Get() != Fluid)
	{
		ToldIntoNumber = INDEX_NONE;
	}
	if (ToldTo.Get() != Fluid || ToldNumber == INDEX_NONE || !USomaLiquids::Same(Pours, Told))
	{
		if (Which() == ESomaLiquidPreset::ByThickness)
		{
			ToldNumber = Fluid->AddLiquid(Thick, Material);
			if ((WetMaterial || WetOverMaterial) && !Fluid->HasFilm(ToldNumber))
			{
				Fluid->SetLiquidFilm(ToldNumber, WetMaterial, WetOverMaterial);
			}
		}
		else
		{
			ToldNumber = Fluid->AddLiquidOf(Pours);
		}
		Told = Pours;
		if (ToldTo.Get() != Fluid)
		{
			LeavesAt = 0.0;
		}
		ToldTo = Fluid;
	}
	int32 Number = ToldNumber;
	double Viscous = double(Pours.Behaviour.Viscosity);
	if (PartInto > 0.f && Which() != ESomaLiquidPreset::ByThickness)
	{
		// (and the one it goes over into: what leaves now is part way between the two)
		if (ToldIntoNumber == INDEX_NONE || !USomaLiquids::Same(Into, ToldInto))
		{
			ToldIntoNumber = Fluid->AddLiquidOf(Into);
			ToldInto = Into;
		}
		Number = Fluid->AddBetween(ToldNumber, ToldIntoNumber, PartInto);
		Viscous = double(USomaLiquids::Between(Pours, Into, PartInto).Behaviour.Viscosity);
	}
	const float Each = Fluid->GetParticleVolume();
	// The colder its mouth, the thicker is what comes out of it, and the slower: from a stream to something that creeps. Frozen shut it lets nothing out, and what hangs from it hangs on there.
	const float Open = 1.f - Frozen * FMath::Clamp(Pours.Behaviour.Hardens, 0.f, 1.f);
	if (Open < 0.03f)
	{
		Stops();
		Fluid->HoldFrozen(GetComponentLocation(), float(FMath::Max(0.5 * double(Width), FMath::Sqrt(double(Flow) / FMath::Max(double(Speed), 1.0) / UE_DOUBLE_PI))) + 1.f);
		return;
	}
	const float Runs = Flow * Open;
	const double Pace = FMath::Max(double(Speed), 1.0) * double(Open);
	if (Frozen > 0.f)
	{
		Viscous = double(USomaLiquids::ViscosityWhenCold(Pours.Behaviour, Frozen));
	}
	// How much room the liquid takes up across its way as it leaves: a round mouth, or a slot as wide as the sheet.
	const double Section = double(Runs) / Pace;
	const double Deep = Width > 0.f ? Section / double(Width) : 0.0;
	// How unsteady it leaves. Liquid comes out of a mouth turbulent when it is fast and wide enough for how thin it
	// is (the pace times the width over the viscosity, its Reynolds number, past a few thousand). Its pace and its
	// way then waver by some hundredths of the pace (0.16 of that number to the power of -1/8: 0.04 for a hose):
	// part of that is each bit of liquid's own, part is shared by what leaves within a dozen widths of stream, part
	// by all that leaves within a third of a second. So a jet is not one frozen arc: it ripples and snakes as it
	// flies, and where it lands moves about. Honey and oil, and anything slow, leave as steady as glass.
	const double Size = Width > 0.f ? 2.0 * Deep : 2.0 * FMath::Sqrt(Section / UE_DOUBLE_PI);
	const double Reynolds = Pace * Size / FMath::Max(Viscous, 1.e-4);
	const double Rough = double(Wavers) * 0.16 * FMath::Pow(FMath::Max(Reynolds, 1.0), -0.125) * FMath::SmoothStep(2000.0, 4000.0, Reynolds);
	// A round stream leaves packed as balls pack (Packs): in straight files along it, as many as fill the mouth, half of
	// them a half ball behind the rest, and as far behind one another as the flow sets them. So the stream is whole and
	// even from the mouth on, with a smooth side, whatever its width. (Each let out at its own
	// place in the mouth and its own moment, they lay in spirals, and a jet was drawn as if it were plaited; and what is
	// uneven along a jet, the liquid's own pull draws into knots.)
	const double Spaced = FMath::Pow(double(Each), 1.0 / 3.0);
	// (what is too thin for its particles comes out as single drops, which from a few metres off is nothing at all)
	const double Thinnest = Width > 0.f ? Spaced / 3.0 : Spaced, Leaves = Width > 0.f ? Deep : Size;
	if (Leaves < Thinnest && !bSaidThin)
	{
		bSaidThin = true;
		const double Wants = Pace * (Width > 0.f ? Thinnest * double(Width) : UE_DOUBLE_PI * FMath::Square(0.5 * Thinnest));
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: what it pours is %.2f cm thick as it leaves, and the liquid's particles are %.2f cm: it comes out as single drops, not as a %s. For that it takes a Flow of %.0f and more at this Speed (%.0f)"),
			*GetPathName(), Leaves, Spaced, Width > 0.f ? TEXT("sheet") : TEXT("stream"), FMath::CeilToDouble(Wants), Speed);
	}
	if (Width <= 0.f)
	{
		Packs(Section, Spaced);
	}
	// What it lets out is in the world before it leaves: in the pipe behind the mouth, on its way there as the liquid
	// in a pipe goes, straight and at the stream's pace, until its time comes (USomaFluidComponent::AddParticle). There
	// is always as much of it as leaves within the step to come, and as far back of that as a particle feels another.
	// So the stream has no end at the mouth but goes on into the pipe, as a stream does. (Put in as it left, a frame's
	// length at a time, each length had nothing behind it for a frame. Its end was then none of the liquid's, and
	// whatever was done about that, kept from drawing in for a frame, the lengths parted: a jet flew as a row of dashes,
	// a frame long each, and the first began a frame's flight away from the mouth.)
	// It leaves by the liquid's own clock: in frames too long for the liquid's steps the liquid runs slower than the
	// game, and so does what comes out.
	const auto Between = [this, Each, Runs]()
	{
		return double(Width > 0.f ? 1 : FMath::Max(Lies[Layer & 1].Num(), 1)) * double(Each) / double(Runs);
	};
	const double Clock = Fluid->GetClock();
	if (bRuns && RanNumber == Number && RanFlow == Runs && RanSpeed == float(Pace) && Fluid->IsPourAway(GetComponentLocation(), float(0.5 * FMath::Max(Size, double(Width)))))
	{
		// (what it has poured is put away, for nobody sees it: its time stands still, and so does this)
		LeavesAt = Clock + RanAhead;
		return;
	}
	const double Filled = Clock + FMath::Min(double(GetWorld()->GetDeltaSeconds()), 0.1) + 2.0 * Spaced / Pace;
	// (begun, or begun again: with what is at the mouth now; and a flow that is turned up is not waited for)
	LeavesAt = FMath::Clamp(LeavesAt, Clock, Filled + Between());
	const FTransform& Is = GetComponentTransform();
	const FVector Along = Is.GetUnitAxis(EAxis::X), Across = Is.GetUnitAxis(EAxis::Y), Over = Is.GetUnitAxis(EAxis::Z);
	// (a number from the bell curve about 0, 1 wide)
	const auto Bell = [this]()
	{
		const double First = FMath::Max(double(Chance.GetFraction()), 1.e-7), Second = double(Chance.GetFraction());
		return FMath::Sqrt(-2.0 * FMath::Loge(First)) * FMath::Cos(UE_DOUBLE_TWO_PI * Second);
	};
	if (!bChance)
	{
		Chance.Initialize(int32(GetTypeHash(GetName()) ^ 0x51ed270bu));
		WaverQuick = FVector(Bell(), Bell(), Bell());
		WaverSlow = FVector(Bell(), Bell(), Bell());
		bChance = true;
	}
	while (LeavesAt < Filled)
	{
		// (a layer of a round stream, one of a sheet)
		const double Until = LeavesAt - Clock, Takes = Between();
		LeavesAt += Takes;
		FVector Shared = FVector::ZeroVector;
		if (Rough > 0.0)
		{
			// (What leaves together wavers together: a round stream by its layers; the liquid of a sheet shares only the
			// slow part, for a sheet does not snake as one. Most of it is shared, so the stream bunches and snakes over
			// lengths of many widths and stays whole; a little is each bit's own, which ruffles its side. More along its
			// way than across it: a mouth holds the stream's way, and what is across it inside the stream mostly cancels.
			// With twice as much of it, or more of it each bit's own, a jet was all knots and kinked from one frame
			// to the next, and with four times as much it flew in pieces.)
			const double KeepQuick = FMath::Exp(-Takes * Pace / (12.0 * FMath::Max(Size, 0.1))), KeepSlow = FMath::Exp(-Takes / 0.35);
			WaverQuick = WaverQuick * KeepQuick + FVector(Bell(), Bell(), Bell()) * FMath::Sqrt(1.0 - KeepQuick * KeepQuick);
			WaverSlow = WaverSlow * KeepSlow + FVector(Bell(), Bell(), Bell()) * FMath::Sqrt(1.0 - KeepSlow * KeepSlow);
			Shared = WaverSlow * FVector(0.05, 0.04, 0.04) + (Width > 0.f ? FVector::ZeroVector : WaverQuick * FVector(0.18, 0.09, 0.09));
		}
		const TArray<FVector2D>& Row = Lies[Layer & 1];
		const int32 Abreast = Width > 0.f ? 1 : Row.Num();
		for (int32 Place = 0; Place < Abreast; ++Place)
		{
			FVector Off;
			if (Width > 0.f)
			{
				// A sheet: where in the slot each one leaves goes by a sequence that fills it evenly, and when by its
				// turn: together they fill the sheet as full as liquid is.
				const double A = FMath::Frac(0.5 + double(LetOut) * 0.7548776662466927), B = FMath::Frac(0.5 + double(LetOut) * 0.5698402909980532);
				Off = Across * ((A - 0.5) * double(Width)) + Over * ((B - 0.5) * Deep);
			}
			else
			{
				Off = Across * (Row[Place].X * Beside) + Over * (Row[Place].Y * Beside);
				if (Abreast == 1)
				{
					// (A stream no wider than one particle leaves a hair's breadth beside its middle, each on another side. Straight down on a level floor
					// they would else come to lie exactly one on the other, with nothing that pushes any of them aside: a tower that sank into itself,
					// until so many lay in one place that the sums of their pressure broke down, and all the liquid there is with them.)
					Off += (Across * (double(Chance.GetFraction()) - 0.5) + Over * (double(Chance.GetFraction()) - 0.5)) * (0.02 * Spaced);
				}
			}
			++LetOut;
			FVector Sent = Along * Pace;
			if (Rough > 0.0)
			{
				const FVector Wavered = (Shared + FVector(Bell(), Bell(), Bell()) * 0.04) * (Rough * Pace);
				Sent += Along * Wavered.X + Across * Wavered.Y + Over * Wavered.Z;
			}
			Poured += Each;
			const FVector Begins = Is.GetLocation() + Off - Sent * Until;
			if (!(Frozen > 0.f ? Fluid->AddFrozen(Number, Begins, Sent, Frozen, StaysFrozen, false, float(Until)) : Fluid->AddParticle(Number, Begins, Sent, float(Until))))
			{
				Spilt += Each;
			}
		}
		++Layer;
	}
	bRuns = true;
	RanNumber = Number;
	RanFlow = Runs;
	RanSpeed = float(Pace);
	RanAhead = LeavesAt - Clock;
}

void USomaSpoutComponent::Packs(double Section, double Spaced)
{
	// Balls packed as close as they go lie in straight files, each ball touching the next. The files run along the stream,
	// every one with others round it that have their balls beside its gaps: so there is no level across the stream at which it
	// can come apart. As it falls it goes faster and is drawn out, and the files move in on one another: the stream gets
	// thinner and stays whole. (With the balls in level layers across the stream, six round each, the layers came apart one from
	// the next instead, as a crystal cleaves: a stream of anything was all beads and cuts a few centimetres down.)
	// Seen from its end, the files stand at the corners and in the middle of rectangles one by the root of two, those in
	// the middle half a ball further on. What the mouth lets by is what lies within a round of its size; where its middle
	// lies among them, and just how wide the round is taken, is chosen so that as many are let by as fill the mouth, as many
	// of the one kind as of the other, and evenly about its middle. What is left over is made up by how far apart they lie.
	// (The mouth is packed afresh when it has come to be a good deal wider or narrower, not each time it is a little.)
	const double Oblong = UE_DOUBLE_SQRT_2;
	const double Wanted = FMath::Max(Section / (1.7818 * Spaced * Spaced), 0.3);
	if (Lies[0].Num() == 0 || FMath::Abs(Wanted / FMath::Max(PackedFor, 1.e-3) - 1.0) > 0.04)
	{
		PackedFor = Wanted;
		Lies[0] = Lies[1] = { FVector2D::ZeroVector };
		if (Wanted >= 0.75)
		{
			const double Round = FMath::Sqrt(Wanted * Oblong / UE_DOUBLE_PI);
			const FVector2D Middles[] = { FVector2D(0.0, 0.0), FVector2D(0.5 * Oblong, 0.0), FVector2D(0.0, 0.5), FVector2D(0.25 * Oblong, 0.25), FVector2D(0.25 * Oblong, 0.0) };
			double Best = UE_BIG_NUMBER;
			for (const FVector2D& Middle : Middles)
			{
				for (int32 Try = 0; Try < 23; ++Try)
				{
					const double Cut = (0.8 + 0.02 * double(Try)) * Round;
					const int32 Reaches = int32(Cut) + 3;
					TArray<FVector2D> Two[2];
					FVector2D Leans = FVector2D::ZeroVector;
					for (int32 Of = 0; Of < 2; ++Of)
					{
						for (int32 v = -Reaches; v <= Reaches; ++v)
						{
							for (int32 u = -Reaches; u <= Reaches; ++u)
							{
								const FVector2D At = FVector2D(Oblong * (double(u) + 0.5 * double(Of)), double(v) + 0.5 * double(Of)) - Middle;
								if (At.SizeSquared() < Cut * Cut)
								{
									Two[Of].Add(At);
									Leans += At;
								}
							}
						}
					}
					if (Two[0].Num() == 0 || Two[1].Num() == 0)
					{
						continue;
					}
					const double Both = double(Two[0].Num() + Two[1].Num());
					const double Off = FMath::Abs(0.5 * Both - Wanted) + 0.25 * FMath::Abs(double(Two[0].Num() - Two[1].Num())) + 2.0 * Leans.SizeSquared() / (Both * Both);
					if (Off < Best)
					{
						Best = Off;
						Lies[0] = MoveTemp(Two[0]);
						Lies[1] = MoveTemp(Two[1]);
					}
				}
			}
		}
	}
	Beside = FMath::Sqrt(Section / (Oblong * 0.5 * double(Lies[0].Num() + Lies[1].Num())));
}
