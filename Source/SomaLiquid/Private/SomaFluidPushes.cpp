#include "SomaFluidPushes.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "PhysicsEngine/BodyInstance.h"
#include "SomaFluidComponent.h"
#include "SomaFluidLimbs.h"

void FSomaFluidPushes::Begins(const FVector& Origin, const FWho& Asks)
{
	Swap(Now, Before);
	Now.Of.Reset();
	Now.Of.AddDefaulted();
	Now.Origin = Origin;
	Who = Asks;
	// (whoever has not been near the liquid for a second or two gives theirs back: by then nothing leans on them any more)
	constexpr uint32 KeptFor = 100;
	if (Taken.IsEmpty())
	{
		Taken.Add(true);
	}
	if (++Rounds % KeptFor == 0)
	{
		for (auto It = Kept.CreateIterator(); It; ++It)
		{
			if (Rounds - It.Value().Asked > KeptFor)
			{
				Taken.SetRange(It.Value().First, It.Value().Num, false);
				It.RemoveCurrent();
			}
		}
	}
	// (a thing is forgotten when nothing has pushed it for a while; a body made of parts is known as long as it is there)
	Bodies.RemoveAll([](const FBody& Each) { return !Each.Mesh.IsValid() || (!(Each.Limbs.IsValid() && Each.Limbs->GetMesh()) && Each.Steady.SizeSquared() < 0.25); });
}

int32 FSomaFluidPushes::Keeps(const FWhose& Whose, int32 Num)
{
	FKept& Its = Kept.FindOrAdd(Whose);
	Its.Asked = Rounds;
	if (Its.Num != Num)
	{
		if (Its.Num > 0)
		{
			Taken.SetRange(Its.First, Its.Num, false);
		}
		// (so many free ones after one another)
		int32 First = Taken.FindFrom(false, 1), Next = INDEX_NONE;
		while (First != INDEX_NONE && (Next = Taken.FindFrom(true, First)) != INDEX_NONE && Next < First + Num)
		{
			First = Taken.FindFrom(false, Next);
		}
		Its.First = First != INDEX_NONE ? First : Taken.Num();
		Its.Num = Num;
		Taken.PadToNum(Its.First + Num, false);
		Taken.SetRange(Its.First, Num, true);
	}
	if (Now.Of.Num() < Its.First + Num)
	{
		Now.Of.SetNum(Its.First + Num);
	}
	return Its.First;
}

int32 FSomaFluidPushes::NumberOf(UPrimitiveComponent* Thing, FName Bone, int32 Nth)
{
	// (what physics moves; and for whoever listens also what its game moves by itself: a door, a wheel, a character with muscles of another kind)
	const FBodyInstance* Its = Thing && (Who.bThings || Who.bTells) ? Thing->GetBodyInstance(Bone, true, Nth) : nullptr;
	if (!Its || !(Its->IsInstanceSimulatingPhysics() || (Who.bTells && Thing->Mobility == EComponentMobility::Movable)))
	{
		return 0;
	}
	const int32 Number = Keeps({ Thing, Bone, Nth }, 1);
	FPushed& One = Now.Of[Number];
	One.Mesh = Thing;
	One.Bone = Bone;
	One.Nth = Nth;
	One.Centre = Its->GetCOMPosition();
	return Number;
}

bool FSomaFluidPushes::IsLoose(int32 Number, bool bBefore) const
{
	const TArray<FPushed>& Of = bBefore ? Before.Of : Now.Of;
	if (Number <= 0 || !Of.IsValidIndex(Number))
	{
		return false;
	}
	const FPushed& One = Of[Number];
	const UPrimitiveComponent* Mesh = One.Mesh.Get();
	if (One.Limbs.IsValid() && One.Limbs->IsMoved())
	{
		return true;
	}
	const FBodyInstance* Its = Mesh ? Mesh->GetBodyInstance(One.Bone, true, One.Nth) : nullptr;
	return Its && Its->IsInstanceSimulatingPhysics();
}

