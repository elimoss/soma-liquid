#include "SomaFluidOrbs.h"

#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "SomaFluidComponent.h"

/** A particle's mark: which orb it is of, and whether it is out of it already, having struck something or come to a stop behind what did. */
static constexpr uint8 SomaOrbWhich = 0x7f, SomaOrbOut = 0x80;

/** One more for that among so many of each. */
template <typename KeyType, typename OneType>
static void SomaOrbCounts(TArray<TPair<KeyType, int32>>& Each, const OneType& One)
{
	TPair<KeyType, int32>* Has = Each.FindByPredicate([&One](const TPair<KeyType, int32>& Is) { return Is.Key == One; });
	if (!Has)
	{
		Has = &Each.Emplace_GetRef(One, 0);
	}
	++Has->Value;
}

uint8 FSomaFluidOrbs::Begins(int32 Liquid, FName Kind, AActor* By, const FVector& Middle, const FVector& Goes, double Radius, double Clock)
{
	if (Orbs.Num() >= int32(SomaOrbWhich))
	{
		return 0;
	}
	uint8 Mark = uint8(1 + Made % int32(SomaOrbWhich));
	while (Orbs.ContainsByPredicate([Mark](const FOrb& Each) { return Each.Mark == Mark; }))
	{
		Mark = uint8(1 + int32(Mark) % int32(SomaOrbWhich));
	}
	FOrb& Orb = Orbs.AddDefaulted_GetRef();
	Orb.Mark = Mark;
	Orb.Number = ++Made;
	Orb.Liquid = Liquid;
	Orb.Kind = Kind;
	Orb.By = By;
	Orb.Radius = Radius;
	Orb.Middle = Middle;
	Orb.Goes = Goes;
	Orb.ThrownAt = Orb.FlewAt = Clock;
	return Mark;
}

int32 FSomaFluidOrbs::Ends(uint8 Mark, int32 Particles)
{
	const int32 Which = Orbs.IndexOfByPredicate([Mark](const FOrb& Each) { return Each.Mark == Mark; });
	if (Which == INDEX_NONE)
	{
		return 0;
	}
	if (Particles <= 0)
	{
		Orbs.RemoveAt(Which);
		return 0;
	}
	Orbs[Which].Particles = Orbs[Which].Flying = Particles;
	Largest = FMath::Max(Largest, Particles);
	return Orbs[Which].Number;
}

void FSomaFluidOrbs::Tells(const FSomaFluidSolver& Sim, const FOrb& Orb, const FStruck& Struck, double Clock, TArray<FSomaOrbStruck>& Out)
{
	AActor* Body = Struck.Body.Get();
	if (Struck.bBody && !Body)
	{
		return;
	}
	FSomaOrbStruck& Says = Out.AddDefaulted_GetRef();
	Says.Orb = Orb.Number;
	Says.Kind = Orb.Kind;
	Says.Liquid = Orb.Liquid;
	Says.By = Orb.By.Get();
	Says.Body = Body;
	int32 Most = 0;
	for (const TPair<TWeakObjectPtr<UPrimitiveComponent>, int32>& Mesh : Struck.Meshes)
	{
		if (Mesh.Value > Most && Mesh.Key.IsValid())
		{
			Most = Mesh.Value;
			Says.Mesh = Mesh.Key.Get();
		}
	}
	TArray<TPair<FName, int32>> Bones = Struck.Bones;
	Bones.Sort([](const TPair<FName, int32>& One, const TPair<FName, int32>& Other) { return One.Value > Other.Value; });
	for (const TPair<FName, int32>& Bone : Bones)
	{
		// (what a few drops of it spattered on it has not struck)
		if (10 * Bone.Value >= Bones[0].Value)
		{
			Says.Bones.Add(Bone.Key);
		}
	}
	Says.Bone = Says.Bones.Num() > 0 ? Says.Bones[0] : FName();
	Says.At = Struck.Places / FMath::Max(double(Struck.Touched), 1.0);
	Says.Faces = Struck.Faces.GetSafeNormal();
	Says.Going = Struck.Came;
	Says.Share = float(FMath::Min(Struck.Stopped / FMath::Max(double(Orb.Particles), 1.0), 1.0));
	Says.Volume = float(Struck.Stopped) * Sim.Volume();
	Says.Flew = float(Struck.Since - Orb.ThrownAt);
	Says.Since = float(Clock - Struck.Since);
}

