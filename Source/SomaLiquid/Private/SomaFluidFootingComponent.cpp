#include "SomaFluidFootingComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "SomaFluidComponent.h"
#include "SomaFluidFooting.h"
#include "SomaLiquidLog.h"

static TAutoConsoleVariable<int32> CVarSomaFootingTrace(TEXT("soma.FootingTrace"), 0,
	TEXT("1: what bears somebody on liquid that has set (USomaFluidFootingComponent) writes each time that it changes in how many boxes it is, how much of it there is and how high (LogSomaLiquid, 'footing')"));

/** A walker is as wide as their capsule, whatever is in the liquid of them, and has so much room beside that (cm). */
static constexpr double SomaFootingBeside = 3.0;
/** Who comes nearer to it than so (cm) before it looks again may be in it by then. */
static constexpr double SomaFootingSoon = 60.0;
/** Whoever is spared is taken to be in it by more than a step from so high over it (cm). */
static constexpr double SomaFootingSpared = 30.0;

USomaFluidFootingComponent::USomaFluidFootingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// (where the bodies are drawn in this frame is where they are; the liquid itself may be before it or after it)
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetUsingAbsoluteLocation(true);
	SetUsingAbsoluteRotation(true);
	SetUsingAbsoluteScale(true);
	Mobility = EComponentMobility::Movable;
	CastShadow = false;
	bHiddenInGame = true;
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	CanCharacterStepUpOn = ECB_Yes;
	// (solid as a floor is, also to all that asks what can be seen; the picture's own arm goes through it, or it would be pushed in by liquid that sets beside it)
	BodyInstance.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics, false);
	BodyInstance.SetObjectType(ECC_WorldStatic);
	BodyInstance.SetResponseToAllChannels(ECR_Block);
	BodyInstance.SetResponseToChannel(ECC_Camera, ECR_Ignore);
}

UBodySetup* USomaFluidFootingComponent::GetBodySetup()
{
	return Bears;
}

FBoxSphereBounds USomaFluidFootingComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBox3f All(ForceInit);
	for (const FBox3f& Each : Boxes)
	{
		All += Each;
	}
	return All.IsValid ? FBoxSphereBounds(FBox(All).TransformBy(LocalToWorld)) : FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.0);
}

void USomaFluidFootingComponent::OnRegister()
{
	if (!Bears)
	{
		Bears = NewObject<UBodySetup>(this, NAME_None, RF_Transient);
		Bears->bGenerateMirroredCollision = false;
		Bears->bDoubleSidedGeometry = true;
		Bears->bNeverNeedsCookedCollisionData = true;
		// (its boxes are all there is of it, also for whoever asks for every face of a thing)
		Bears->CollisionTraceFlag = CTF_UseSimpleAsComplex;
	}
	Super::OnRegister();
}

void USomaFluidFootingComponent::OnUnregister()
{
	Finds.Wait();
	Finds = UE::Tasks::FTask();
	Found.Reset();
	Boxes.Reset();
	bStill = false;
	Since = 1.e9f;
	if (Bears)
	{
		Bears->AggGeom.BoxElems.Reset();
		Bears->InvalidatePhysicsData();
	}
	Super::OnUnregister();
}

USomaFluidComponent* USomaFluidFootingComponent::Whose() const
{
	if (Fluid)
	{
		return Fluid->IsRegistered() ? Fluid.Get() : nullptr;
	}
	USomaFluidComponent* Its = GetOwner() ? GetOwner()->FindComponentByClass<USomaFluidComponent>() : nullptr;
	return Its ? Its : USomaFluidComponent::Of(this, false);
}