int32 FSomaFluidPushes::NumberOf(const TSharedPtr<FSomaFluidLimbs>& Limbs)
{
	USkeletalMeshComponent* Mesh = Limbs.IsValid() && (Who.bBodies || Who.bTells) && Limbs->Num() > 0 ? Limbs->GetMesh() : nullptr;
	if (!Mesh)
	{
		return 0;
	}
	const int32 First = Keeps({ Mesh, NAME_None, INDEX_NONE }, Limbs->Num());
	if (Now.Of[First].Limbs == Limbs)
	{
		// (another of its meshes has asked)
		return First;
	}
	for (int32 Part = 0; Part < Limbs->Num(); ++Part)
	{
		FPushed& One = Now.Of[First + Part];
		One.Limbs = Limbs;
		One.Part = Part;
		One.Mesh = Mesh;
		FVector Place = FVector::ZeroVector;
		if (Limbs->Get(Part, One.Bone, Place))
		{
			const FBodyInstance* Its = Mesh->GetBodyInstance(One.Bone);
			One.Centre = Its ? Its->GetCOMPosition() : Place;
		}
	}
	return First;
}

void FSomaFluidPushes::Numbers(const TSharedPtr<FSomaFluidLimbs>& Limbs, int32 NumVerts, TFunctionRef<void(TArray<int32>&)> Finds, TArray<int32>& PartOf, FSomaFluidSolids::FCloud& Cloud)
{
	const int32 First = NumberOf(Limbs);
	if (First == 0)
	{
		return;
	}
	if (PartOf.Num() != NumVerts)
	{
		// (once for each mesh)
		Finds(PartOf);
		PartOf.SetNumZeroed(NumVerts);
	}
	Cloud.Part.SetNumUninitialized(Cloud.Vertex.Num(), EAllowShrinking::No);
	for (int32 Point = 0; Point < Cloud.Vertex.Num(); ++Point)
	{
		Cloud.Part[Point] = First + PartOf[Cloud.Vertex[Point]];
	}
}

/** Of what hangs on a part that is struck, how much counts with it: it has to go along, but it is taken by its end, and swings. (A thin stick taken so is as heavy as a quarter of itself, a stout piece nearer a half.) */
static constexpr double SomaFluidGoesAlong = 0.3;

/** How much there is behind a part when that is struck (kg): itself, a share of each part that it is jointed to, and of what hangs on that in its turn a share again. On: which part each hangs on. From: the part this is asked for. */
static double SomaFluidBehind(TConstArrayView<double> Weighs, TConstArrayView<int32> On, int32 Part, int32 From)
{
	double All = Weighs[Part];
	for (int32 Next = 0; Next < Weighs.Num(); ++Next)
	{
		if (Next != From && (On[Next] == Part || On[Part] == Next))
		{
			All += SomaFluidGoesAlong * SomaFluidBehind(Weighs, On, Next, Part);
		}
	}
	return All;
}

FSomaFluidPushes::FBody& FSomaFluidPushes::BodyOf(const TSharedPtr<FSomaFluidLimbs>& Limbs, UPrimitiveComponent* Mesh, int32 Nth)
{
	if (FBody* Had = Bodies.FindByPredicate([&Limbs, Mesh, Nth](const FBody& Each) { return Limbs.IsValid() ? Each.Limbs == Limbs : !Each.Limbs.IsValid() && Each.Mesh.Get() == Mesh && Each.Nth == Nth; }))
	{
		return *Had;
	}
	FBody& Body = Bodies.AddDefaulted_GetRef();
	Body.Limbs = Limbs;
	Body.Mesh = Mesh;
	Body.Nth = Nth;
	const USkeletalMeshComponent* Bones = Limbs.IsValid() ? Cast<USkeletalMeshComponent>(Mesh) : nullptr;
	if (!Bones)
	{
		return Body;
	}
	// (how its parts hang together: each on that whose bone is the first above its own)
	TArray<FName> Names;
	TArray<double> Weighs;
	TArray<int32> On;
	for (int32 Part = 0; Part < Limbs->Num(); ++Part)
	{
		FVector Place;
		Limbs->Get(Part, Names.AddDefaulted_GetRef(), Place);
		Weighs.Add(Limbs->MassOf(Part));
	}
	for (int32 Part = 0; Part < Names.Num(); ++Part)
	{
		int32 Up = INDEX_NONE;
		for (FName Bone = Bones->GetParentBone(Names[Part]); Up == INDEX_NONE && !Bone.IsNone(); Bone = Bones->GetParentBone(Bone))
		{
			Up = Names.Find(Bone);
		}
		On.Add(Up);
	}
	for (int32 Part = 0; Part < Names.Num(); ++Part)
	{
		Body.Behind.Add(SomaFluidBehind(Weighs, On, Part, INDEX_NONE));
	}
	return Body;
}

