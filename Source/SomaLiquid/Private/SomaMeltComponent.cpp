#include "SomaMeltComponent.h"

#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodySetup.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaMeltPhotos.h"
#include "SomaMeltShape.h"
#include "SomaMeltStands.h"
#include "SomaMeltTone.h"

/** As stiff as it is when it begins to melt, and once it has set (cm2/s): as stiff as a liquid can be told to be. */
static constexpr float SomaMeltStiff = 1000.f;
/** How far outside the thing's box the photographs are taken from (cm). A course of bricks may stand out of a floor by a finger's breadth, and is to be in front of the camera. */
static constexpr float SomaMeltBeyond = 10.f;
/** How far a point has to have gone from its place for anything to be seen of that, and for it to look molten all through: so many times as far as the particles lie apart. (As it lies there at rest it is a third of that off, here and there.) */
static constexpr float SomaMeltMoves = 0.45f;
static constexpr float SomaMeltMoved = 1.4f;
/** Where its liquid isn't drawn at all, the thing goes after so long all the same (s). */
static constexpr float SomaMeltUnseen = 0.5f;
/** So long it waits for what the thing is drawn with (s), and goes by what is there then. */
static constexpr float SomaMeltPatience = 3.f;
/** How much of the skin under it what stays of it on somebody hides (1: all). */
static constexpr float SomaMeltCovers = 0.96f;
/** So high over the thing (cm) all of what has come out of it is as light as that is to be at the least (LightMolten): on somebody's shins. Its own surface isn't, however it is stirred. */
static constexpr float SomaMeltStrays = 20.f;
/** A skin that was asked for so many frames ago is there, wherever it is made. */
static constexpr int32 SomaMeltSkinned = 4;
/** What melts on from a place does so by no even circle: here and there by so much further or less far (as a share of the way), in lumps of about that size (cm). */
static constexpr double SomaMeltFrays = 0.35;
static constexpr double SomaMeltLumps = 14.0;
/** Once so much of it has melted, nobody is stopped by what is left. */
static constexpr float SomaMeltOpen = 0.75f;
/** Its liquid is there to stay as far as this from where the thing was (cm). */
static constexpr double SomaMeltStays = 1.e4;

USomaMeltComponent::USomaMeltComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	// (after its liquid, which goes last in a frame: the thing goes out of the picture in the frame in which that comes into it)
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	Liquid = USomaLiquids::Preset(ESomaLiquidPreset::Cheese);
}

USomaMeltComponent* USomaMeltComponent::PutOn(UPrimitiveComponent* InThing)
{
	if (!InThing || !InThing->GetOwner())
	{
		return nullptr;
	}
	USomaMeltComponent* Made = NewObject<USomaMeltComponent>(InThing->GetOwner());
	Made->SetupAttachment(InThing);
	Made->Given = InThing;
	Made->RegisterComponent();
	return Made;
}

void USomaMeltComponent::SetThing(UPrimitiveComponent* InThing)
{
	if (Is == EIs::Whole)
	{
		Given = InThing;
		Made.Reset();
	}
}

UPrimitiveComponent* USomaMeltComponent::GetThing() const
{
	if (IsValid(Given))
	{
		return Given;
	}
	AActor* Owner = GetOwner();
	// (one that names nothing gives the actor's root, which nobody meant)
	const bool bNames = !Thing.ComponentProperty.IsNone() || !Thing.PathToComponent.IsEmpty() || Thing.OverrideComponent.IsValid();
	if (UPrimitiveComponent* Named = bNames ? Cast<UPrimitiveComponent>(Thing.GetComponent(Owner)) : nullptr)
	{
		return Named;
	}
	if (UMeshComponent* Hung = Cast<UMeshComponent>(GetAttachParent()))
	{
		return Hung;
	}
	return Owner ? Owner->FindComponentByClass<UMeshComponent>() : nullptr;
}

FSomaLiquid USomaMeltComponent::GetLiquid() const
{
	FSomaLiquid Its = LiquidAsset ? LiquidAsset->GetLiquid() : Preset == ESomaLiquidPreset::Custom ? Liquid : USomaLiquids::Preset(Preset);
	Its.Behaviour.Sticks = bSticky ? Its.Behaviour.Sticks : 0.f;
	return Its;
}

bool USomaMeltComponent::Says(const FString& Why)
{
	if (WhyNot != Why)
	{
		WhyNot = Why;
		UE_LOG(LogSomaLiquid, Warning, TEXT("%s: %s"), *GetPathName(), *Why);
	}
	return false;
}

void USomaMeltComponent::BeginPlay()
{
	Super::BeginPlay();
	Prepare();
}

void USomaMeltComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	PutBack();
	if (HasBegunPlay())
	{
		// (or whoever heard that has taken all of it away meanwhile)
		Super::EndPlay(Reason);
	}
}

bool USomaMeltComponent::Measures(FTransform& OutWhere, FVector3f& OutHalf) const
{
	const UPrimitiveComponent* What = GetThing();
	if (!What || !What->IsRegistered())
	{
		return false;
	}
	// (its box as it lies along its own axes, however it is turned: what it would be round it if it were not)
	const FTransform& Its = What->GetComponentTransform();
	const FBoxSphereBounds Bounds = What->CalcBounds(FTransform(FQuat::Identity, FVector::ZeroVector, Its.GetScale3D()));
	OutWhere = FTransform(Its.GetRotation(), Its.GetLocation() + Its.GetRotation().RotateVector(Bounds.Origin));
	OutHalf = FVector3f(Bounds.BoxExtent);
	return true;
}

bool USomaMeltComponent::IsSheet(const FVector3f& Half) const
{
	return (Shape == ESomaMeltShape::Mesh || Thick <= 0.f) && Half.GetMin() < 0.25f;
}

void USomaMeltComponent::Prepare()
{
	FTransform Where;
	FVector3f Half;
	// (a sheet has nothing in it that could melt, and says so once it is told to)
	if (Is != EIs::Whole || !Measures(Where, Half) || IsSheet(Half))
	{
		return;
	}
	const TSharedRef<FSomaMeltShape, ESPMode::ThreadSafe> Fresh = MakeShared<FSomaMeltShape, ESPMode::ThreadSafe>();
	TArray<FVector3f> Corners;
	TArray<uint32> Triangles;
	if (Shape == ESomaMeltShape::Mesh)
	{
		UPrimitiveComponent* What = GetThing();
		const FTransform From = What->GetComponentTransform().GetRelativeTransform(Where);
		const UBodySetup* Its = What->GetBodySetup();
		const UStaticMeshComponent* Drawn = Cast<UStaticMeshComponent>(What);
		const UStaticMesh* Mesh = Drawn ? Drawn->GetStaticMesh() : nullptr;
		if ((!Its || SomaReadsTriangles(*Its, From, FVector::ZeroVector, Corners, Triangles) == 0) && (!Mesh || SomaReadsTriangles(*Mesh, From, FVector::ZeroVector, Corners, Triangles) == 0))
		{
			UE_LOG(LogSomaLiquid, Warning, TEXT("%s: %s has no triangles that a game could go by (its mesh has no complex collision, nor does it keep what is drawn of it: Allow CPU Access). What melts is the box round it."),
				*GetPathName(), *What->GetName());
		}
	}
	if (Triangles.Num() > 0)
	{
		Fresh->Found = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Fresh, Corners = MoveTemp(Corners), Triangles = MoveTemp(Triangles), Apart = Grain, Most = MostParticles]() { Fresh->FillsMesh(Corners, Triangles, Apart, Most); },
			UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	else
	{
		FBox3f Room(-Half, Half);
		if (Shape == ESomaMeltShape::Box)
		{
			Room.Max.Z -= Lower;
			if (Thick > 0.f)
			{
				Room.Min.Z = Room.Max.Z - Thick;
			}
			Room.Min -= FVector3f(Under, Under, 0.f);
			Room.Max += FVector3f(Under, Under, 0.f);
		}
		Fresh->Found = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Fresh, Room, Apart = Grain, Most = MostParticles]() { Fresh->FillsBox(Room, Apart, Most); }, UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	Made = Fresh;
	if (!bLooksOfLiquid && FApp::CanEverRender())
	{
		// (Loaded now, and not in the frame in which it melts. And made ready to be drawn: in the editor a material is worked out as it is first seen, and what melts would be the engine's grey squares for some seconds.)
		Needs = { DrawnIn(), FSomaMeltPhotos::Hands() };
		if (Needs[0])
		{
			Needs[0]->EnsureIsComplete();
		}
	}
}

bool USomaMeltComponent::Begins()
{
	UPrimitiveComponent* What = GetThing();
	if (!GetWorld() || !Measures(WasBox, WasHalf))
	{
		return Says(TEXT("there is no mesh here that could melt (Thing)"));
	}
	if (IsSheet(WasHalf))
	{
		return Says(FString::Printf(TEXT("%s has no thickness of its own: say how thick what melts is (Shape: Box, Thick)"), *What->GetName()));
	}
	if (!Made.IsValid())
	{
		Prepare();
	}
	Was = What;
	WasAt = What->GetComponentTransform();
	Waited = 0.f;
	return true;
}

UMaterialInterface* USomaMeltComponent::DrawnIn() const
{
	return Material ? Material.Get() : USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Melted);
}

