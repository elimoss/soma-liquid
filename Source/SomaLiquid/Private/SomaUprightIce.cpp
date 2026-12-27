#include "SomaUprightIce.h"

#include "SomaUprightSheet.h"

namespace
{
	/** How ragged its rim is, how unevenly it thaws, and so long before it gives way it cracks (s): as the ice of a pool in a floor comes (USomaPoolIceComponent). */
	constexpr double SomaUprightRagged = 0.6, SomaUprightUneven = 0.09;
	constexpr float SomaUprightWarns = 1.6f;
	/** Not set yet, for the material. */
	constexpr float SomaUprightNotYet = 1.e9f;
}

void FSomaUprightIce::Fits(const FSomaUprightSheet& Of)
{
	const int32 Num = Of.GetNumY() * Of.GetNumZ();
	if (NumY == Of.GetNumY() && NumZ == Of.GetNumZ() && Cold.Num() == Num)
	{
		return;
	}
	NumY = Of.GetNumY();
	NumZ = Of.GetNumZ();
	Cold.Init(0.f, Num);
	Stays.Init(0.f, Num);
	SetAt.Init(SomaUprightNotYet, Num);
	Is.Init(0, Num);
	Solid = 0.0;
	bAny = false;
	bChanged = true;
}

bool FSomaUprightIce::TakesChange()
{
	const bool bWas = bChanged;
	bChanged = false;
	return bWas;
}

void FSomaUprightIce::Forgets(FSomaUprightSheet& Of)
{
	Cold.Reset();
	NumY = NumZ = 0;
	Of.Stiff.Reset();
	Fits(Of);
	// (nor is what it had still to tell any of the next ice's)
	for (int32 n = 0; n < 3; ++n)
	{
		SumOf[n] = 0;
		SumAt[n] = FVector::ZeroVector;
	}
}

void FSomaUprightIce::Does(ESomaIce What, int32 Place, const FSomaUprightSheet& Of)
{
	const int32 I = Place % NumY, J = Place / NumY;
	SumAt[int32(What)] += FVector(0.0, double(I) * Of.GetStepY() - 0.5 * Of.GetWide(), double(J) * Of.GetStepZ());
	++SumOf[int32(What)];
}

bool FSomaUprightIce::TakesNews(ESomaIce What, int32& OutPlaces, FVector& OutAt)
{
	const int32 n = int32(What);
	if (SumOf[n] == 0)
	{
		return false;
	}
	OutPlaces = SumOf[n];
	OutAt = SumAt[n] / double(SumOf[n]);
	SumOf[n] = 0;
	SumAt[n] = FVector::ZeroVector;
	return true;
}

bool FSomaUprightIce::Takes(const FSomaCold& By, const FTransform& Stands, FSomaUprightSheet& Of, double Readily, bool bHardens, double Now)
{
	Fits(Of);
	const FSomaColdReach Reach(By);
	const double Much = double(By.Much) * (By.Much > 0.f ? Readily : 1.0);
	bool bTook = false;
	for (int32 J = 0; J < NumZ; ++J)
	{
		for (int32 I = 0; I < NumY; ++I)
		{
			const int32 k = J * NumY + I;
			if (!Of.IsThere(k) || (Much < 0.0 && Cold[k] <= 0.f))
			{
				continue;
			}
			const double Y = double(I) * Of.GetStepY() - 0.5 * Of.GetWide(), Z = double(J) * Of.GetStepZ();
			const double Share = double(Reach.At(Stands.TransformPosition(FVector(Of.HighAt(Y, Z), Y, Z))));
			if (Share <= 0.0)
			{
				continue;
			}
			bTook = true;
			float& Here = Cold[k];
			uint8& What = Is[k];
			if (Much < 0.0)
			{
				Here = FMath::Max(Here + float(Much * Share), 0.f);
				if ((What & IsSolid) && Here < 0.7f)
				{
					What = Melts;
					Does(ESomaIce::Gives, k, Of);
				}
				continue;
			}
			// (its rim runs out in tongues: where it is thin anyway it is thinner here and thicker there, always the same at the same place)
			const FVector2D On(Y / 21.0, Z / 21.0);
			const double Uneven = double(FMath::PerlinNoise2D(On)) + 0.5 * double(FMath::PerlinNoise2D(On * 2.3 + FVector2D(3.7, 9.1)));
			Here = FMath::Min(Here + float(Much * FMath::Max(Share * (1.0 + 1.6 * SomaUprightRagged * Uneven * (1.0 - Share)), 0.0)), 1.f);
			What |= Chilled;
			ThawsIn = FMath::Max(By.ThawsIn, 0.05f);
			if (Here < 1.f)
			{
				continue;
			}
			if (bHardens && !(What & IsSolid))
			{
				SetAt[k] = float(Now);
				Does(ESomaIce::Sets, k, Of);
			}
			Stays[k] = FMath::Max(Stays[k], By.StaysFor * float(1.0 + SomaUprightUneven * Uneven));
			What = uint8((bHardens ? IsSolid : Stiff) | Chilled);
		}
	}
	bAny |= bTook;
	bChanged |= bTook;
	return bTook;
}