void FSomaFluidPushes::FBody::Gets(FName Bone, const FVector& Push, const FVector& At, double Came)
{
	Given += Push;
	if (FGot* Had = Got.FindByPredicate([Bone](const FGot& Each) { return Each.Bone == Bone; }))
	{
		// (where and how fast: as with the harder of the two)
		if (Push.SizeSquared() > Had->Push.SizeSquared())
		{
			Had->At = At;
			Had->Came = Came;
		}
		Had->Push += Push;
		return;
	}
	Got.Add({ Bone, Push, At, Came });
}

static TAutoConsoleVariable<int32> CVarSomaPushGoesThrough(TEXT("soma.PushGoesThrough"), 1,
	TEXT("1: what loose liquid strikes a part of a body with, and that part cannot take, goes on to the part that it is driven against (an arm into the ribs). 0: that is lost, as it was before."));

void FSomaFluidPushes::GoesThrough(FBody& Body, const FNumbers& Its, int32 Whose, FVector At, const FVector& Way, double Left, double Came, double Took) const
{
	const FPushed& Struck = Its.Of[Whose];
	const int32 First = Whose - Struck.Part, Parts = Body.Behind.Num();
	const auto InstanceOf = [&](int32 Part) -> FBodyInstance*
	{
		UPrimitiveComponent* Mesh = Its.Of.IsValidIndex(First + Part) ? Its.Of[First + Part].Mesh.Get() : nullptr;
		FBodyInstance* Instance = Mesh && !Its.Of[First + Part].Bone.IsNone() ? Mesh->GetBodyInstance(Its.Of[First + Part].Bone) : nullptr;
		return Instance && Instance->IsValidBodyInstance() && Instance->IsInstanceSimulatingPhysics() ? Instance : nullptr;
	};
	// It is driven against whatever of the body it would run into in this frame, going as fast as the liquid came: that far on from its own far side. (Where
	// it runs into nothing, it goes its way, an arm that is swept aside, and the liquid flies on with what is left.)
	double Reach = Came * Took;
	FHitResult Hit;
	if (FBodyInstance* Own = InstanceOf(Struck.Part); Own && Own->LineTrace(Hit, At + Way * 60.0, At, false))
	{
		At = Hit.ImpactPoint;
	}
	TArray<int32, TInlineAllocator<8>> Through;
	Through.Add(Struck.Part);
	while (Left > 1.0 && Through.Num() < 5)
	{
		int32 Next = INDEX_NONE;
		double Far = Reach;
		FVector Meets = At;
		for (int32 Part = 0; Part < Parts; ++Part)
		{
			FBodyInstance* Instance = Through.Contains(Part) ? nullptr : InstanceOf(Part);
			if (Instance && Instance->LineTrace(Hit, At, At + Way * FMath::Max(Far, 0.1), false) && (Next == INDEX_NONE || double(Hit.Distance) < Far))
			{
				Next = Part;
				Far = Hit.Distance;
				Meets = Hit.ImpactPoint;
			}
		}
		if (Next == INDEX_NONE)
		{
			return;
		}
		Through.Add(Next);
		Reach -= Far;
		// (that takes what it can in its turn, by the same measure)
		FBodyInstance* Instance = InstanceOf(Next);
		const FVector Turns = (Meets - Instance->GetCOMPosition()) ^ Way;
		const double Closes = Came - ((Instance->GetUnrealWorldVelocity() | Way) + (Instance->GetUnrealWorldAngularVelocityInRadians() | Turns));
		const double Takes = FMath::Clamp(Closes * Body.Behind[Next], 0.0, Left);
		if (Takes > 0.0)
		{
			const FVector Gets = Way * Takes;
			Instance->AddImpulse(Gets, false);
			Instance->AddAngularImpulseInRadians(Turns * Takes, false);
			Body.Gets(Its.Of[First + Next].Bone, Gets, Meets, FMath::Min(Came, double(Fastest)));
			Left -= Takes;
		}
		At = Instance->LineTrace(Hit, Meets + Way * 60.0, Meets, false) ? FVector(Hit.ImpactPoint) : Meets;
	}
}