bool USomaMeltComponent::Photographs(int32 Many)
{
	UMaterialInterface* Base = bLooksOfLiquid || Paint ? nullptr : DrawnIn();
	if (!Base || !Was.IsValid())
	{
		return true;
	}
	const FVector3f Half = (WasHalf + (bFromAbove ? FVector3f(Around, Around, 0.f) : FVector3f(Around))).ComponentMax(FVector3f(FSomaMeltPhotos::Least));
	if (!Photos.IsValid())
	{
		FSomaMeltPhotos::FWhat Asks;
		Asks.Where = WasBox;
		Asks.Half = Half;
		Asks.Beyond = SomaMeltBeyond;
		Asks.bFromAbove = bFromAbove;
		Asks.PointsACm = PointsACm;
		Asks.MostPoints = MostPoints;
		Asks.Deepest = 2.f * JointsDeep;
		Asks.Of.Add(Was);
		for (UPrimitiveComponent* Each : Neighbours)
		{
			if (IsValid(Each))
			{
				Asks.Of.AddUnique(Each);
			}
		}
		Photos = MakeShared<FSomaMeltPhotos>();
		if (!Photos->Begin(this, Asks, Camera))
		{
			Photos.Reset();
			return true;
		}
		PhotoColour = Photos->Colour;
		PhotoRelief = Photos->Relief;
		PhotoDeep = Photos->Deep;
		PhotoRest = Photos->Rest;
		PhotoSides = { Photos->First[0], Photos->First[1], Photos->First[2], Photos->First[3], Photos->Tries[0], Photos->Tries[1], Photos->Tries[2] };
	}
	if (!Photos->Takes(Camera, Many))
	{
		return false;
	}
	Stands = Photos->Stands;
	High = 0.f;
	Tone = MakeShared<FSomaMeltTone, ESPMode::ThreadSafe>();
	Tone->Asks(PhotoColour, PhotoRest);
	Photos.Reset();
	PhotoSides.Reset();
	DropCamera();
	Paint = UMaterialInstanceDynamic::Create(Base, this);
	Paint->SetTextureParameterValue(TEXT("PhotoColour"), PhotoColour);
	Paint->SetTextureParameterValue(TEXT("PhotoRelief"), PhotoRelief);
	Paint->SetTextureParameterValue(TEXT("PhotoDeep"), PhotoDeep);
	if (PhotoRest)
	{
		Paint->SetTextureParameterValue(TEXT("PhotoRest"), PhotoRest);
	}
	const FQuat Back = WasBox.GetRotation().Inverse();
	Paint->SetVectorParameterValue(TEXT("Middle"), FLinearColor(FVector4(WasBox.GetLocation(), 0.0)));
	Paint->SetVectorParameterValue(TEXT("Turn"), FLinearColor(float(Back.X), float(Back.Y), float(Back.Z), float(Back.W)));
	Paint->SetVectorParameterValue(TEXT("Half"), FLinearColor(Half.X, Half.Y, Half.Z, SomaMeltBeyond));
	Paint->SetVectorParameterValue(TEXT("Shows"), FLinearColor(Rough, RoughMolten, DarkMolten, ReliefMolten));
	Paint->SetVectorParameterValue(TEXT("Strays"), FLinearColor(LightMolten, SomaMeltStrays, 0.f, 0.f));
	// (the colours of its skin's points say how cold it is there, as those of every loose liquid's do: USomaFluidComponent)
	Paint->SetScalarParameterValue(TEXT("Chilled"), 1.f);
	return true;
}

