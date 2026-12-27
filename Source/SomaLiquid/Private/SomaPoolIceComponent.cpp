#include "SomaPoolIceComponent.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"

static TAutoConsoleVariable<int32> CVarSomaIceTrace(TEXT("soma.IceTrace"), 0,
	TEXT("1: the ice on each pool writes what it does, some times a second (LogSomaLiquid, 'ice'): how much of it sets, cracks and gives way, how much there is, in how many boxes, and what its work took. ")
	TEXT("2: once a second also a map of it, each sign 20 cm of the pool either way: . liquid, : frost, # solid, x cracked, = as cold as can be and only thick, ~ melting, o what stands in the liquid."));

/** How large a floe is, from middle to middle (m). (SomaLiquidIce.ush draws the same floes: what is a number here is the same number there.) */
static constexpr double SomaFloeSize = 0.27;

/** When a place set that hasn't (the world's seconds): further off than any world gets. */
static constexpr float SomaNotYet = 1.e9f;

static uint32 SomaFloeHash(int32 X, int32 Y)
{
	uint32 Hash = uint32(X) * 0x8da6b343u ^ uint32(Y) * 0xd8163841u;
	Hash ^= Hash >> 13;
	Hash *= 0x5bd1e995u;
	return Hash ^ (Hash >> 15);
}

USomaPoolIceComponent::USomaPoolIceComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetUsingAbsoluteLocation(true);
	SetUsingAbsoluteRotation(true);
	SetUsingAbsoluteScale(true);
	SetCastShadow(false);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	// (solid to all that is solid, as a floor is, and to all that asks what can be seen; the picture's own arm goes through it, or it would be pushed in by a sheet of ice that sets beside it)
	SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	SetCollisionObjectType(ECC_WorldStatic);
	SetCollisionResponseToAllChannels(ECR_Block);
	SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
}

UBodySetup* USomaPoolIceComponent::GetBodySetup()
{
	return Bears;
}

FBoxSphereBounds USomaPoolIceComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBoxSphereBounds Drawn = Super::CalcBounds(LocalToWorld);
	return Boxes.IsValid ? Drawn + FBoxSphereBounds(Boxes.TransformBy(LocalToWorld)) : Drawn;
}

void USomaPoolIceComponent::Begins(USomaLiquidComponent& Of)
{
	Pool = &Of;
	NumX = Of.NumX;
	NumY = Of.NumY;
	TilesX = FMath::Max(FMath::DivideAndRoundUp(NumX - 1, Tile), 1);
	TilesY = FMath::Max(FMath::DivideAndRoundUp(NumY - 1, Tile), 1);
	Cold.Init(0.f, NumX * NumY);
	Stays.Init(0.f, NumX * NumY);
	Is.Init(0, NumX * NumY);
	SetAt.Init(SomaNotYet, NumX * NumY);
	Was.Init(0.f, NumX * NumY);
	KnowsLook = -1;
	Knows();
	if (!Bears)
	{
		Bears = NewObject<UBodySetup>(this, NAME_None, RF_Transient);
		Bears->bGenerateMirroredCollision = false;
		Bears->bDoubleSidedGeometry = true;
		Bears->bNeverNeedsCookedCollisionData = true;
		// (its boxes are all there is of it, also for whoever asks for every face of a thing)
		Bears->CollisionTraceFlag = CTF_UseSimpleAsComplex;
	}
}

void USomaPoolIceComponent::Knows()
{
	const USomaLiquidComponent& Its = *Pool;
	if (KnowsLook == Its.LookStamp && KnowsThick == Its.ThickNow)
	{
		return;
	}
	KnowsLook = Its.LookStamp;
	KnowsThick = Its.ThickNow;
	const FSomaLiquidBehaviour Does1 = Its.Behaves();
	bHardens = Does1.Hardens >= 1.f;
	Readily = FMath::Max(Does1.Freezes, 0.f) * FMath::Max(Its.Freezes, 0.f);
	// (the law by which a pool of a thicker liquid is calmer: USomaLiquidComponent::Wave. The scale of thickness ends at thick honey, and what is colder than that is calmer still by as many times as it is harder to shear)
	const auto Calm = [](float Thick1, float Viscosity) { return 400.f * Thick1 * Thick1 * FMath::Max(Viscosity / 200.f, 1.f); };
	const float Own = Calm(Its.ThickNow, Does1.Viscosity);
	for (int32 n = 0; n <= Colds; ++n)
	{
		FSomaLiquidBehaviour Cooled = Does1;
		Cooled.Viscosity = USomaLiquids::ViscosityWhenCold(Does1, float(n) / float(Colds));
		Thickens[n] = n == 0 ? Its.ThickNow : FMath::Max(USomaLiquids::ThicknessOf(Cooled), Its.ThickNow);
		Slows[n] = FMath::Max(Calm(Thickens[n], Cooled.Viscosity) - Own, 0.f);
	}
}

double USomaPoolIceComponent::FloeAt(int32 I, int32 J, FVector2D& OutMiddle) const
{
	const USomaLiquidComponent& Its = *Pool;
	const FVector2D At = FVector2D(double(I) * Its.StepX, double(J) * Its.StepY) / (100.0 * SomaFloeSize);
	const int32 X = FMath::FloorToInt32(At.X), Y = FMath::FloorToInt32(At.Y);
	double Nearest = 1.e9;
	uint32 Own = 0;
	for (int32 n = 0; n < 9; ++n)
	{
		const int32 Cx = X - 1 + n % 3, Cy = Y - 1 + n / 3;
		const uint32 Hash = SomaFloeHash(Cx, Cy);
		const FVector2D Middle(double(Cx) + 0.12 + 0.76 * double(Hash & 0xffff) / 65535.0, double(Cy) + 0.12 + 0.76 * double(Hash >> 16) / 65535.0);
		if (const double Far = FVector2D::DistSquared(Middle, At); Far < Nearest)
		{
			Nearest = Far;
			Own = Hash;
			OutMiddle = Middle * (100.0 * SomaFloeSize) - FVector2D(Its.HalfX, Its.HalfY);
		}
	}
	return double((Own * 0x9e3779b1u) >> 16) / 65535.0;
}

