#include "SomaFluidGround.h"

#include "Chaos/HeightField.h"
#include "Chaos/ImplicitObject.h"
#include "Components/PrimitiveComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsInterfaceDeclaresCore.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/PhysicsInterfaceCore.h"

/** How far round the liquid such ground is read (cm): what runs over it has half a second or so before the next piece is to be read. */
static constexpr double SomaFluidGroundRound = 300.0;

bool FSomaFluidGround::Has(TConstArrayView<FBox> Boxes) const
{
	for (const FBox& Each : Boxes)
	{
		if (!Read.ContainsByPredicate([&Each](const FBox& Had) { return Had.IsInsideXY(Each); }))
		{
			return false;
		}
	}
	return true;
}

bool FSomaFluidGround::Reads(const UPrimitiveComponent& Thing, TConstArrayView<FBox> Boxes, const FVector& Origin, FSomaFluidSolids::FSurface& Into)
{
	const FBodyInstance* Body = Thing.GetBodyInstance();
	if (!Body || !Body->IsValidBodyInstance())
	{
		return false;
	}
	Read.Reset();
	for (const FBox& Each : Boxes)
	{
		Read.Add(Each.ExpandBy(SomaFluidGroundRound));
	}
	bool bIs = false;
	FPhysicsCommand::ExecuteRead(Body->GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
	{
		const Chaos::FRigidBodyHandle_External& Its = Actor->GetGameThreadAPI();
		const FTransform At(Its.R(), Its.X());
		const Chaos::FImplicitObjectRef Whole = Its.GetGeometry();
		if (!Whole)
		{
			return;
		}
		Whole->VisitLeafObjects([&](const Chaos::FImplicitObject* Piece, const Chaos::FRigidTransform3& In, int32, int32, int32)
		{
			// (the first is what is solid as it is drawn; a coarser one may follow, for what asks for simple shapes)
			const Chaos::FHeightField* Field = !bIs && Piece ? Piece->AsA<Chaos::FHeightField>() : nullptr;
			if (!Field)
			{
				return;
			}
			bIs = true;
			const Chaos::FRigidTransform3 Goes(FTransform(In) * At);
			TSet<int32> Had;
			TMap<int32, uint32> Places;
			const auto Place = [&](int32 Which, const Chaos::FVec3& Point)
			{
				uint32& Is = Places.FindOrAdd(Which, MAX_uint32);
				if (Is == MAX_uint32)
				{
					Is = uint32(Into.At.Add(FVector3f(FVector(Point) - Origin)));
				}
				return Is;
			};
			for (const FBox& Each : Read)
			{
				FBox Here = Each.TransformBy(FTransform(Goes).Inverse());
				Here.Min.Z = -1.e7;
				Here.Max.Z = 1.e7;
				Field->VisitTriangles(Chaos::FAABB3(Here.Min, Here.Max), Goes, [&](const Chaos::FTriangle& Triangle, int32 Which, int32 A, int32 B, int32 C)
				{
					bool bHad = false;
					Had.Add(Which, &bHad);
					if (!bHad)
					{
						Into.Triangles.Add(Place(A, Triangle[0]));
						Into.Triangles.Add(Place(B, Triangle[1]));
						Into.Triangles.Add(Place(C, Triangle[2]));
					}
				});
			}
		});
	});
	return bIs;
}