bool USomaMeltComponent::Fills()
{
	Made->Waits();
	if (Made->At.Num() == 0)
	{
		return Says(FString::Printf(TEXT("the faces of %s enclose nothing that could melt: it can melt as the box round it (Shape: Box)"), *GetNameSafe(Was.Get())));
	}
	if (Made->Share < 0.9f)
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("%s: %s is larger than %d particles fill, as large as they may be: what it melts to is %.0f %% of it (MostParticles)"), *GetPathName(), *GetNameSafe(Was.Get()), Made->At.Num(), 100.f * Made->Share);
	}
	const double Starts = FPlatformTime::Seconds();
	Since = Soft = Hardens = Hard = 0.f;
	bSwapped = bKeptBack = bToned = false;
	Settled = 0.f;
	Rests = 0;
	// Its liquid: one of its own, for its particles are of a size of their own.
	Fluid = NewObject<USomaFluidComponent>(GetOwner(), USomaFluidComponent::ClassToMake(), NAME_None, RF_Transient);
	Fluid->bByItself = true;
	Fluid->ParticleSize = Made->Spacing;
	Fluid->SkinCell = 0.6f;
	// (it is all that there will ever be in it, and none of it is to go to make room)
	Fluid->MostParticles = Made->At.Num() + Made->At.Num() / 4 + 100;
	Fluid->LiesFor = 1.e6f;
	Fluid->MostSteps = 2;
	Fluid->MostPressRounds = 20;
	Fluid->bPushes = false;
	// (what is made ready is to be there in full when it melts, seen or not)
	bRestsUnseen = Fluid->bRestsUnseen;
	bRestsSeen = Fluid->bRestsSeen;
	Fluid->bRestsUnseen = Fluid->bRestsSeen = false;
	Fluid->Passes = Passes;
	Fluid->Passes.Add(Was.Get());
	Fluid->RegisterComponent();
	Will = GetLiquid();
	if (Paint)
	{
		Will.Material = Paint;
		Will.Look.Veins = 0.f;
		// (as the thing did, it casts a shadow and has on it what lies on the floor as a decal)
		Will.bLooksSolid = true;
		// (Nothing of it stays on whoever is in it until the thing's own colour is known: Tones. What splashes out of it before that is of the colour that it most likely has, and never of the plain liquid's.)
		Will.bLeavesFilm = false;
		Colours(Will.Look, Likely);
	}
	Will.Name = FName(*(Will.Name.ToString() + TEXT("_Melted")));
	FSomaLiquid First = Will;
	if (Settles <= 0.f)
	{
		First.Behaviour.Viscosity = FMath::Max(SomaMeltStiff, Will.Behaviour.Viscosity);
	}
	Told = First.Behaviour.Viscosity;
	Number = Fluid->AddLiquidOf(First);
	TArray<FVector> At;
	TArray<FVector4f> Cut;
	At.Reserve(Made->At.Num());
	Cut.Reserve(Made->At.Num());
	for (const FVector3f& Each : Made->At)
	{
		const FVector Turned = WasBox.GetRotation().RotateVector(FVector(Each));
		At.Add(WasBox.GetLocation() + Turned);
		Cut.Add(FVector4f(FVector3f(Turned), 0.f));
	}
	const int32 Put = Fluid->PourCut(Number, At, Cut);
	if (Put == 0)
	{
		return Says(TEXT("there was no room for its liquid"));
	}
	if (bStays)
	{
		Fluid->AddBasin(WasBox.GetLocation(), FVector(SomaMeltStays));
	}
	Hears = Fluid->OnBeforeSteps.AddUObject(this, &USomaMeltComponent::Follows);
	AddTickPrerequisiteComponent(Fluid);
	WhyNot.Reset();
	Paints();
	SetComponentTickEnabled(true);
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s is %s by now, %d particles of %.2f cm, filled in %.1f ms"), *GetPathName(), *GetNameSafe(Was.Get()), *Will.Name.ToString(), Put, Made->Spacing, 1000.0 * (FPlatformTime::Seconds() - Starts));
	return true;
}

bool USomaMeltComponent::StandBy()
{
	if (Is == EIs::Whole)
	{
		if (!Begins())
		{
			return false;
		}
		Is = EIs::Readying;
		SetComponentTickEnabled(true);
	}
	return Is == EIs::Readying || Is == EIs::Ready;
}

void USomaMeltComponent::Readies(float Dt)
{
	UPrimitiveComponent* What = Was.Get();
	if (!What)
	{
		PutBack();
		return;
	}
	if (!Photos.IsValid() && !Paint && !bLooksOfLiquid && FApp::CanEverRender())
	{
		// (what its neighbours are drawn with is seen in its photographs as well)
		const bool bNow = Waited > SomaMeltPatience;
		bool bThere = FSomaMeltPhotos::IsAllThere(*What, bNow);
		for (UPrimitiveComponent* Each : Neighbours)
		{
			bThere &= !IsValid(Each) || FSomaMeltPhotos::IsAllThere(*Each, bNow);
		}
		Waited += Dt;
		if (!bThere && !bNow)
		{
			return;
		}
	}
	// (one of them in each frame, and its liquid in another)
	if (!Paint && !bLooksOfLiquid && !Photographs(1))
	{
		return;
	}
	// (with a fixed time step, as in a test or a film, the frame waits for it: the same run then gives the same result every time)
	if (!Made->Found.IsCompleted() && !(FApp::UseFixedTimeStep() && Made->Found.Wait()))
	{
		return;
	}
	if (!Fills())
	{
		LetsGo();
		Is = EIs::Whole;
		return;
	}
	Is = EIs::Ready;
	Fluid->Freezes = 0.f;
	Fluid->KeepBack(true);
	if (Settles <= 0.f)
	{
		// (What stands free would sink into itself while it waits, as stiff as it may be, and jump as it is seen. It is set, just as the thing stands, until it is told to melt.)
		Fluid->SetAll(Number, -1.f);
	}
}