void FSomaUprightIce::Breaks(double Aside, double Up, double Radius, FSomaUprightSheet& Of)
{
	if (!bAny)
	{
		return;
	}
	const double Y = Aside + 0.5 * Of.GetWide();
	const int32 I0 = FMath::Max(FMath::CeilToInt32((Y - Radius) / Of.GetStepY()), 0), I1 = FMath::Min(FMath::FloorToInt32((Y + Radius) / Of.GetStepY()), NumY - 1);
	const int32 J0 = FMath::Max(FMath::CeilToInt32((Up - Radius) / Of.GetStepZ()), 0), J1 = FMath::Min(FMath::FloorToInt32((Up + Radius) / Of.GetStepZ()), NumZ - 1);
	for (int32 J = J0; J <= J1; ++J)
	{
		for (int32 I = I0; I <= I1; ++I)
		{
			const int32 k = J * NumY + I;
			if (Cold[k] <= 0.f || FMath::Square(double(I) * Of.GetStepY() - Y) + FMath::Square(double(J) * Of.GetStepZ() - Up) > Radius * Radius)
			{
				continue;
			}
			if (Is[k] & IsSolid)
			{
				Does(ESomaIce::Gives, k, Of);
			}
			Cold[k] = 0.f;
			Is[k] = 0;
			bChanged = true;
		}
	}
}

void FSomaUprightIce::Goes(double Seconds, FSomaUprightSheet& Of)
{
	if (!bAny)
	{
		return;
	}
	Fits(Of);
	const float Dt = float(Seconds), Melted = Dt / ThawsIn;
	int32 Hard = 0, All = 0;
	// (the last of it has to be taken off the picture too)
	bChanged = true;
	bAny = false;
	Of.Stiff.SetNumZeroed(NumY * NumZ);
	for (int32 k = 0; k < Cold.Num(); ++k)
	{
		All += Of.IsThere(k) ? 1 : 0;
		if (Cold[k] <= 0.f)
		{
			Is[k] = 0;
			SetAt[k] = SomaUprightNotYet;
			Of.Stiff[k] = 0.f;
			continue;
		}
		bAny = true;
		uint8& What = Is[k];
		const bool bMore = (What & Chilled) != 0;
		What &= uint8(~Chilled);
		if (What & (IsSolid | Stiff))
		{
			Stays[k] -= bMore ? 0.f : Dt;
			if (Stays[k] <= 0.f)
			{
				if (What & IsSolid)
				{
					Does(ESomaIce::Gives, k, Of);
				}
				What = (What & IsSolid) ? uint8(Melts) : uint8(0);
				Stays[k] = 0.f;
			}
			else if ((What & IsSolid) && Stays[k] < SomaUprightWarns && !(What & Cracked))
			{
				What |= Cracked;
				Does(ESomaIce::Cracks, k, Of);
			}
		}
		else if (!bMore)
		{
			Cold[k] = FMath::Max(Cold[k] - Melted, 0.f);
		}
		Hard += (What & IsSolid) ? 1 : 0;
		// (what is no more than thick by it goes the slower, and never stands still)
		Of.Stiff[k] = (What & IsSolid) ? 1.f : FMath::Min(Cold[k], 0.95f);
	}
	Solid = double(Hard) / double(FMath::Max(All, 1));
	if (!bAny)
	{
		Of.Stiff.Reset();
	}
}

double FSomaUprightIce::At(double Aside, double Up, const FSomaUprightSheet& Of) const
{
	if (!bAny || Cold.Num() != Of.GetNumY() * Of.GetNumZ())
	{
		return 0.0;
	}
	const double Y = (Aside + 0.5 * Of.GetWide()) / Of.GetStepY(), Z = Up / Of.GetStepZ();
	if (Y < 0.0 || Z < 0.0 || Y > double(NumY - 1) || Z > double(NumZ - 1))
	{
		return 0.0;
	}
	return double(Cold[FMath::Min(FMath::RoundToInt32(Z), NumZ - 1) * NumY + FMath::Min(FMath::RoundToInt32(Y), NumY - 1)]);
}

bool FSomaUprightIce::IsSolidAt(double Aside, double Up, const FSomaUprightSheet& Of) const
{
	const double Y = (Aside + 0.5 * Of.GetWide()) / Of.GetStepY(), Z = Up / Of.GetStepZ();
	return bAny && Cold.Num() == Of.GetNumY() * Of.GetNumZ() && Y >= 0.0 && Z >= 0.0 && Y <= double(NumY - 1) && Z <= double(NumZ - 1)
		&& (Is[FMath::Min(FMath::RoundToInt32(Z), NumZ - 1) * NumY + FMath::Min(FMath::RoundToInt32(Y), NumY - 1)] & IsSolid) != 0;
}