bool USomaPoolIceComponent::IsDry(int32 i) const
{
	const USomaLiquidComponent& Its = *Pool;
	return !Its.IsPool(i) || (Its.Edge.IsValidIndex(i) && double(Its.Edge[i]) < 0.15 - double(Its.Depth));
}

bool USomaPoolIceComponent::IsKeptOpen(int32 I, int32 J) const
{
	const USomaLiquidComponent& Its = *Pool;
	if (Its.bLies)
	{
		// (what stands in a film stands on the floor under it, and is as free in the frozen film as beside it)
		return false;
	}
	const int32 ReachX = FMath::CeilToInt32(double(KeepsOff) / Its.StepX), ReachY = FMath::CeilToInt32(double(KeepsOff) / Its.StepY);
	for (int32 Jn = FMath::Max(J - ReachY, 0); Jn <= FMath::Min(J + ReachY, NumY - 1); ++Jn)
	{
		for (int32 In = FMath::Max(I - ReachX, 0); In <= FMath::Min(I + ReachX, NumX - 1); ++In)
		{
			if (Its.In[Jn * NumX + In] > 0.f && FMath::Square(double(In - I) * Its.StepX) + FMath::Square(double(Jn - J) * Its.StepY) <= FMath::Square(double(KeepsOff)))
			{
				return true;
			}
		}
	}
	// (a walker moves as a capsule that is wider than the legs in it, and ice that sets within that would throw them out of the liquid)
	const double U = -Its.HalfX + double(I) * Its.StepX, V = -Its.HalfY + double(J) * Its.StepY;
	for (const TWeakObjectPtr<UPrimitiveComponent>& Each : Its.Walkers)
	{
		const UPrimitiveComponent* Comp = Each.Get();
		if (!Comp)
		{
			continue;
		}
		const FVector From = Comp->Bounds.Origin - Its.Middle, Half = Comp->Bounds.BoxExtent;
		constexpr double Beside = 3.0;
		if (From.Z - Half.Z < 0.0 && From.Z + Half.Z > -double(Its.Depth)
			&& FMath::Square(FVector::DotProduct(From, Its.AxisX) - U) + FMath::Square(FVector::DotProduct(From, Its.AxisY) - V) < FMath::Square(FMath::Max(Half.X, Half.Y) + Beside))
		{
			return true;
		}
	}
	return false;
}