bool USomaMeltComponent::ReadiesNow()
{
	if (Is == EIs::Whole && !Begins())
	{
		return false;
	}
	if (!Photos.IsValid() && !Paint && !bLooksOfLiquid && FApp::CanEverRender())
	{
		FSomaMeltPhotos::IsAllThere(*Was, true);
		for (UPrimitiveComponent* Each : Neighbours)
		{
			if (IsValid(Each))
			{
				FSomaMeltPhotos::IsAllThere(*Each, true);
			}
		}
	}
	Photographs(MAX_int32);
	if (!Fills())
	{
		LetsGo();
		Is = EIs::Whole;
		return false;
	}
	return true;
}

bool USomaMeltComponent::Melt()
{
	return Melts(nullptr);
}

bool USomaMeltComponent::MeltFrom(FVector At)
{
	return Melts(&At);
}

bool USomaMeltComponent::Melts(const FVector* From)
{
	if (Is == EIs::Molten)
	{
		// (unless it was about to set: then it stays liquid)
		const bool bWasToSet = Hardens > 0.f;
		Hardens = 0.f;
		return bWasToSet;
	}
	if ((Is == EIs::Readying || Is == EIs::Ready) && !(Was.IsValid() && Was->GetComponentTransform().Equals(WasAt, 0.01)))
	{
		// (it isn't any more where it was photographed)
		LetsGo();
		Is = EIs::Whole;
	}
	if ((Is == EIs::Whole || Is == EIs::Readying) && !ReadiesNow())
	{
		return false;
	}
	if (Is == EIs::Ready && Settles <= 0.f)
	{
		// (somebody may have sat down on it since it was filled, and is a little way into the seat)
		Fluid->LeaveOutWhatIsIn(Number);
	}
	Stays = Hole = nullptr;
	bHoleLies = false;
	StaysFor = 0.f;
	Left = Of = 0;
	if (Spreads > 0.f)
	{
		// (Where it is by now: what had set may lie anywhere.)
		TArray<FVector> At;
		Fluid->SetAll(Number, -1.f);
		Left = Of = Fluid->GetSet(At);
		const FVector Near = From ? *From : WasBox.GetLocation();
		double Least = MAX_dbl;
		for (const FVector& Each : At)
		{
			const double Off = FVector::DistSquared(Each, Near);
			Begun = Off < Least ? Each : Begun;
			Least = FMath::Min(Least, Off);
		}
		Farthest = Reached = Surely = 0.0;
		for (const FVector& Each : At)
		{
			Farthest = FMath::Max(Farthest, FVector::Dist(Each, Begun));
		}
	}
	else
	{
		// (What had set goes soft once more, where it lies.)
		Fluid->SetAll(Number, 0.f);
	}
	// (Liquid from here on: whoever is told in GivesWay that it no longer bears them may ask what it is, or have it set, or put it back.)
	Is = EIs::Molten;
	Hardens = Since = 0.f;
	if (Left == 0)
	{
		GivesWay();
		if (!Fluid)
		{
			return false;
		}
	}
	Fluid->Freezes = Freezes;
	Fluid->bRestsUnseen = bRestsUnseen && Left == 0;
	Fluid->bRestsSeen = bRestsSeen && Left == 0;
	// (Its pattern would jump, if it were seen before it is known how high that is seen. So the thing stays in the picture for those few frames, though it is liquid already to whoever steps on it.)
	bKeptBack = !bSwapped && Stands && !Stands->Looks();
	Fluid->KeepBack(bKeptBack);
	Fluid->SetComponentTickEnabled(true);
	SetComponentTickEnabled(true);
	OnMelt.Broadcast(this);
	return true;
}

void USomaMeltComponent::LeaveLiquid(TFunction<bool(const FVector& At)> Which, float For)
{
	if (!Fluid || Is != EIs::Hard || !Which || For <= 0.f || Fluid->SetWhere(Number, 0.f, Which) == 0)
	{
		return;
	}
	Stays = MoveTemp(Which);
	StaysFor = For;
	ThinsAgain();
}

void USomaMeltComponent::ThinsAgain()
{
	Told = FMath::Max(Will.Behaviour.Viscosity, 0.01f);
	FSomaLiquid Now = Will;
	Now.Behaviour.Viscosity = Told;
	Fluid->SetLiquid(Number, Now);
	Rests = 0;
	Fluid->SetComponentTickEnabled(true);
	SetComponentTickEnabled(true);
}

void USomaMeltComponent::SetsButHole()
{
	Fluid->SetWhere(Number, -1.f, [this](const FVector& At) { return !Hole || !Hole(At); });
	Rests = 0;
}

