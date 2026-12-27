#include "SomaWetSeams.h"

#include "Components/SkinnedMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "SomaLiquidLog.h"
#include "SomaWetMap.h"
#include "SomaWetMapGpu.h"
#include "TextureResource.h"

static TAutoConsoleVariable<int32> CVarSomaFluidFilmSeams(
	TEXT("soma.FluidFilmSeams"), 0,
	TEXT("1: once a second the log says how far apart the films on two meshes of one body are along the line where these meet (a head, and the neck that it sits on). What is drawn of both is read back for it, and that holds the game up. ")
	TEXT("Has to be set before anything wets them."));

namespace
{
	/** Places along the line are looked at so far apart, and one of the two lies on the other where it is no further off than this (cm). */
	constexpr float SomaWetSeamEvery = 0.5f, SomaWetSeamNear = 0.3f;
	/** Wet by so much a film is as much seen as what is under it (M_SomaLiquidFilmMap). */
	constexpr float SomaWetSeamSeen = 0.475f;

	struct FSomaWetNoted
	{
		TWeakObjectPtr<USkinnedMeshComponent> Mesh;
		TWeakObjectPtr<const USkinnedAsset> Drew;
		FSomaWetMapMesh Is;
		/** Where it meets those that were noted after it: where each place is on its own map and on the other's, and where that is on the body at rest. */
		struct FPlace
		{
			FVector2f Mine;
			FVector2f Theirs;
			FVector3f At;
		};
		TMap<TWeakObjectPtr<USkinnedMeshComponent>, TArray<FPlace>> Meets;
	};

	TArray<TSharedPtr<FSomaWetNoted>>& SomaWetNotes()
	{
		static TArray<TSharedPtr<FSomaWetNoted>> All;
		return All;
	}

	/** Goes along the border of a mesh, and adds each place of it that lies on another mesh. bBack: that other one is the one whose places are Mine. */
	void SomaWetSeamAlong(const FSomaWetMapMesh& From, const FSomaWetMap& FromMap, const FSomaWetMapMesh& To, const FSomaWetMap& ToMap, bool bBack, TArray<FSomaWetNoted::FPlace>& Out)
	{
		// Its border: the sides that one triangle has alone, with all vertices in one place counted as one.
		TMap<FIntVector, int32> Welds;
		TArray<int32> Weld;
		for (const FVector3f& At : From.Rest)
		{
			Weld.Add(Welds.FindOrAdd(FIntVector(FMath::RoundToInt32(100.f * At.X), FMath::RoundToInt32(100.f * At.Y), FMath::RoundToInt32(100.f * At.Z)), Weld.Num()));
		}
		TMap<FIntPoint, int32> Sides;
		const auto SideOf = [&From, &Weld](int32 Corner)
		{
			const int32 A = Weld[int32(From.Triangles[Corner])], B = Weld[int32(From.Triangles[Corner - Corner % 3 + (Corner + 1) % 3])];
			return FIntPoint(FMath::Min(A, B), FMath::Max(A, B));
		};
		for (int32 c = 0; c < From.Triangles.Num(); ++c)
		{
			++Sides.FindOrAdd(SideOf(c));
		}
		const auto Between = [](const auto& Of, int32 A, int32 B, float By) { return Of[A] * (1.f - By) + Of[B] * By; };
		for (int32 c = 0; c < From.Triangles.Num(); ++c)
		{
			const int32 A = int32(From.Triangles[c]), B = int32(From.Triangles[c - c % 3 + (c + 1) % 3]);
			if (Sides[SideOf(c)] != 1 || !FromMap.Shows(A) || !FromMap.Shows(B))
			{
				continue;
			}
			const int32 Num = FMath::Max(FMath::CeilToInt32(FVector3f::Dist(From.Rest[A], From.Rest[B]) / SomaWetSeamEvery), 1);
			for (int32 n = 0; n < Num; ++n)
			{
				const float By = (float(n) + 0.5f) / float(Num);
				const FVector3f At = Between(From.Rest, A, B, By), Faces = Between(From.Faces, A, B, By);
				float Next = SomaWetSeamNear;
				FVector2f There;
				for (int32 t = 0; t + 2 < To.Triangles.Num(); t += 3)
				{
					const int32 V[3] = { int32(To.Triangles[t]), int32(To.Triangles[t + 1]), int32(To.Triangles[t + 2]) };
					const FVector3f P[3] = { To.Rest[V[0]], To.Rest[V[1]], To.Rest[V[2]] };
					if (!ToMap.Shows(V[0]) || !FBox3f(P, 3).ExpandBy(Next).IsInside(At) || FVector3f::CrossProduct(P[1] - P[0], P[2] - P[0]).SizeSquared() < 1.e-8f)
					{
						continue;
					}
					const FVector On = FMath::ClosestPointOnTriangleToPoint(FVector(At), FVector(P[0]), FVector(P[1]), FVector(P[2]));
					const FVector Shares = FMath::ComputeBaryCentric2D(On, FVector(P[0]), FVector(P[1]), FVector(P[2]));
					const float Off = float(FVector::Dist(On, FVector(At)));
					if (Off < Next && ((To.Faces[V[0]] * float(Shares.X) + To.Faces[V[1]] * float(Shares.Y) + To.Faces[V[2]] * float(Shares.Z)) | Faces) > 0.3f)
					{
						Next = Off;
						There = ToMap.PlaceOf(To.SlotOf[t / 3], To.Mirrored[V[0]], To.UV[V[0]] * float(Shares.X) + To.UV[V[1]] * float(Shares.Y) + To.UV[V[2]] * float(Shares.Z));
					}
				}
				if (Next < SomaWetSeamNear)
				{
					const FVector2f Here = FromMap.PlaceOf(From.SlotOf[c / 3], From.Mirrored[A], Between(From.UV, A, B, By));
					Out.Add({ bBack ? There : Here, bBack ? Here : There, At });
				}
			}
		}
	}