void FSomaUprightIce::Paints(const FSomaUprightMesh& On, const FSomaUprightSheet& Of, TArray<FColor>& OutSays, TArray<FVector2D>& OutFroze)
{
	const int32 Num = On.Corners.Num();
	OutSays.SetNumUninitialized(Num);
	OutFroze.SetNumUninitialized(Num);
	if (Cold.Num() != Of.GetNumY() * Of.GetNumZ())
	{
		FMemory::Memzero(OutSays.GetData(), Num * sizeof(FColor));
		FMemory::Memzero(OutFroze.GetData(), Num * sizeof(FVector2D));
		return;
	}
	// It is known place by place, and so what is solid ends in steps. What is seen of it is to end in a round line: each place is drawn by how much of what lies round it is solid or has given way, the nearest counting most
	// (1 4 6 4 1 each way). The stone round the opening doesn't count.
	const auto Rounds = [this, &Of](TFunctionRef<FVector3f(int32)> From, TArray<FVector3f>& To)
	{
		static constexpr float Shares[5] = { 1.f, 4.f, 6.f, 4.f, 1.f };
		Scratch.SetNumUninitialized(NumY * NumZ);
		To.SetNumUninitialized(NumY * NumZ);
		TArray<float, TInlineAllocator<4096>> Weighs;
		Weighs.SetNumUninitialized(NumY * NumZ);
		for (int32 J = 0; J < NumZ; ++J)
		{
			for (int32 I = 0; I < NumY; ++I)
			{
				FVector3f Sum = FVector3f::ZeroVector;
				float Of1 = 0.f;
				for (int32 n = FMath::Max(-2, -I); n <= FMath::Min(2, NumY - 1 - I); ++n)
				{
					const int32 k = J * NumY + I + n;
					if (Of.IsThere(k))
					{
						Sum += From(k) * Shares[n + 2];
						Of1 += Shares[n + 2];
					}
				}
				Scratch[J * NumY + I] = Sum;
				Weighs[J * NumY + I] = Of1;
			}
		}
		for (int32 J = 0; J < NumZ; ++J)
		{
			for (int32 I = 0; I < NumY; ++I)
			{
				FVector3f Sum = FVector3f::ZeroVector;
				float Of1 = 0.f;
				for (int32 n = FMath::Max(-2, -J); n <= FMath::Min(2, NumZ - 1 - J); ++n)
				{
					Sum += Scratch[(J + n) * NumY + I] * Shares[n + 2];
					Of1 += Weighs[(J + n) * NumY + I] * Shares[n + 2];
				}
				To[J * NumY + I] = Of1 > 0.f ? Sum / Of1 : FVector3f::ZeroVector;
			}
		}
	};
	Rounds([this](int32 k)
	{
		const bool bHard = (Is[k] & IsSolid) != 0, bLoose = (Is[k] & Melts) != 0;
		return FVector3f(bHard ? 1.f : Cold[k], bHard ? FMath::Clamp(1.f - Stays[k] / SomaUprightWarns, 0.f, 1.f) : bLoose ? 1.f : 0.f, bLoose ? 1.f : 0.f);
	}, Drawn);
	const auto Sample = [this, &Of](double Aside, double Up, FVector3f& Out, float& OutSet)
	{
		const double Y = FMath::Clamp((Aside + 0.5 * Of.GetWide()) / Of.GetStepY(), 0.0, double(NumY - 1) - 1.e-6), Z = FMath::Clamp(Up / Of.GetStepZ(), 0.0, double(NumZ - 1) - 1.e-6);
		const int32 I = int32(Y), J = int32(Z), k = J * NumY + I;
		const float Fy = float(Y - double(I)), Fz = float(Z - double(J));
		Out = FMath::Lerp(FMath::Lerp(Drawn[k], Drawn[k + 1], Fy), FMath::Lerp(Drawn[k + NumY], Drawn[k + NumY + 1], Fy), Fz);
		OutSet = FMath::Min(FMath::Min(SetAt[k], SetAt[k + 1]), FMath::Min(SetAt[k + NumY], SetAt[k + NumY + 1]));
	};
	for (int32 c = 0; c < Num; ++c)
	{
		FVector3f Has;
		float Set = 0.f;
		const FVector& At = On.Corners[c];
		Sample(At.Y, At.Z, Has, Set);
		const auto Byte = [](float Share) { return uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Share, 0.f, 1.f))); };
		OutSays[c] = FColor(Byte(Has.X), Byte(Has.Y), Byte(Has.Z), 255);
		OutFroze[c] = FVector2D(double(Set), At.X);
	}
}