void FSomaFluidOrbs::Looks(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, const FVector& Origin, double Clock,
	TFunctionRef<FWhere(const FSomaFluidTouch& Touch, const FVector3f& Place, bool bClosely)> WhereIs, TArray<FSomaOrbStruck>& OutStrikes, TArray<FSomaOrbStruck>& OutBursts)
{
	const int32 Count = Sim.Num();
	if (Orbs.Num() == 0 || Sim.Thrown.Num() != Count || Sim.Touches.Num() != Count)
	{
		return;
	}
	const float Lies = Sim.Stands() + 0.5f * Sim.Spacing;
	int32 Of[SomaOrbWhich + 1];
	for (int32& Each : Of)
	{
		Each = INDEX_NONE;
	}
	for (int32 n = 0; n < Orbs.Num(); ++n)
	{
		Of[Orbs[n].Mark] = n;
	}
	// Of each: how many particles there are, how they go and where they are; and how one goes that still flies as the orb did.
	struct FNow
	{
		FVector At = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
		int32 Here = 0;
		/** How many of them touch something, and how many others have been stopped. */
		int32 Touch = 0;
		int32 Behind = 0;
		FVector3f Flies = FVector3f::ZeroVector;
		bool bOneByOne = false;
	};
	TArray<FNow> Now;
	Now.SetNum(Orbs.Num());
	for (int32 n = 0; n < Orbs.Num(); ++n)
	{
		Now[n].Flies = FVector3f(FliesAt(Sim, Orbs[n], Clock));
	}
	for (int32 i = 0; i < Count; ++i)
	{
		const int32 n = Of[Sim.Thrown[i] & SomaOrbWhich];
		if (n == INDEX_NONE)
		{
			// (of none of them, or of one that is forgotten)
			Sim.Thrown[i] = 0;
			continue;
		}
		FNow& Its = Now[n];
		++Its.Here;
		Its.At += FVector(Sim.At[i]);
		Its.Goes += FVector(Sim.Going[i]);
		const bool bTouches = Sim.Touches[i].Solid != INDEX_NONE && Sim.Touches[i].Distance <= Lies;
		Its.Touch += bTouches ? 1 : 0;
		Its.Behind += !bTouches && IsStopped(Sim.Going[i], Its.Flies) ? 1 : 0;
	}
	bool bAny = false;
	for (int32 n = 0; n < Orbs.Num(); ++n)
	{
		FOrb& Orb = Orbs[n];
		FNow& Its = Now[n];
		if (Its.Here == 0)
		{
			continue;
		}
		Orb.bSeen = true;
		if (Orb.Struck.Num() == 0 && Its.Touch == 0 && Its.Behind < Least(Orb))
		{
			Orb.Middle = Its.At / double(Its.Here) + Origin;
			Orb.Goes = Its.Goes / double(Its.Here);
			Orb.FlewAt = Clock;
			continue;
		}
		// (whoever throws it, and what it is thrown out of, is nothing it strikes)
		Its.bOneByOne = Orb.Struck.Num() > 0 || (Clock - Orb.ThrownAt) * double(Its.Flies.Size()) >= 2.0 * Orb.Radius;
		Its.Behind = 0;
		Its.At = FVector::ZeroVector;
		bAny |= Its.bOneByOne;
	}
	for (int32 i = 0; bAny && i < Count; ++i)
	{
		const int32 n = Of[Sim.Thrown[i] & SomaOrbWhich];
		if (n == INDEX_NONE || !Now[n].bOneByOne || (Sim.Thrown[i] & SomaOrbOut) != 0)
		{
			continue;
		}
		FOrb& Orb = Orbs[n];
		const FSomaFluidTouch& Touch = Sim.Touches[i];
		if (Touch.Solid == INDEX_NONE || Touch.Distance > Lies)
		{
			// (what is in front of it has struck something)
			if (IsStopped(Sim.Going[i], Now[n].Flies))
			{
				Sim.Thrown[i] |= SomaOrbOut;
				--Orb.Flying;
				++Now[n].Behind;
				Now[n].At += FVector(Sim.At[i]);
			}
			continue;
		}
		Sim.Thrown[i] |= SomaOrbOut;
		--Orb.Flying;
		const FVector3f Place = Sim.At[i] - Touch.Faces * Touch.Distance;
		const FWhere Is = WhereIs(Touch, Place, false);
		// (a body is struck once; the level again, by what flew on after some of it had burst there)
		FStruck* Struck = Orb.Struck.FindByPredicate([&Is](const FStruck& Each) { return Is.Body ? Each.bBody && Each.Body.Get() == Is.Body : !Each.bBody && !Each.bToldBurst; });
		if (!Struck)
		{
			Struck = &Orb.Struck.AddDefaulted_GetRef();
			Struck->Body = Is.Body;
			Struck->bBody = Is.Body != nullptr;
		}
		if (Struck->Touched % 8 == 0)
		{
			const FWhere Closely = WhereIs(Touch, Place, true);
			if (Closely.Mesh)
			{
				SomaOrbCounts(Struck->Meshes, Closely.Mesh);
			}
			if (!Closely.Bone.IsNone())
			{
				SomaOrbCounts(Struck->Bones, Closely.Bone);
			}
		}
		++Struck->Touched;
		++Struck->Now;
		Struck->Places += FVector(Place) + Origin;
		Struck->Faces += FVector(Touch.Faces);
	}
	bool bDone = false;
	for (int32 n = 0; n < Orbs.Num(); ++n)
	{
		FOrb& Orb = Orbs[n];
		FNow& Its = Now[n];
		if (Its.Behind > 0 && !Orb.Struck.ContainsByPredicate([](const FStruck& Each) { return !Each.bToldBurst; }))
		{
			// (stopped, and nothing of it touches anything: it has struck liquid, a pool on the floor or another orb)
			FStruck& Struck = Orb.Struck.AddDefaulted_GetRef();
			Struck.Touched = Struck.Now = Its.Behind;
			Struck.Places = Its.At + Origin * double(Its.Behind);
			Struck.Faces = -FVector(Its.Flies);
			Its.Behind = 0;
		}
		// What was stopped without touching anything was stopped by what the rest of it struck in the same steps; or, if none did, by what it has struck so far.
		int32 InThese = 0, InAll = 0;
		for (const FStruck& Struck : Orb.Struck)
		{
			InThese += Struck.Now;
			InAll += Struck.Touched;
		}
		for (FStruck& Struck : Orb.Struck)
		{
			Struck.Stopped += double(Struck.Now) + double(Its.Behind) * (InThese > 0 ? double(Struck.Now) / double(InThese) : double(Struck.Touched) / double(FMath::Max(InAll, 1)));
			Struck.Now = 0;
			if (Struck.Since < 0.0 && Struck.Touched >= Least(Orb))
			{
				Struck.Since = Orb.LastAt = Clock;
				Struck.Came = FliesAt(Sim, Orb, Clock);
				Orb.FirstAt = Orb.FirstAt < 0.0 ? Clock : Orb.FirstAt;
				Tells(Sim, Orb, Struck, Clock, OutStrikes);
			}
			// (or it is all gone, into a pool it has fallen into, say)
			if (Struck.Since >= 0.0 && !Struck.bToldBurst && (Clock - Struck.Since >= Bursts(Orb) || Its.Here == 0))
			{
				Struck.bToldBurst = true;
				Tells(Sim, Orb, Struck, Clock, OutBursts);
			}
		}
		const bool bTold = !Orb.Struck.ContainsByPredicate([](const FStruck& Each) { return Each.Since >= 0.0 && !Each.bToldBurst; });
		// (what of it has flown past what it struck is waited for, until that has struck too)
		const bool bOver = Orb.FirstAt >= 0.0 && bTold && (Orb.Flying < Least(Orb) || Clock - Orb.LastAt > 3.0);
		const bool bGone = Its.Here == 0 && (Orb.bSeen || Clock - Orb.ThrownAt > 1.0);
		if (bGone || bOver || Clock - Orb.ThrownAt > 20.0)
		{
			Orb.Particles = 0;
			bDone = true;
		}
	}
	if (bDone)
	{
		// (liquid like any other from here on)
		for (int32 i = 0; i < Count; ++i)
		{
			if (const int32 n = Of[Sim.Thrown[i] & SomaOrbWhich]; n != INDEX_NONE && Orbs[n].Particles == 0)
			{
				Sim.Thrown[i] = 0;
			}
		}
		Orbs.RemoveAll([](const FOrb& Each) { return Each.Particles == 0; });
	}
}

bool FSomaFluidOrbs::IsStriking(const FSomaFluidSolver& Sim, double Clock, float Seconds, TFunctionRef<bool(const FVector& From, const FVector& To, double Radius)> IsInWay) const
{
	for (const FOrb& Orb : Orbs)
	{
		if (Orb.LastAt >= 0.0 && Clock - Orb.LastAt < Bursts(Orb))
		{
			return true;
		}
		if (10 * Orb.Flying < Orb.Particles)
		{
			continue;
		}
		// (as far as it goes in half as long again, so that nothing that comes toward it is missed)
		const double For = Clock - Orb.FlewAt;
		const FVector Flies = FliesAt(Sim, Orb, Clock), At = Orb.Middle + (Orb.Goes + Flies) * (0.5 * For);
		if (IsInWay(At, At + Flies * (1.5 * double(Seconds)), Orb.Radius))
		{
			return true;
		}
	}
	return false;
}