	bool SomaWetSeamReads(const FSomaWetMap& Of, TArray<FColor>& Out)
	{
		FReadSurfaceDataFlags How(RCM_UNorm);
		How.SetLinearToGamma(false);
		return Of.GetPicture()->GameThread_GetRenderTargetResource()->ReadPixels(Out, How) && Out.Num() == Of.GetPicture()->SizeX * Of.GetPicture()->SizeY;
	}

	/** How wet a place of the map is with each of the four, as it is drawn: between the four texels next to it. */
	FVector4f SomaWetSeamAt(const TArray<FColor>& Texels, const FIntPoint& Size, const FVector2f& Place)
	{
		const FVector2f In = Place * FVector2f(Size) - FVector2f(0.5f, 0.5f);
		const int32 X = FMath::FloorToInt32(In.X), Y = FMath::FloorToInt32(In.Y);
		FVector4f Is(0.f, 0.f, 0.f, 0.f);
		for (int32 n = 0; n < 4; ++n)
		{
			const FColor& Texel = Texels[FMath::WrapExclusive(Y + n / 2, 0, Size.Y) * Size.X + FMath::WrapExclusive(X + n % 2, 0, Size.X)];
			const float By = (n % 2 ? In.X - float(X) : 1.f - In.X + float(X)) * (n / 2 ? In.Y - float(Y) : 1.f - In.Y + float(Y)) / 255.f;
			Is += FVector4f(float(Texel.R), float(Texel.G), float(Texel.B), float(Texel.A)) * By;
		}
		return Is;
	}

	void SomaWetSeamSays(const FSomaWetNoted& A, const FSomaWetMap& MapA, const FSomaWetNoted& B, const FSomaWetMap& MapB, const TArray<FSomaWetNoted::FPlace>& Places)
	{
		TArray<FColor> Mine, Theirs;
		if (Places.Num() == 0 || !SomaWetSeamReads(MapA, Mine) || !SomaWetSeamReads(MapB, Theirs))
		{
			return;
		}
		double Wet[2] = { 0.0, 0.0 }, Apart = 0.0;
		float Most = 0.f;
		FVector3f MostAt = FVector3f::ZeroVector;
		int32 Alone = 0, Seen = 0;
		const FIntPoint SizeA(MapA.GetPicture()->SizeX, MapA.GetPicture()->SizeY), SizeB(MapB.GetPicture()->SizeX, MapB.GetPicture()->SizeY);
		for (const FSomaWetNoted::FPlace& Place : Places)
		{
			const FVector4f Here = SomaWetSeamAt(Mine, SizeA, Place.Mine), There = SomaWetSeamAt(Theirs, SizeB, Place.Theirs), Off = Here - There;
			const float AllA = Here.X + Here.Y + Here.Z + Here.W, AllB = There.X + There.Y + There.Z + There.W;
			const float Far = FMath::Max(FMath::Max(FMath::Abs(Off.X), FMath::Abs(Off.Y)), FMath::Max(FMath::Abs(Off.Z), FMath::Abs(Off.W)));
			Wet[0] += double(AllA);
			Wet[1] += double(AllB);
			Apart += double(Far);
			MostAt = Far > Most ? Place.At : MostAt;
			Most = FMath::Max(Most, Far);
			Alone += (AllA > SomaWetSeamSeen) != (AllB > SomaWetSeamSeen) ? 1 : 0;
			Seen += AllA > SomaWetSeamSeen || AllB > SomaWetSeamSeen ? 1 : 0;
		}
		TArray<FLinearColor> LooksA, LooksB;
		MapA.GetLooks(LooksA);
		MapB.GetLooks(LooksB);
		int32 Looks = FMath::Abs(LooksA.Num() - LooksB.Num());
		for (int32 i = 0; i < FMath::Min(LooksA.Num(), LooksB.Num()); ++i)
		{
			Looks += LooksA[i].Equals(LooksB[i], 1.e-3f) ? 0 : 1;
		}
		const double Num = double(Places.Num());
		UE_LOG(LogSomaLiquid, Display, TEXT("film seam t=%.1f %s and %s: %d places along it, %.3f and %.3f wet; %.4f apart on average, %.3f at the most (%s); seen at %d of them, at %d on one side alone; %d looks apart"),
			A.Mesh->GetWorld()->GetTimeSeconds(), *GetNameSafe(A.Drew.Get()), *GetNameSafe(B.Drew.Get()), Places.Num(), Wet[0] / Num, Wet[1] / Num, Apart / Num, Most, *MostAt.ToCompactString(), Seen, Alone, Looks);
	}