bool USomaPoolIceComponent::Takes(const FSomaCold& By)
{
	const USomaLiquidComponent& Its = *Pool;
	// The part of the surface that may be in reach of it, in the pool's own axes.
	const FBox Round = By.GetBox();
	const FVector Middle = Round.GetCenter() - Its.Middle, Half = Round.GetExtent();
	const double U = FVector::DotProduct(Middle, Its.AxisX), V = FVector::DotProduct(Middle, Its.AxisY);
	const double WideU = Half.X * FMath::Abs(Its.AxisX.X) + Half.Y * FMath::Abs(Its.AxisX.Y), WideV = Half.X * FMath::Abs(Its.AxisY.X) + Half.Y * FMath::Abs(Its.AxisY.Y);
	if (FMath::Abs(Middle.Z) > Half.Z + Its.Falls + double(Its.Swell) || FMath::Abs(U) > Its.HalfX + WideU || FMath::Abs(V) > Its.HalfY + WideV)
	{
		return false;
	}
	const int32 FromI = FMath::Max(FMath::FloorToInt32((U - WideU + Its.HalfX) / Its.StepX), 0), ToI = FMath::Min(FMath::CeilToInt32((U + WideU + Its.HalfX) / Its.StepX), NumX - 1);
	const int32 FromJ = FMath::Max(FMath::FloorToInt32((V - WideV + Its.HalfY) / Its.StepY), 0), ToJ = FMath::Min(FMath::CeilToInt32((V + WideV + Its.HalfY) / Its.StepY), NumY - 1);
	Knows();
	const FSomaColdReach Reach(By);
	const UWorld* World = GetWorld();
	const float Now = World ? float(World->GetTimeSeconds()) : 0.f;
	const double Much = double(By.Much) * (By.Much > 0.f ? double(Readily) : 1.0);
	// (what is still liquid is held a little short of solid where something stands in it)
	constexpr float Short = 0.85f;
	bool bTook = false;
	for (int32 J = FromJ; J <= ToJ; ++J)
	{
		for (int32 I = FromI; I <= ToI; ++I)
		{
			const int32 i = J * NumX + I;
			if (IsDry(i) || (Much < 0.0 && Cold[i] <= 0.f))
			{
				continue;
			}
			const double AtU = -Its.HalfX + double(I) * Its.StepX, AtV = -Its.HalfY + double(J) * Its.StepY;
			const double Share = double(Reach.At(Its.Middle + Its.AxisX * AtU + Its.AxisY * AtV + FVector(0.0, 0.0, Its.SurfaceAt(AtU, AtV))));
			if (Share <= 0.0)
			{
				continue;
			}
			float& Here = Cold[i];
			uint8& What = Is[i];
			bTook = true;
			Changed.Add(TileAt(I, J));
			Has.Add(TileAt(I, J));
			if (Much < 0.0)
			{
				Here = FMath::Max(Here + float(Much * Share), 0.f);
				if ((What & Solid) && Here < 0.7f)
				{
					What = Melts;
					bSolidChanged = true;
					Does(ESomaIce::Gives, I, J);
				}
				continue;
			}
			// (its rim runs out in tongues: where it is thin anyway it is thinner here and thicker there, always the same at the same place)
			const FVector2D On(AtU / 21.0, AtV / 21.0);
			const double Uneven1 = double(FMath::PerlinNoise2D(On)) + 0.5 * double(FMath::PerlinNoise2D(On * 2.3 + FVector2D(3.7, 9.1)));
			const double Gets = FMath::Max(Share * (1.0 + 1.6 * double(Ragged) * Uneven1 * (1.0 - Share)), 0.0);
			const float More = Here + float(Much * Gets);
			What |= Chilled;
			ThawsIn = FMath::Max(By.ThawsIn, 0.05f);
			if (More >= 1.f && bHardens && !(What & Solid) && IsKeptOpen(I, J))
			{
				Here = FMath::Max(Here, Short);
				continue;
			}
			Here = FMath::Min(More, 1.f);
			if (Here < 1.f)
			{
				continue;
			}
			if (!bHardens)
			{
				// (it gets no harder than that: it stays so for as long, and here and there a little longer)
				Stays[i] = FMath::Max(Stays[i], By.StaysFor * float(1.0 + double(Uneven) * Uneven1));
				What = Stiff | Chilled;
				continue;
			}
			if (!(What & Solid))
			{
				bSolidChanged = true;
				SetAt[i] = Now;
				Does(ESomaIce::Sets, I, J);
			}
			FVector2D Ignored;
			Stays[i] = FMath::Max(Stays[i], By.StaysFor * float(1.0 + double(Uneven) * (2.0 * FloeAt(I, J, Ignored) - 1.0)));
			What = Solid | Chilled;
		}
	}
	if (bTook && By.Ruffles > 0.f && !Its.bLies && World)
	{
		// The wind that comes with it: puffs here and there under it, a hand to two hands wide, some three dozen a second to a square metre. What is thick already hardly minds them.
		const double Room = 1.e-4 * double(ToI - FromI) * Its.StepX * double(ToJ - FromJ) * Its.StepY;
		Puffs = FMath::Min(Puffs + 36.0 * Room * double(World->GetDeltaSeconds()), 60.0);
		for (; Puffs >= 1.0; Puffs -= 1.0)
		{
			const double AtU = FMath::Lerp(double(FromI), double(ToI), double(Wind.FRand())) * Its.StepX - Its.HalfX, AtV = FMath::Lerp(double(FromJ), double(ToJ), double(Wind.FRand())) * Its.StepY - Its.HalfY;
			const FVector At = Its.Middle + Its.AxisX * AtU + Its.AxisY * AtV + FVector(0.0, 0.0, Its.SurfaceAt(AtU, AtV));
			const float Share = Reach.At(At), Loose = 1.f - FMath::Min(Its.ThickAt(AtU, AtV), 1.f), Wide = Wind.FRandRange(8.f, 18.f);
			if (Share * Loose > 0.02f)
			{
				Pool->Disturb(At, -By.Ruffles * Loose * FMath::Min(2.f * Share, 1.f), Wide);
			}
		}
	}
	return bTook;
}

void USomaPoolIceComponent::Goes(double Dt)
{
	const USomaLiquidComponent& Its = *Pool;
	Knows();
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0, Began = FPlatformTime::Seconds();
	const float Melted = float(Dt) / ThawsIn;
	constexpr float Breaks = 3.f, BreaksIn = 0.35f;
	// (whatever moves about in it breaks it up, where it was ice)
	const float Stirred = bHardens ? 5.f : 1.f;
	int32 Count = 0;
	Rides.Reset();
	for (auto It = Has.CreateIterator(); It; ++It)
	{
		// (a point at the rim of a square is the next one's)
		const int32 Tx = *It % TilesX, Ty = *It / TilesX;
		const int32 ToI = Tx == TilesX - 1 ? NumX : (Tx + 1) * Tile, ToJ = Ty == TilesY - 1 ? NumY : (Ty + 1) * Tile;
		bool bAny = false, bChange = false, bRides = false;
		for (int32 J = Ty * Tile; J < ToJ; ++J)
		{
			for (int32 I = Tx * Tile; I < ToI; ++I)
			{
				const int32 i = J * NumX + I;
				if (Cold[i] <= 0.f)
				{
					Is[i] = 0;
					SetAt[i] = SomaNotYet;
					continue;
				}
				uint8& What = Is[i];
				const bool bMore = (What & Chilled) != 0;
				What &= uint8(~Chilled);
				bRides |= (What & Solid) == 0;
				if (What & Stiff)
				{
					Stays[i] -= bMore ? 0.f : float(Dt);
					if (Stays[i] <= 0.f)
					{
						What = 0;
						Stays[i] = 0.f;
					}
				}
				else if (What & Solid)
				{
					++Count;
					Stays[i] -= bMore ? 0.f : float(Dt);
					if (Its.In[i] > Breaks && Stays[i] > BreaksIn)
					{
						// (somebody has got in under it: they come up through it)
						Stays[i] = BreaksIn;
					}
					if (Stays[i] <= 0.f)
					{
						What = Melts;
						Stays[i] = 0.f;
						bSolidChanged = bChange = true;
						Does(ESomaIce::Gives, I, J);
					}
					else if (Stays[i] < Warns)
					{
						bChange = true;
						if (!(What & Cracked))
						{
							What |= Cracked;
							Does(ESomaIce::Cracks, I, J);
						}
					}
				}
				else if (!bMore)
				{
					Cold[i] = FMath::Max(Cold[i] - Melted * (Its.In[i] > 0.f ? Stirred : 1.f), 0.f);
					bChange = true;
				}
				bAny = true;
			}
		}
		if (bChange)
		{
			Changed.Add(*It);
		}
		if (bRides)
		{
			Rides.Add(*It);
		}
		if (!bAny)
		{
			Changed.Add(*It);
			It.RemoveCurrent();
		}
	}
	Area = float(double(Count) * Its.StepX * Its.StepY);
	Idle = Has.Num() == 0 ? Idle + Dt : 0.0;
	// It goes along with its pool: turned as that is, seen from above, its own middle on the level at rest.
	const FRotator Turned(0.0, Its.AxisX.Rotation().Yaw, 0.0);
	if (!GetComponentLocation().Equals(Its.Middle, 0.01) || !GetComponentRotation().Equals(Turned, 0.01))
	{
		SetWorldLocationAndRotation(Its.Middle, Turned);
	}
	// (what is solid to others is made anew some ten times a second at the most, for that costs more than all the rest)
	if (bSolidChanged && (Now - BuiltAt > 0.09 || Now < BuiltAt))
	{
		BuiltAt = Now;
		bSolidChanged = false;
		Builds();
	}
	if (Now - SaidAt > 0.2 || Now < SaidAt)
	{
		SaidAt = Now;
		bSays = true;
		if (CVarSomaIceTrace.GetValueOnGameThread() > 0 && Has.Num() > 0)
		{
			const double Took = 1000.0 * (FPlatformTime::Seconds() - Began);
			float Least = 0.f, Most = 0.f;
			double Squares = 0.0;
			for (int32 i = 0; i < Is.Num(); ++i)
			{
				if (Is[i] & Solid)
				{
					Least = FMath::Min(Least, Its.High[i]);
					Most = FMath::Max(Most, Its.High[i]);
					Squares += FMath::Square(double(Its.High[i]));
				}
			}
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: ice t=%.2f  %.0f cm2 solid in %d boxes, its waves from %.2f to %.2f cm (%.2f in the mean), %d squares of it; its work took %.2f ms in this frame"), *Its.GetPathName(), Now, Area,
				Bears ? Bears->AggGeom.BoxElems.Num() : 0, Least, Most, Count > 0 ? FMath::Sqrt(Squares / double(Count)) : 0.0, Has.Num(), Took);
		}
	}
	if (CVarSomaIceTrace.GetValueOnGameThread() > 1 && FMath::FloorToInt64(Now) != FMath::FloorToInt64(Now - Dt))
	{
		Maps(Now);
	}
}