void USomaFluidFootingComponent::Looks()
{
	UWorld* World = GetWorld();
	USomaFluidComponent* Its = Whose();
	Since = 0.f;
	TArray<FVector> At;
	if (Its)
	{
		Its->GetSet(At);
		// (it is not solid to the liquid that it is itself)
		Its->Passes.AddUnique(this);
	}
	bStill = !Its || !Its->IsComponentTickEnabled();
	const USceneComponent* To = GetAttachParent();
	const bool bRound = Only.X > 0.0 && Only.Y > 0.0;
	if (To && (bRound || OnlyUnder > 0.f))
	{
		const FTransform Of(FRotator(0.0, To->GetComponentRotation().Yaw, 0.0), To->GetComponentLocation());
		At.RemoveAllSwap([this, &Of, bRound](const FVector& Each)
		{
			const FVector Here = Of.InverseTransformPositionNoScale(Each);
			return (bRound && (FMath::Abs(Here.X) > Only.X || FMath::Abs(Here.Y) > Only.Y)) || (OnlyUnder > 0.f && Here.Z > double(OnlyUnder));
		}, EAllowShrinking::No);
	}
	if (At.Num() == 0)
	{
		Found = MakeShared<FSomaFluidFooting, ESPMode::ThreadSafe>();
		return;
	}
	// Its axes: those of what it is attached to, turned about the vertical alone. And it is where the liquid is, for numbers that stay small.
	FBox Lies(At);
	const FTransform Its1(FQuat(FVector::UpVector, FMath::DegreesToRadians(To ? To->GetComponentRotation().Yaw : 0.0)), To ? To->GetComponentLocation() : FVector(FMath::GridSnap(Lies.GetCenter().X, 100.0), FMath::GridSnap(Lies.GetCenter().Y, 100.0), FMath::GridSnap(Lies.GetCenter().Z, 100.0)));
	if (!Its1.Equals(GetComponentTransform(), 0.01))
	{
		SetWorldTransform(Its1, false, nullptr, ETeleportType::TeleportPhysics);
		bElsewhere = true;
	}
	const TSharedRef<FSomaFluidFooting, ESPMode::ThreadSafe> Now = MakeShared<FSomaFluidFooting, ESPMode::ThreadSafe>();
	Now->Spacing = Its->GetSpacing();
	Now->Block = FMath::Max(Block, Now->Spacing);
	Now->Share = Share;
	Now->Thin = Thin;
	Now->Exact = Exact;
	Now->Step = Step;
	Now->At.SetNumUninitialized(At.Num());
	for (int32 n = 0; n < At.Num(); ++n)
	{
		Now->At[n] = FVector3f(Its1.InverseTransformPositionNoScale(At[n]));
	}

	// Who is in it, or may be by the time that it looks again.
	const auto Notes = [&Now, &Its1](const FBox& Part, double Off)
	{
		Now->In.Add(FBox3f(Part.ExpandBy(FVector(Off, Off, 0.0)).InverseTransformBy(Its1)));
	};
	TArray<FOverlapResult> Hits;
	const FBox Near = Lies.ExpandBy(SomaFootingSoon);
	World->OverlapMultiByObjectType(Hits, Near.GetCenter(), FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects), FCollisionShape::MakeBox(Near.GetExtent()));
	TSet<const UPrimitiveComponent*> Seen;
	for (const FOverlapResult& Hit : Hits)
	{
		UPrimitiveComponent* Comp = Hit.GetComponent();
		if (!Comp || Comp == this || Seen.Contains(Comp))
		{
			continue;
		}
		Seen.Add(Comp);
		const bool bSpared = Comp->GetOwner() && Spares.Contains(Comp->GetOwner());
		if (const APawn* Pawn = Cast<APawn>(Comp->GetOwner()); Pawn && Comp == Pawn->GetRootComponent())
		{
			Notes(Comp->Bounds.GetBox(), SomaFootingBeside);
		}
		else if (const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Comp))
		{
			for (const FBodyInstance* Part : Mesh->Bodies)
			{
				if (Part && Part->IsValidBodyInstance())
				{
					FBox Fills = Part->GetBodyBounds();
					// (as if whatever is in it of them were far down in it)
					Fills.Min.Z -= bSpared ? double(Step) + SomaFootingSpared : 0.0;
					Notes(Fills, double(KeepsOff));
				}
			}
		}
		else if (Comp->IsSimulatingPhysics())
		{
			Notes(Comp->Bounds.GetBox(), double(KeepsOff));
		}
	}
	bStill &= Now->In.Num() == 0;
	Found = Now;
	Finds = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Now]() { Now->Finds(); }, UE::Tasks::ETaskPriority::BackgroundHigh);
}