	void SomaWetSeamsSay()
	{
		TArray<TSharedPtr<FSomaWetNoted>>& All = SomaWetNotes();
		All.RemoveAll([](const TSharedPtr<FSomaWetNoted>& Each) { return !Each->Mesh.IsValid() || !Each->Mesh->GetWorld() || Each->Mesh->GetSkinnedAsset() != Each->Drew.Get(); });
		for (int32 a = 0; a < All.Num(); ++a)
		{
			FSomaWetNoted& A = *All[a];
			for (int32 b = a + 1; b < All.Num(); ++b)
			{
				FSomaWetNoted& B = *All[b];
				const TSharedPtr<FSomaWetMap> MapA = FSomaWetMap::Find(A.Mesh.Get()), MapB = FSomaWetMap::Find(B.Mesh.Get());
				if (!A.Mesh->GetOwner() || A.Mesh->GetOwner() != B.Mesh->GetOwner() || !MapA.IsValid() || !MapB.IsValid() || !MapA->IsReady() || !MapB->IsReady())
				{
					continue;
				}
				TArray<FSomaWetNoted::FPlace>* Places = A.Meets.Find(B.Mesh);
				if (!Places)
				{
					Places = &A.Meets.Add(B.Mesh);
					SomaWetSeamAlong(A.Is, *MapA, B.Is, *MapB, false, *Places);
					SomaWetSeamAlong(B.Is, *MapB, A.Is, *MapA, true, *Places);
					if (Places->Num() == 0)
					{
						UE_LOG(LogSomaLiquid, Display, TEXT("film seam of %s and %s: none, for as they are made no place at the edge of one of them is within %.1f cm of the other"), *GetNameSafe(A.Drew.Get()), *GetNameSafe(B.Drew.Get()), SomaWetSeamNear);
					}
				}
				SomaWetSeamSays(A, *MapA, B, *MapB, *Places);
			}
		}
	}
}

void SomaWetSeams::Notes(USkinnedMeshComponent& Mesh, const FSomaWetMapMesh& Read)
{
	if (CVarSomaFluidFilmSeams.GetValueOnGameThread() == 0)
	{
		return;
	}
	TArray<TSharedPtr<FSomaWetNoted>>& All = SomaWetNotes();
	All.RemoveAll([&Mesh](const TSharedPtr<FSomaWetNoted>& Each) { return Each->Mesh.Get() == &Mesh; });
	const TSharedPtr<FSomaWetNoted> Made = MakeShared<FSomaWetNoted>();
	Made->Mesh = &Mesh;
	Made->Drew = Mesh.GetSkinnedAsset();
	Made->Is = Read;
	All.Add(Made);
	static bool bTells = false;
	if (!bTells)
	{
		bTells = true;
		FTSTicker::GetCoreTicker().AddTicker(TEXT("SomaWetSeams"), 1.f, [](float)
		{
			bTells = CVarSomaFluidFilmSeams.GetValueOnGameThread() != 0;
			if (bTells)
			{
				SomaWetSeamsSay();
			}
			return bTells;
		});
	}
}