void USomaPoolIceComponent::Maps(double Now) const
{
	const USomaLiquidComponent& Its = *Pool;
	constexpr double Sign = 20.0;
	const int32 Nx = FMath::Max(FMath::RoundToInt32(2.0 * Its.HalfX / Sign), 1), Ny = FMath::Max(FMath::RoundToInt32(2.0 * Its.HalfY / Sign), 1);
	UE_LOG(LogSomaLiquid, Display, TEXT("%s: ice map t=%.2f, from its corner on: %.0f cm along %.2f %.2f, and down %.0f cm along %.2f %.2f"), *Its.GetPathName(), Now, 2.0 * Its.HalfX, Its.AxisX.X, Its.AxisX.Y, 2.0 * Its.HalfY, Its.AxisY.X, Its.AxisY.Y);
	for (int32 Y = 0; Y < Ny; ++Y)
	{
		FString Line;
		for (int32 X = 0; X < Nx; ++X)
		{
			const int32 I = FMath::Min(FMath::RoundToInt32((double(X) + 0.5) * Sign / Its.StepX), NumX - 1), J = FMath::Min(FMath::RoundToInt32((double(Y) + 0.5) * Sign / Its.StepY), NumY - 1), i = J * NumX + I;
			Line += Its.In[i] > 0.f ? TEXT("o") : IsDry(i) ? TEXT(" ") : (Is[i] & Solid) ? ((Is[i] & Cracked) ? TEXT("x") : TEXT("#")) : (Is[i] & Stiff) ? TEXT("=") : (Is[i] & Melts) ? TEXT("~") : Cold[i] > 0.05f ? TEXT(":") : TEXT(".");
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("ice map |%s|"), *Line);
	}
}

void USomaPoolIceComponent::Does(ESomaIce What, int32 I, int32 J)
{
	const USomaLiquidComponent& Its = *Pool;
	SumAt[int32(What)] += Its.AxisX * (double(I) * Its.StepX - Its.HalfX) + Its.AxisY * (double(J) * Its.StepY - Its.HalfY);
	++SumOf[int32(What)];
}

void USomaPoolIceComponent::Says(double Now)
{
	USomaLiquidComponent* On = Pool.Get();
	if (!bSays || !On)
	{
		return;
	}
	bSays = false;
	// (All of it is put together before any is told: whoever hears of it may take the pool out of the world, and this with it.)
	struct FNews
	{
		ESomaIce Does;
		FVector At;
		float Much;
	};
	TArray<FNews, TInlineAllocator<3>> News;
	for (int32 n = 0; n < 3; ++n)
	{
		if (SumOf[n] == 0)
		{
			continue;
		}
		const FNews& New = News.Add_GetRef({ ESomaIce(n), On->Middle + SumAt[n] / double(SumOf[n]), float(double(SumOf[n]) * On->StepX * On->StepY) });
		SumAt[n] = FVector::ZeroVector;
		SumOf[n] = 0;
		if (CVarSomaIceTrace.GetValueOnGameThread() > 0)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: ice t=%.2f  %.0f cm2 of it %s at %.0f %.0f"), *On->GetPathName(), Now, New.Much, n == int32(ESomaIce::Sets) ? TEXT("sets") : n == int32(ESomaIce::Cracks) ? TEXT("cracks") : TEXT("gives way"), New.At.X, New.At.Y);
		}
	}
	USomaColds* Tells = USomaColds::Of(this);
	for (const FNews& Each : News)
	{
		if (Tells && IsValid(On))
		{
			Tells->OnIce.Broadcast(On, Each.Does, Each.At, Each.Much);
		}
	}
}