void USomaFluidFootingComponent::Takes()
{
	const TSharedPtr<FSomaFluidFooting, ESPMode::ThreadSafe> Now = MoveTemp(Found);
	Found.Reset();
	Finds = UE::Tasks::FTask();
	bool bSame = !bElsewhere && bBears == bBore && Now->Boxes.Num() == Boxes.Num();
	bElsewhere = false;
	for (int32 n = 0; n < Boxes.Num() && bSame; ++n)
	{
		// (a hair up or down is nothing that anybody feels)
		bSame = Now->Boxes[n].Min.Equals(Boxes[n].Min, 0.4f) && Now->Boxes[n].Max.Equals(Boxes[n].Max, 0.4f);
	}
	if (bSame || !Bears)
	{
		return;
	}
	Boxes = MoveTemp(Now->Boxes);
	bBore = bBears;
	TArray<FKBoxElem>& To = Bears->AggGeom.BoxElems;
	To.Reset();
	FBox3f All(ForceInit);
	for (const FBox3f& Each : Boxes)
	{
		if (bBears)
		{
			const FVector3f Wide = Each.GetSize();
			FKBoxElem& Box = To.Emplace_GetRef(Wide.X, Wide.Y, Wide.Z);
			Box.Center = FVector(Each.GetCenter());
		}
		All += Each;
	}
	Bears->InvalidatePhysicsData();
	RecreatePhysicsState();
	UpdateBounds();
	if (CVarSomaFootingTrace.GetValueOnGameThread() > 0)
	{
		float Least = MAX_flt;
		for (const FBox3f& Each : Boxes)
		{
			Least = FMath::Min(Least, Each.Max.Z);
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("%s: footing t=%.2f  %d boxes, %.2f m2 of it, their tops %.1f to %.1f cm over where it is; out of %d particles that have set, with %d parts of bodies near them"), *GetPathName(), GetWorld()->GetTimeSeconds(), Boxes.Num(),
			1.e-4 * double(GetArea()), Boxes.Num() > 0 ? double(Least) : 0.0, All.IsValid ? double(All.Max.Z) : 0.0, Now->At.Num(), Now->In.Num());
	}
}

void USomaFluidFootingComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (Found.IsValid())
	{
		// (with a fixed time step, as in a test or a film, the frame waits for it: the same run then gives the same result every time)
		if (Finds.IsCompleted() || (FApp::UseFixedTimeStep() && Finds.Wait()))
		{
			Takes();
		}
		return;
	}
	Since += DeltaTime;
	const USomaFluidComponent* Its = Whose();
	if (Since < Often || (!Its && Boxes.Num() == 0) || (Its && Boxes.Num() == 0 && !Its->HasSet()))
	{
		return;
	}
	// (liquid that nothing is worked out for any more is as it was, and so is the ground, unless somebody comes near who may be in it)
	if (bStill && Its && !Its->IsComponentTickEnabled() && Since < 1.f)
	{
		return;
	}
	Looks();
}

void USomaFluidFootingComponent::LookNow()
{
	Finds.Wait();
	Looks();
	Finds.Wait();
	Takes();
}

float USomaFluidFootingComponent::GetArea() const
{
	float Sum = 0.f;
	for (const FBox3f& Each : Boxes)
	{
		Sum += (Each.Max.X - Each.Min.X) * (Each.Max.Y - Each.Min.Y);
	}
	return Sum;
}

bool USomaFluidFootingComponent::GetFooting(const FVector& At, float Within, float& OutHeight) const
{
	const FVector3f Here(GetComponentTransform().InverseTransformPositionNoScale(At));
	bool bAny = false;
	float High = -MAX_flt;
	for (const FBox3f& Each : Boxes)
	{
		if (Here.X >= Each.Min.X && Here.X <= Each.Max.X && Here.Y >= Each.Min.Y && Here.Y <= Each.Max.Y && FMath::Abs(Each.Max.Z - Here.Z) <= Within)
		{
			bAny = true;
			High = FMath::Max(High, Each.Max.Z);
		}
	}
	OutHeight = bAny ? High + float(GetComponentLocation().Z) : 0.f;
	return bAny;
}