void USomaMeltComponent::StayLiquid(TFunction<bool(const FVector& At)> Which)
{
	const bool bHad = bool(Hole);
	Hole = MoveTemp(Which);
	bHoleLies = false;
	if (!Fluid || Is != EIs::Hard)
	{
		// (as it sets)
		return;
	}
	if (Hole)
	{
		Fluid->SetWhere(Number, 0.f, Hole);
		ThinsAgain();
	}
	if (bHad)
	{
		// (what is liquid for a while yet stays so until then)
		Fluid->SetWhere(Number, -1.f, [this](const FVector& At) { return (!Hole || !Hole(At)) && !(StaysFor > 0.f && Stays(At)); });
		Rests = 0;
		// (it may have been at rest: it is drawn once more as it is now)
		Fluid->SetComponentTickEnabled(true);
		SetComponentTickEnabled(true);
	}
}

void USomaMeltComponent::LetLie()
{
	bHoleLies = Fluid && Is == EIs::Hard && Hole;
}

void USomaMeltComponent::SetsLoose()
{
	const TFunction<bool(const FVector& At)> Which = MoveTemp(Stays);
	Stays = nullptr;
	StaysFor = 0.f;
	if (Fluid && Is == EIs::Hard)
	{
		Fluid->ClearWhere(Number, [this, &Which](const FVector& At) { return Which(At) && (!Hole || !Hole(At)); });
		SetsButHole();
	}
}

int32 USomaMeltComponent::ClearWhere(TFunctionRef<bool(const FVector& At)> Which)
{
	const int32 Went = Fluid && (Is == EIs::Molten || Is == EIs::Hard) ? Fluid->ClearWhere(Number, Which) : 0;
	if (Went > 0 && Is == EIs::Hard)
	{
		Rests = 0;
		Fluid->SetComponentTickEnabled(true);
		SetComponentTickEnabled(true);
	}
	return Went;
}

float USomaMeltComponent::GetMelted() const
{
	return Is != EIs::Molten && Is != EIs::Hard ? 0.f : Of > 0 ? 1.f - float(Left) / float(Of) : 1.f;
}