void USomaPoolIceComponent::Holds()
{
	const USomaLiquidComponent& Its = *Pool;
	for (const int32 Each : Has)
	{
		const int32 Tx = Each % TilesX, Ty = Each / TilesX;
		const int32 FromI = Tx * Tile, Wide = (Tx == TilesX - 1 ? NumX : (Tx + 1) * Tile) - FromI, ToJ = Ty == TilesY - 1 ? NumY : (Ty + 1) * Tile;
		for (int32 J = Ty * Tile; J < ToJ; ++J)
		{
			FMemory::Memcpy(&Was[J * NumX + FromI], &Its.High[J * NumX + FromI], Wide * sizeof(float));
		}
	}
}

void USomaPoolIceComponent::Keeps(double Dt)
{
	// The pool has worked its waves out as if it were liquid all over. Where it is solid it is put back to where it was, to the last digit: so it stays as it set, in crests and hollows, and what runs up against it is
	// thrown back. Where it is only cold it has gone as much less far as a liquid that thick would have: what is left of a step is one over one and how much of a wave's pace that takes off in the step.
	USomaLiquidComponent& Its = *Pool;
	if (Its.bStill)
	{
		return;
	}
	float Stops[Colds + 1];
	for (int32 n = 0; n <= Colds; ++n)
	{
		Stops[n] = 1.f - 1.f / (1.f + Slows[n] * float(Dt));
	}
	for (const int32 Each : Has)
	{
		const int32 Tx = Each % TilesX, Ty = Each / TilesX;
		const int32 ToI = Tx == TilesX - 1 ? NumX : (Tx + 1) * Tile, ToJ = Ty == TilesY - 1 ? NumY : (Ty + 1) * Tile;
		for (int32 J = Ty * Tile; J < ToJ; ++J)
		{
			for (int32 I = Tx * Tile; I < ToI; ++I)
			{
				const int32 i = J * NumX + I;
				if (Is[i] & Solid)
				{
					Its.High[i] = Was[i];
					Its.Rising[i] = 0.f;
				}
				else if (Cold[i] > 0.f)
				{
					const float Stop = Stops[FMath::Clamp(FMath::RoundToInt32(Cold[i] * float(Colds)), 0, Colds)];
					Its.High[i] = FMath::Lerp(Its.High[i], Was[i], Stop);
					Its.Rising[i] *= 1.f - Stop;
				}
			}
		}
	}
}

float USomaPoolIceComponent::FrozenAt(double U, double V) const
{
	return Has.Num() > 0 ? float(Pool->Between(Cold, U, V)) : 0.f;
}

bool USomaPoolIceComponent::IsSolidAt(double U, double V) const
{
	if (Has.Num() == 0)
	{
		return false;
	}
	const USomaLiquidComponent& Its = *Pool;
	const int32 I = FMath::Clamp(FMath::RoundToInt32((U + Its.HalfX) / Its.StepX), 0, NumX - 1), J = FMath::Clamp(FMath::RoundToInt32((V + Its.HalfY) / Its.StepY), 0, NumY - 1);
	return (Is[J * NumX + I] & Solid) != 0;
}

void USomaPoolIceComponent::Builds()
{
	TArray<FKBoxElem>& To = Bears->AggGeom.BoxElems;
	const int32 Had = To.Num();
	To.Reset();
	Boxes = FBox(ForceInit);
	if (bBears && !Pool->bLies)
	{
		// (On a sheet that set in the middle of a storm there would be a box to every hand's breadth. All of it is made anew each time some of it sets or goes: so there are no more of them than that can be done with some
		// times a second, and where it takes more to be as exact as asked it is less so.)
		constexpr int32 Most = 300;
		double Off = FMath::Max(double(Exact), 0.1);
		for (int32 Try = 0; Try < 5; ++Try, Off *= 1.8)
		{
			To.Reset();
			Boxes = FBox(ForceInit);
			BuildsWithin(Off, To);
			if (To.Num() <= Most)
			{
				break;
			}
		}
	}
	if (Had > 0 || To.Num() > 0)
	{
		Bears->InvalidatePhysicsData();
		RecreatePhysicsState();
		UpdateBounds();
	}
}