void FSomaFluidPushes::Gives(TConstArrayView<FSomaFluidSolver::FPush> Push, bool bBefore, float Seconds, const UObject* By, TArray<FSomaLiquidPush>& OutTold)
{
	// (what is handed on is what a whole frame's steps came to: those of the frame before this one)
	const double Took = double(Went);
	Went = Seconds;
	if (Took <= 1.e-5)
	{
		return;
	}
	// (how much of the way to the liquid's speed a part goes in a frame with a coat on it, how soon it is known to have one, and for how long after: see below)
	constexpr double WithACoat = 0.2, CoatKnownIn = 0.03, CoatKnownFor = 1.0;
	for (FBody& Body : Bodies)
	{
		Body.Got.Reset();
		Body.Given = Body.Lost = FVector::ZeroVector;
		for (double& Coat : Body.Coats)
		{
			Coat *= FMath::Exp(-Took / CoatKnownFor);
		}
	}
	const FNumbers& Its = bBefore ? Before : Now;
	for (int32 n = 1; n < FMath::Min(Push.Num(), Its.Of.Num()); ++n)
	{
		// (the solver tells it in grams, about where its own space begins)
		const FSomaFluidSolver::FPush& Has = Push[n];
		const FPushed& One = Its.Of[n];
		const FVector Pushes = FVector(Has.Push[0], Has.Push[1], Has.Push[2]) * 0.001;
		const double Hard = Pushes.Size();
		const bool bPart = One.Part != INDEX_NONE;
		UPrimitiveComponent* Mesh = Hard > 1.e-6 && !(bPart && (One.Bone.IsNone() || !One.Limbs.IsValid())) ? One.Mesh.Get() : nullptr;
		FBodyInstance* Instance = Mesh ? Mesh->GetBodyInstance(One.Bone, true, One.Nth) : nullptr;
		if (!Instance || !Instance->IsValidBodyInstance())
		{
			continue;
		}
		// (a thing made of several meshes that physics moves as one is one)
		FBody& Body = BodyOf(One.Limbs, !bPart && Instance->OwnerComponent.IsValid() ? Instance->OwnerComponent.Get() : Mesh, One.Nth);
		const FVector Turns = FVector(Has.Turns[0], Has.Turns[1], Has.Turns[2]) * 0.001 - ((One.Centre - Its.Origin) ^ Pushes);
		// How much of it the part takes. To the frame's steps it was as heavy as a house: they go by where it is and how it
		// moves, and it does not give way to them. So what they say is what the liquid has lost there, and all of that is the part's; but
		// never so much that it, and what goes along with it, would go off faster than the liquid came: that is all that a hand can
		// take of a gob heavier than itself. (What the liquid then lies on moves, and drags it along: the next steps say so by themselves.)
		// What physics does not move does not give way at all.
		// So much for a blow. What a part cannot take of it goes on to what it is driven against (GoesThrough).
		// A coat that lies on the part goes by how the part went a frame ago, and the part hears of it a frame late. Brought all
		// the way to the liquid's speed, a part that is lighter than its coat only changes places with it, to and fro, and a coat that springs back
		// drives that on, harder each time, until it throws the whole body over (a hand did, under melted stone). So whatever is not given all
		// of its push for more than a frame or two is taken to have a coat on it, and goes a fifth of the way in a frame.
		const bool bLoose = Instance->IsInstanceSimulatingPhysics();
		const double Weighs = FMath::Max(Body.Behind.IsValidIndex(One.Part) ? Body.Behind[One.Part] : double(Instance->GetBodyMass()), 1.e-3), Came = 0.001 * Has.Brings / Hard;
		const double Closes = Came - ((Instance->GetUnrealWorldVelocity() | Pushes) + (Instance->GetUnrealWorldAngularVelocityInRadians() | Turns)) / Hard;
		const int32 Which = FMath::Max(One.Part, 0);
		if (!Body.Coats.IsValidIndex(Which))
		{
			Body.Coats.SetNumZeroed(Which + 1);
		}
		double& Coat = Body.Coats[Which];
		const double AllTheWay = FMath::Max(Closes * Weighs / Hard, 0.0), Share = bLoose ? FMath::Min(AllTheWay * FMath::Lerp(1.0, WithACoat, Coat), 1.0) : 1.0;
		// (where it strikes: on the line it goes along, next to the middle of the part's weight)
		const FVector Where = One.Centre + ((Pushes ^ Turns) / (Hard * Hard)).GetClampedToMaxSize(50.0);
		Body.Lost += Pushes;
		if (AllTheWay < 1.0)
		{
			// (what it cannot take of a blow goes on into the part behind it; what a coat does with it does not)
			if (bLoose && bPart && Who.bBodies && CVarSomaPushGoesThrough.GetValueOnGameThread() != 0)
			{
				GoesThrough(Body, Its, n, Where, Pushes / Hard, Hard * (1.0 - AllTheWay) * (1.0 - Coat), Came, Took);
			}
			Coat = FMath::Lerp(1.0, Coat, FMath::Exp(-Took / CoatKnownIn));
		}
		if (Share <= 0.0)
		{
			continue;
		}
		const FVector Gets = Pushes * Share;
		// (a thing that lies still is left asleep by what would not move it: a trickle, the trembling of a puddle)
		if (bLoose && (bPart ? Who.bBodies : Who.bThings && Hard * Share > 0.05 * Weighs))
		{
			Instance->AddImpulse(Gets, false);
			Instance->AddAngularImpulseInRadians(Turns * Share, false);
		}
		Body.Gets(One.Bone, Gets, Where, FMath::Min(Came, double(Fastest)));
	}
	// What a body makes of it. It stands against a push by stepping, or by leaning on its legs, and that takes it
	// about so long. What it has been pushed with over that time it is braced for, and its balance is told of as a push. What comes on top of
	// that it could not see to: a blow, as what strikes in one instant is wholly, and the beginning of a jet for as long as that.
	// (A push that goes on is never even: it is braced for a little more than it had, and nobody feels a few newtons as a blow.)
	constexpr double TakesToStep = 0.15, Uneven = 1.15, Unfelt = 5.0;
	for (FBody& Body : Bodies)
	{
		FSomaFluidLimbs* Limbs = Who.bBodies && Body.Limbs.IsValid() && Body.Limbs->GetMesh() ? Body.Limbs.Get() : nullptr;
		Body.Got.Sort([](const FBody::FGot& A, const FBody::FGot& B) { return A.Push.SizeSquared() > B.Push.SizeSquared(); });
		const FVector Force = Body.Given / (100.0 * Took);
		const double Hard = Force.Size();
		FVector Blow = FVector::ZeroVector;
		if (const double Sudden = Hard > 0.0 ? Hard - Uneven * FMath::Max((Body.Steady | Force) / Hard, 0.0) - Unfelt : 0.0; Sudden > 0.0)
		{
			Blow = Body.Given * (Sudden / Hard);
			Body.SaidBlow += Blow.Size();
			Body.SaidLost += Body.Lost.Size();
			Body.SaidMost = Body.Got[0].Bone;
			if (Limbs)
			{
				// (its parts have it already)
				Limbs->Struck(Body.Got[0].Bone, Blow);
			}
		}
		Body.Steady = FMath::Lerp(Force, Body.Steady, FMath::Exp(-Took / TakesToStep));
		Body.SaidPush = FMath::Max(Body.SaidPush, Body.Steady.Size());
		const bool bPushes = Body.Steady.SizeSquared() > 0.25;
		if (Body.Limbs.IsValid() && (Body.bTold || (Limbs && bPushes)))
		{
			Body.Limbs->Pushed(By, Limbs && bPushes ? Body.Steady : FVector::ZeroVector);
		}
		Body.bTold = Limbs && bPushes;
		if (UPrimitiveComponent* Mesh = Who.bTells && Hard > Unfelt ? Body.Mesh.Get() : nullptr)
		{
			FSomaLiquidPush& Told = OutTold.AddDefaulted_GetRef();
			Told.Body = Mesh->GetOwner();
			Told.Mesh = Mesh;
			Told.Item = Body.Nth;
			for (const FBody::FGot& Got : Body.Got)
			{
				Told.Bones.Add(Got.Bone);
				Told.Impulses.Add(Got.Push);
			}
			Told.Impulse = Body.Given;
			Told.Blow = Blow;
			Told.At = Body.Got[0].At;
			Told.Came = float(Body.Got[0].Came);
		}
	}
}

void FSomaFluidPushes::Forgets()
{
	for (FBody& Body : Bodies)
	{
		Body.SaidPush = Body.SaidBlow = Body.SaidLost = 0.0;
		Body.SaidMost = NAME_None;
	}
}