void USomaMeltComponent::GivesWay()
{
	if (UPrimitiveComponent* What = bGivesWay ? Was.Get() : nullptr)
	{
		if (!bGaveWay)
		{
			WasSolid = What->GetCollisionEnabled();
			bGaveWay = true;
		}
		What->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
}

void USomaMeltComponent::MeltsOn(double Dt)
{
	const float Had = GetMelted();
	const double Before = Surely;
	Reached += double(Spreads) * Dt;
	Surely = Reached * (1.0 - SomaMeltFrays);
	// (What is nearer than all of this has come to before has melted, and is not looked at again: some of it may be frozen by now.)
	const int32 Now = Fluid->SetWhere(Number, 0.f, [this, Before](const FVector& At)
	{
		const double Off = FVector::Dist(At, Begun);
		return Off >= Before && Off < Reached * (1.0 + SomaMeltFrays) && (Off < Surely || Off < Reached * (1.0 + SomaMeltFrays * double(FMath::PerlinNoise3D(At / SomaMeltLumps))));
	});
	Left = Surely > Farthest ? 0 : FMath::Max(Left - Now, 1);
	if (Had < SomaMeltOpen && GetMelted() >= SomaMeltOpen)
	{
		GivesWay();
	}
	// (whoever is told of that may have put it back)
	if (Left == 0 && Fluid)
	{
		Fluid->bRestsUnseen = bRestsUnseen;
		Fluid->bRestsSeen = bRestsSeen;
	}
}

void USomaMeltComponent::Follows(float Dt)
{
	bFollowed = true;
	if (Fluid && Is == EIs::Ready && Settled < Settles)
	{
		Settled += Dt;
		if (Settled >= Settles)
		{
			Fluid->CutAnew(Number, WasBox.GetLocation());
			Rests = 0;
		}
	}
	if (!Fluid || Is != EIs::Molten)
	{
		return;
	}
	Since += Dt;
	// (one that melts on: what is stiff yet is what hasn't melted, and that is set)
	const bool bOn = Of > 0;
	Soft = SoftensIn > 0.f && !bOn ? FMath::Clamp(Since / SoftensIn, 0.f, 1.f) : 1.f;
	if (Hardens > 0.f)
	{
		Hard = FMath::Min(Hard + Dt / Hardens, 1.f);
	}
	else
	{
		Hard = FMath::Max(Hard - Dt / FMath::Max(SoftensIn, 0.05f), 0.f);
		if (Left > 0)
		{
			MeltsOn(double(Dt));
			if (!Fluid)
			{
				return;
			}
		}
	}
	// (As thick in so long again and again: what is felt of a thickness goes by how many times another it is.)
	const float Its = FMath::Max(Will.Behaviour.Viscosity, 0.01f), Loose = bOn && Hardens <= 0.f ? 1.f : FMath::Min(Soft, 1.f - Hard);
	// (And in the end just as thick as the liquid is said to be.)
	const float Thickness = Its >= SomaMeltStiff || Loose >= 1.f ? Its : FMath::Exp(FMath::Lerp(FMath::Loge(SomaMeltStiff), FMath::Loge(Its), Loose));
	if (FMath::Abs(Thickness - Told) > 0.001f * Thickness || (Loose >= 1.f && Told != Thickness))
	{
		Told = Thickness;
		FSomaLiquid Now = Will;
		Now.Behaviour.Viscosity = Thickness;
		Fluid->SetLiquid(Number, Now);
	}
}

void USomaMeltComponent::Paints()
{
	if (!Paint || !Made.IsValid())
	{
		return;
	}
	// How far a point is still moved onto what the thing's own surface was, while it is where it was: as far as the liquid's skin may be off it, that is about a particle, and what it lies lower.
	const float Apart = Made->Spacing, Near = 1.25f * Apart + (Shape == ESomaMeltShape::Box ? FMath::Max(Lower, 0.f) : 0.f);
	Paint->SetVectorParameterValue(TEXT("Its"), FLinearColor(bFromAbove ? 1.f : 6.f, Near, SomaMeltMoves * Apart, SomaMeltMoved * Apart));
	Paint->SetVectorParameterValue(TEXT("More"), FLinearColor(WasHalf.Z, 0.5f, Hard, Apart));
	Paint->SetVectorParameterValue(TEXT("Joints"), FLinearColor(JointsDeep, 0.8f, bFromAbove && Neighbours.Num() > 0 ? Around : 0.f, High));
}

void USomaMeltComponent::Tones()
{
	FLinearColor All;
	if (bToned || !Fluid || !Tone || !Tone->Looks())
	{
		return;
	}
	bToned = true;
	if (!bLeavesFilm || !Tone->Get(All))
	{
		return;
	}
	Will.bLeavesFilm = true;
	Colours(Will.Look, All);
	FSomaLiquid Now = Will;
	Now.Behaviour.Viscosity = Told;
	Fluid->SetLiquid(Number, Now);
}

void USomaMeltComponent::Colours(FSomaLiquidLook& Look, const FLinearColor& All) const
{
	// (as SomaMeltedLighter of SomaMelted.ush has it, so that a lump on somebody and the coat round it are alike)
	FLinearColor Its(All.R * DarkMolten, All.G * DarkMolten, All.B * DarkMolten);
	const float Light = Its.GetLuminance();
	if (Light < LightMolten)
	{
		Its = Light > 0.001f ? Its * (LightMolten / Light) : FLinearColor(LightMolten, LightMolten, LightMolten);
	}
	Its.A = 1.f;
	Look.Colour = Look.RimColour = Look.BeadColour = Look.CoatColour = Its;
	Look.Iridescence = Look.CoatTints = 0.f;
	// (nothing is seen through stone, however thin it lies)
	Look.CoatShows = Look.CoatShowsLeft = SomaMeltCovers;
	Look.CoatRoughness = Look.CoatRoughnessOnCloth = RoughMolten;
	Look.CoatShine = 0.5f;
}

bool USomaMeltComponent::GetTone(FLinearColor& OutTone) const
{
	return Tone && Tone->Get(OutTone);
}

void USomaMeltComponent::Swaps()
{
	bSwapped = true;
	float Most = 0.f;
	const float Gone = GetGone(Most);
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: seen as liquid %.3f s after it began to melt; its pattern is seen %.2f cm higher than it lies; its liquid has gone %.2f cm on the average by then, %.2f at the most"), *GetPathName(), Since, High, Gone, Most);
	if (UPrimitiveComponent* What = Was.Get())
	{
		bWasSeen = What->GetVisibleFlag();
		What->SetVisibility(false);
	}
	OnLiquid.Broadcast(this);
}

void USomaMeltComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (Is == EIs::Readying)
	{
		Readies(DeltaTime);
		return;
	}
	if (Fluid && Is == EIs::Hard)
	{
		if (StaysFor > 0.f && (StaysFor -= DeltaTime) <= 0.f)
		{
			SetsLoose();
		}
		// (Somebody's breath had come to it before it set. It costs nothing from when that has thawed off it, and it has been drawn without.)
		Rests = StaysFor > 0.f || (Hole && !bHoleLies) || Fluid->HasCold() ? 0 : Rests + 1;
		if (Rests > SomaMeltSkinned)
		{
			Fluid->SetComponentTickEnabled(false);
			SetComponentTickEnabled(false);
		}
		return;
	}
	if (!Fluid || (Is != EIs::Molten && Is != EIs::Ready))
	{
		SetComponentTickEnabled(false);
		return;
	}
	if (!bFollowed && Is == EIs::Molten && Fluid->GetNumAway() == Fluid->GetNumParticles())
	{
		// (all of it is put away, for nobody sees it, or has run off: then it takes no steps and tells of none. It sets all the same.)
		Follows(DeltaTime);
		if (!Fluid)
		{
			// (whoever was told that it no longer bears them has put it back)
			return;
		}
	}
	bFollowed = false;
	if (Stands && !bSwapped && Stands->Looks())
	{
		High = Stands->Get();
	}
	Paints();
	Tones();
	if (Is == EIs::Ready)
	{
		// (Once it lies still and has its skin nothing more is done of it. As stiff as it is until then it has not gone from where it was put.)
		++Rests;
		const bool bLies = Settled >= Settles && (Settles <= 0.f || Rests > SomaMeltSkinned);
		if (bLies && (!FApp::CanEverRender() || (Fluid->HasSkin(Number) && (!Stands || Stands->Looks()) && (!Tone || bToned))))
		{
			Fluid->SetComponentTickEnabled(false);
			SetComponentTickEnabled(false);
		}
		return;
	}
	if (bKeptBack && (Stands->Looks() || Since > SomaMeltUnseen))
	{
		bKeptBack = false;
		Fluid->KeepBack(false);
	}
	// (the thing goes once its liquid is seen, and not before: for the one frame in which both are there they look the same)
	if (!bSwapped && (!FApp::CanEverRender() || Fluid->IsDrawn(Number) || Since > SomaMeltUnseen))
	{
		Swaps();
		if (!IsRegistered())
		{
			// (whoever heard that it is seen as liquid now has taken it away)
			return;
		}
	}
	// (Not before its liquid has taken the thing's place, however soon it was told to set: it would stay out of the picture for good, and the thing in it. Nor if it has been told to melt again since.)
	if (Hard >= 1.f && Hardens > 0.f && bSwapped)
	{
		// It is stone again: nothing of it goes anywhere until it is told to, and no cold comes to it.
		Is = EIs::Hard;
		// (what is listening may take some of it away yet: it is drawn once more, and then costs nothing)
		SetsButHole();
		Fluid->Freezes = 0.f;
		if (Hole)
		{
			ThinsAgain();
		}
		OnHard.Broadcast(this);
	}
}