void USomaPoolIceComponent::BuildsWithin(double Off, TArray<FKBoxElem>& To)
{
	// Blocks of a hand's breadth, solid where all of their points are, each with how high its top is and how that leans. Where the sheet is level, as few boxes as cover them, each as long as it can be and then as wide;
	// and where a wave has set in it, a box for each block, tilted as that lies.
	const USomaLiquidComponent& Its = *Pool;
	constexpr double Block = 10.0;
	const int32 PerX = FMath::Max(FMath::RoundToInt32(Block / Its.StepX), 1), PerY = FMath::Max(FMath::RoundToInt32(Block / Its.StepY), 1);
	const int32 Nx = FMath::DivideAndRoundUp(NumX - 1, PerX), Ny = FMath::DivideAndRoundUp(NumY - 1, PerY);
	struct FBlock
	{
		float Top = 0.f;
		float LeansX = 0.f;
		float LeansY = 0.f;
		bool bLeft = false;
		bool bLevel = false;
	};
	TArray<FBlock> Blocks;
	Blocks.SetNum(Nx * Ny);
	const bool bEdge = Its.Edge.Num() == NumX * NumY;
	const float Level = float(0.6 * Off), Same = float(0.4 * Off);
	for (int32 Y = 0; Y < Ny; ++Y)
	{
		for (int32 X = 0; X < Nx; ++X)
		{
			// (at the shore it goes on over what has no liquid in it, or whoever steps onto it from there would step into a gap)
			const int32 FromI = X * PerX, FromJ = Y * PerY, ToI = FMath::Min(FromI + PerX, NumX - 1), ToJ = FMath::Min(FromJ + PerY, NumY - 1);
			const float MidI = 0.5f * float(FromI + ToI), MidJ = 0.5f * float(FromJ + ToJ);
			FBlock& Here = Blocks[Y * Nx + X];
			bool bAll = true;
			int32 Count = 0;
			float Sum = 0.f, SumX = 0.f, SumY = 0.f, SumXX = 0.f, SumYY = 0.f, Least = 1.e9f, Most = -1.e9f;
			for (int32 J = FromJ; bAll && J <= ToJ; ++J)
			{
				for (int32 I = FromI; bAll && I <= ToI; ++I)
				{
					const int32 i = J * NumX + I;
					if ((Is[i] & Solid) == 0)
					{
						bAll = IsDry(i);
						continue;
					}
					const float High1 = Its.High[i] + (bEdge ? Its.Edge[i] : 0.f), Dx = float(I) - MidI, Dy = float(J) - MidJ;
					++Count;
					Sum += High1;
					SumX += High1 * Dx;
					SumY += High1 * Dy;
					SumXX += Dx * Dx;
					SumYY += Dy * Dy;
					Least = FMath::Min(Least, High1);
					Most = FMath::Max(Most, High1);
				}
			}
			if (!bAll || Count == 0)
			{
				continue;
			}
			Here.bLeft = true;
			Here.Top = Sum / float(Count);
			Here.bLevel = Most - Here.Top <= Level && Here.Top - Least <= Level;
			// (what is part shore is taken for level: there are too few points to say how it leans)
			const bool bWhole = Count == (ToI - FromI + 1) * (ToJ - FromJ + 1);
			Here.LeansX = bWhole && SumXX > 0.f ? SumX / SumXX / float(Its.StepX) : 0.f;
			Here.LeansY = bWhole && SumYY > 0.f ? SumY / SumYY / float(Its.StepY) : 0.f;
		}
	}
	const double Deep = FMath::Clamp(double(Thick), 0.5, FMath::Max(double(Its.Depth), 1.0));
	for (int32 Y = 0; Y < Ny; ++Y)
	{
		for (int32 X = 0; X < Nx; ++X)
		{
			const FBlock First = Blocks[Y * Nx + X];
			if (!First.bLeft)
			{
				continue;
			}
			int32 ToX = X + 1, ToY = Y + 1;
			if (First.bLevel)
			{
				const auto Joins = [&Blocks, &First, Same](int32 n) { return Blocks[n].bLeft && Blocks[n].bLevel && FMath::Abs(Blocks[n].Top - First.Top) <= Same; };
				while (ToX < Nx && Joins(Y * Nx + ToX))
				{
					++ToX;
				}
				const auto Whole = [&Joins, Nx, X, ToX](int32 Row)
				{
					for (int32 n = X; n < ToX; ++n)
					{
						if (!Joins(Row * Nx + n))
						{
							return false;
						}
					}
					return true;
				};
				while (ToY < Ny && Whole(ToY))
				{
					++ToY;
				}
			}
			for (int32 Row = Y; Row < ToY; ++Row)
			{
				for (int32 n = X; n < ToX; ++n)
				{
					Blocks[Row * Nx + n].bLeft = false;
				}
			}
			const FVector2D Least(-Its.HalfX + double(X * PerX) * Its.StepX, -Its.HalfY + double(Y * PerY) * Its.StepY);
			const FVector2D Most(-Its.HalfX + double(FMath::Min(ToX * PerX, NumX - 1)) * Its.StepX, -Its.HalfY + double(FMath::Min(ToY * PerY, NumY - 1)) * Its.StepY);
			const FVector2D Wide = Most - Least, Mid = 0.5 * (Least + Most);
			FKBoxElem& Box = To.AddDefaulted_GetRef();
			const double LeansX = First.bLevel ? 0.0 : double(First.LeansX), LeansY = First.bLevel ? 0.0 : double(First.LeansY);
			const FVector Up = FVector(-LeansX, -LeansY, 1.0).GetSafeNormal();
			Box.X = float(Wide.X * FMath::Sqrt(1.0 + LeansX * LeansX));
			Box.Y = float(Wide.Y * FMath::Sqrt(1.0 + LeansY * LeansY));
			Box.Z = float(Deep);
			Box.Rotation = First.bLevel ? FRotator::ZeroRotator : FRotationMatrix::MakeFromZX(Up, FVector::ForwardVector).Rotator();
			Box.Center = FVector(Mid, double(First.Top) + double(Stands)) - Up * (0.5 * Deep);
			Boxes += Box.CalcAABB(FTransform::Identity, 1.f);
		}
	}
}

double USomaPoolIceComponent::LiftAt(double Here) const
{
	// Where there is none it is drawn a little under the liquid, so that none of it is seen there whatever it is drawn in. Frost lies on the surface, and rises out of it as it sets.
	const double Frost = FMath::Lerp(-0.6, 0.15, FMath::Clamp(Here / 0.1, 0.0, 1.0));
	return Pool->bLies ? Frost + 0.15 * Here : Frost + FMath::Max(double(Stands) - 0.15, 0.0) * FMath::SmoothStep(0.35, 1.0, Here);
}

bool USomaPoolIceComponent::HasAtRim(int32 Which, int32 AlongX, int32 AlongY) const
{
	const int32 FromI = Which % TilesX * Tile, FromJ = Which / TilesX * Tile, LastI = FMath::Min(FromI + Tile, NumX) - 1, LastJ = FMath::Min(FromJ + Tile, NumY) - 1;
	const int32 ToI = AlongX < 0 ? FMath::Min(FromI + Rounded, LastI) : LastI, ToJ = AlongY < 0 ? FMath::Min(FromJ + Rounded, LastJ) : LastJ;
	for (int32 J = AlongY > 0 ? FMath::Max(LastJ - Rounded, FromJ) : FromJ; J <= ToJ; ++J)
	{
		for (int32 I = AlongX > 0 ? FMath::Max(LastI - Rounded, FromI) : FromI; I <= ToI; ++I)
		{
			if (Cold[J * NumX + I] > 0.f || Is[J * NumX + I] != 0)
			{
				return true;
			}
		}
	}
	return false;
}

bool USomaPoolIceComponent::DrawTile(int32 Which)
{
	const USomaLiquidComponent& Its = *Pool;
	const int32 Tx = Which % TilesX, Ty = Which / TilesX;
	const int32 FromI = Tx * Tile, FromJ = Ty * Tile, ToI = FMath::Min(FromI + Tile, NumX - 1), ToJ = FMath::Min(FromJ + Tile, NumY - 1);
	const int32 Wide = ToI - FromI + 1, Num = Wide * (ToJ - FromJ + 1);

	// It is known at the points of a grid, and so what is solid ends in steps. What is seen of it is to end in a round line: each point is drawn by how much of what lies round it is solid or has given way, the nearest counting
	// most (1 4 6 4 1 each way; so 256 is all of it). What is dry there doesn't count: at the shore it goes on.
	constexpr int32 Ring = 1, Most = Tile + 1 + 2 * (Ring + Rounded);
	static_assert(Rounded == 2, "the shares below are of five points");
	uint16 Wet[Most][Most], Set[Most][Most], Loose[Most][Most], Rises[Most][Most];
	const int32 Rows = ToJ - FromJ + 1 + 2 * (Ring + Rounded), Cols = Wide + 2 * (Ring + Rounded);
	bool bAny = false;
	for (int32 y = 0; y < Rows; ++y)
	{
		const int32 J = FromJ - Ring - Rounded + y;
		for (int32 x = 0; x < Cols; ++x)
		{
			const int32 I = FromI - Ring - Rounded + x, i = J * NumX + I;
			const bool bOn = I >= 0 && J >= 0 && I < NumX && J < NumY && !IsDry(i);
			const uint8 What = bOn ? Is[i] : 0;
			Wet[y][x] = bOn ? 1 : 0;
			Set[y][x] = (What & Solid) ? 1 : 0;
			Loose[y][x] = (What & Melts) ? 1 : 0;
			Rises[y][x] = (What & Solid) ? 255 : (What & Melts) ? uint16(FMath::Clamp(Cold[i], 0.f, 1.f) * 255.f) : 0;
			bAny |= bOn && Cold[i] > 0.f;
		}
	}
	if (!bAny)
	{
		return false;
	}
	const auto Rounds = [Rows, Cols](uint16 (&Of)[Most][Most])
	{
		for (int32 y = 0; y < Rows; ++y)
		{
			for (int32 x = 0; x < Cols - 4; ++x)
			{
				Of[y][x] = uint16(Of[y][x] + 4 * Of[y][x + 1] + 6 * Of[y][x + 2] + 4 * Of[y][x + 3] + Of[y][x + 4]);
			}
		}
		for (int32 y = 0; y < Rows - 4; ++y)
		{
			for (int32 x = 0; x < Cols - 4; ++x)
			{
				Of[y][x] = uint16(Of[y][x] + 4 * Of[y + 1][x] + 6 * Of[y + 2][x] + 4 * Of[y + 3][x] + Of[y + 4][x]);
			}
		}
	};
	Rounds(Wet);
	Rounds(Set);
	Rounds(Loose);
	Rounds(Rises);
	// (a point's share of them, by its place in the square)
	const auto Share = [FromI, FromJ, &Wet](const uint16 (&Of)[Most][Most], int32 I, int32 J)
	{
		const int32 x = I - FromI + Ring, y = J - FromJ + Ring;
		return float(Of[y][x]) / float(FMath::Max(int32(Wet[y][x]), 1));
	};

	const bool bEdge = Its.Edge.Num() == NumX * NumY;
	const auto High = [this, &Its, &Share, &Rises, bEdge](int32 I, int32 J)
	{
		const int32 i = J * NumX + I;
		const float Round = Share(Rises, I, J) / 255.f;
		double Is1 = double(Its.High[i]) + (bEdge ? double(Its.Edge[i]) : 0.0) + LiftAt(double((Is[i] & Melts) ? Cold[i] : (Is[i] & Solid) ? FMath::Max(Round, 0.6f) : FMath::Max(Cold[i], Round)));
		if (Is[i] & Melts)
		{
			// (a floe that has come loose sinks, tips a little, each its own way)
			FVector2D Middle;
			const double Own = FloeAt(I, J, Middle) * UE_DOUBLE_TWO_PI, Free = 1.0 - double(Cold[i]);
			const FVector2D From = FVector2D(double(I) * Its.StepX - Its.HalfX, double(J) * Its.StepY - Its.HalfY) - Middle;
			Is1 += FMath::Min(Free * 3.0, 1.0) * 0.045 * (From.X * FMath::Cos(Own) + From.Y * FMath::Sin(Own));
		}
		return Is1;
	};
	TArray<FVector> Corners, Normals;
	TArray<FColor> Colours;
	TArray<FVector2D> Froze;
	Corners.SetNumUninitialized(Num);
	Normals.SetNumUninitialized(Num);
	Colours.SetNumUninitialized(Num);
	Froze.SetNumUninitialized(Num);
	for (int32 J = FromJ; J <= ToJ; ++J)
	{
		const int32 Jb = FMath::Max(J - 1, 0), Ja = FMath::Min(J + 1, NumY - 1);
		for (int32 I = FromI; I <= ToI; ++I)
		{
			const int32 Ib = FMath::Max(I - 1, 0), Ia = FMath::Min(I + 1, NumX - 1), i = J * NumX + I, n = (J - FromJ) * Wide + I - FromI;
			const double U = -Its.HalfX + double(I) * Its.StepX, V = -Its.HalfY + double(J) * Its.StepY;
			Corners[n] = FVector(U, V, High(I, J) + Its.SlopeX * U + Its.SlopeY * V);
			Froze[n] = FVector2D(double(SetAt[i]), double(Its.High[i]));
			const float Round = Share(Set, I, J), Goes1 = Share(Loose, I, J);
			// (light falls on it as if its waves were steeper than they are: a swell of a centimetre that no longer moves is hardly seen else)
			const double Steeper = 1.0 + FMath::Max(double(Relief) - 1.0, 0.0) * double(FMath::Min(Round, 1.f));
			Normals[n] = FVector(-Steeper * (High(Ia, J) - High(Ib, J)) / (Its.StepX * double(Ia - Ib)) - Its.SlopeX, -Steeper * (High(I, Ja) - High(I, Jb)) / (Its.StepY * double(Ja - Jb)) - Its.SlopeY, 1.0).GetSafeNormal();
			const float Shown = (Is[i] & Melts) ? Cold[i] : (Is[i] & Solid) ? FMath::Max(Round + Goes1, 0.6f) : FMath::Max(Cold[i], Round);
			const float Cracks = (Is[i] & Solid) ? FMath::Clamp(1.f - Stays[i] / FMath::Max(Warns, 0.01f), 0.f, 1.f) : (Is[i] & Melts) ? 1.f : 0.f;
			const float Given = (Is[i] & Melts) ? FMath::Max(Goes1, 0.6f) : Goes1;
			Colours[n] = FColor(uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Shown, 0.f, 1.f))), uint8(FMath::RoundToInt32(255.f * Cracks)), uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Given, 0.f, 1.f))), 255);
		}
	}
	if (Made.Contains(Which))
	{
		UpdateMeshSection(Which, Corners, Normals, TArray<FVector2D>(), Froze, TArray<FVector2D>(), TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>());
		SetMeshSectionVisible(Which, true);
		return true;
	}
	Made.Add(Which);
	TArray<int32> Triangles;
	TArray<FVector2D> Texture;
	Texture.SetNumUninitialized(Num);
	for (int32 J = FromJ; J <= ToJ; ++J)
	{
		for (int32 I = FromI; I <= ToI; ++I)
		{
			const int32 a = (J - FromJ) * Wide + I - FromI, b = a + Wide, c = a + 1, e = b + 1, i = J * NumX + I;
			Texture[a] = FVector2D(double(I) * Its.StepX, double(J) * Its.StepY) / 100.0;
			if (I == ToI || J == ToJ)
			{
				continue;
			}
			// (as the pool's own surface has them, each seen from above: the two lie on each other)
			if (Its.IsPool(i) || Its.IsPool(i + NumX) || Its.IsPool(i + 1))
			{
				Triangles.Append({ a, b, c });
			}
			if (Its.IsPool(i + 1) || Its.IsPool(i + NumX) || Its.IsPool(i + NumX + 1))
			{
				Triangles.Append({ c, b, e });
			}
		}
	}
	CreateMeshSection(Which, Corners, Triangles, Normals, Texture, Froze, TArray<FVector2D>(), TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
	if (Wears)
	{
		SetMaterial(Which, Wears);
	}
	return true;
}