float USomaMeltComponent::GetGone(float& OutMost) const
{
	OutMost = 0.f;
	return Fluid ? Fluid->GetGone(Number, WasBox.GetLocation(), &OutMost) : 0.f;
}

void USomaMeltComponent::Harden(float Within)
{
	if (Is == EIs::Molten)
	{
		Hardens = FMath::Max(Within, 0.01f);
	}
	else if (StaysFor > 0.f)
	{
		SetsLoose();
	}
}

void USomaMeltComponent::LetsGo()
{
	if (Fluid)
	{
		Fluid->OnBeforeSteps.Remove(Hears);
		RemoveTickPrerequisiteComponent(Fluid);
		Fluid->DestroyComponent();
		Fluid = nullptr;
	}
	Hears.Reset();
	Stays = Hole = nullptr;
	bHoleLies = false;
	StaysFor = 0.f;
	Number = INDEX_NONE;
	Paint = nullptr;
	PhotoColour = PhotoRelief = PhotoDeep = PhotoRest = nullptr;
	Stands.Reset();
	High = 0.f;
	Tone.Reset();
	Photos.Reset();
	PhotoSides.Reset();
	DropCamera();
}

void USomaMeltComponent::DropCamera()
{
	if (Camera)
	{
		Camera->DestroyComponent();
		Camera = nullptr;
	}
}

void USomaMeltComponent::PutBack()
{
	if (Is == EIs::Whole)
	{
		return;
	}
	// (Nothing of the thing is touched that its melting hadn't changed: a game may have hidden it itself while it only stood by. And that comes last, for whoever is told of what stands on it again may have it melt there and then.)
	UPrimitiveComponent* What = Was.Get();
	const bool bShows = bSwapped && bWasSeen, bStops = bGaveWay;
	const ECollisionEnabled::Type Solid = WasSolid;
	Is = EIs::Whole;
	SetComponentTickEnabled(false);
	LetsGo();
	Was.Reset();
	Soft = Hard = 0.f;
	Left = Of = 0;
	bSwapped = bGaveWay = bKeptBack = false;
	if (What && bShows)
	{
		What->SetVisibility(true);
	}
	if (What && bStops)
	{
		What->SetCollisionEnabled(Solid);
	}
}