void USomaPoolIceComponent::Draws(bool bLook)
{
	const USomaLiquidComponent& Its = *Pool;
	if (!Its.bDraws)
	{
		SetVisibility(false);
		return;
	}
	SetVisibility(true);
	if (!Wears || bLook)
	{
		UMaterialInstanceDynamic* Mine = Cast<UMaterialInstanceDynamic>(Wears.Get());
		const bool bShallow = Its.Depth < 20.f;
		if (Material)
		{
			Wears = Material;
		}
		else if (Mine && Mine->Parent && Mine->Parent == USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Ice))
		{
			USomaLiquidMaterials::ApplyLook(Mine, Its.ShownLook(), false, bShallow);
		}
		else if (UMaterialInstanceDynamic* New = USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Ice, Its.ShownLook(), false, bShallow))
		{
			Wears = New;
		}
		else
		{
			// (the plugin's isn't there: a sheet in the pool's own is seen to stand over it, at least)
			Wears = Its.UsedSurface;
		}
		if (UMaterialInstanceDynamic* Now = Material ? nullptr : Cast<UMaterialInstanceDynamic>(Wears.Get()))
		{
			Now->SetScalarParameterValue(TEXT("IceSets"), bHardens ? 1.f : 0.f);
		}
		for (const int32 Each : Made)
		{
			SetMaterial(Each, Wears);
		}
	}
	// (what is not solid goes along with the pool's surface wherever that has moved)
	if (DrawnStamp != Its.SurfaceStamp)
	{
		DrawnStamp = Its.SurfaceStamp;
		Changed.Append(Rides);
	}
	// (a square shows some of what lies at the rim of the next ones too)
	TArray<int32, TInlineAllocator<32>> Next;
	for (const int32 Each : Changed)
	{
		for (int32 Way = 0; Way < 9; ++Way)
		{
			const int32 AlongX = Way % 3 - 1, AlongY = Way / 3 - 1, X = Each % TilesX + AlongX, Y = Each / TilesX + AlongY;
			if (Way != 4 && X >= 0 && Y >= 0 && X < TilesX && Y < TilesY && HasAtRim(Each, AlongX, AlongY))
			{
				Next.Add(Y * TilesX + X);
			}
		}
	}
	Changed.Append(Next);
	for (const int32 Each : Changed)
	{
		if (!DrawTile(Each) && Made.Contains(Each))
		{
			SetMeshSectionVisible(Each, false);
		}
	}
	Changed.Reset();
}
