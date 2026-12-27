#pragma once

#include "CoreMinimal.h"
#include "SomaFluidSolver.h"
#include "UObject/WeakObjectPtr.h"

class UPrimitiveComponent;
class FSomaFluidLimbs;
struct FSomaLiquidPush;

/**
 * What the loose liquid does to what it runs into. The solver says with what the liquid pushed each part of a body in a
 * frame's steps (FSomaFluidSolver::PushOf). Here that is given to the part, as physics has it, and the body is told:
 * of what comes quicker than a body can take a step as a blow (FSomaFluidLimbs::Struck), of what goes on for longer as a
 * push that its legs stand against (Pushed). And whoever else listens hears of both (USomaFluidComponent::OnPushed).
 *
 * Nothing in here knows a gob from a stream, or one liquid from another. Liquid at rest gives nothing, what runs onto a body
 * a steady push, and what is thrown at it a blow, by how much there is of it, how heavy it is and how fast it came.
 */
class FSomaFluidPushes
{
public:
	/** Who is to have it. Nobody: nothing solid gets a number, and the solver works nothing out. */
	struct FWho
	{
		/** Bodies made of parts (FSomaFluidLimbs). */
		bool bBodies = true;
		/** Things that physics moves. */
		bool bThings = true;
		/** Somebody listens, and is told of those, and of all else that can move. */
		bool bTells = false;
	};
	/**
	 * What is solid to the liquid is about to be found afresh. The numbers given out until now are the frame's before, and whatever is asked for again gets the one it had. Origin: where the
	 * solver's space is in the world.
	 */
	SOMALIQUID_API void Begins(const FVector& Origin, const FWho& Asks);
	/** The number of a thing among what is solid to the liquid (FSomaFluidSolids::FShape::Part), or (Bone) of one of the bodies that a skeletal mesh has in physics, or (Nth) of one piece of a mesh of many instances. 0: it is not to be told of any push. */
	SOMALIQUID_API int32 NumberOf(UPrimitiveComponent* Thing, FName Bone = NAME_None, int32 Nth = INDEX_NONE);
	/**
	 * Gives the points of one of a body's meshes their numbers (FSomaFluidSolids::FCloud::Part): each has that of the part of the body it is of.
	 * Limbs: the body, whose parts they are (none: the points get no number). NumVerts: how many vertices the mesh has. Finds: says which part each of
	 * them is of; asked for once. PartOf: that, which the mesh keeps (empty: not known yet).
	 */
	void Numbers(const TSharedPtr<FSomaFluidLimbs>& Limbs, int32 NumVerts, TFunctionRef<void(TArray<int32>&)> Finds, TArray<int32>& PartOf, FSomaFluidSolids::FCloud& Cloud);
	/**
	 * Hands on what the last steps pushed with. Called each frame, with nothing where there were no steps: a push that has
	 * ended is to run out. bBefore: what is solid has been found afresh since those steps, whose numbers are thus the ones before.
	 * Seconds: how long this frame of the game is. By: who it is that pushes. OutTold: what those who listen are to hear is added to it.
	 */
	void Gives(TConstArrayView<FSomaFluidSolver::FPush> Push, bool bBefore, float Seconds, const UObject* By, TArray<FSomaLiquidPush>& OutTold);
	/** Whether physics moves what has that number, a body's part or a thing that lies loose: not only its game. bBefore: as Gives has it. */
	bool IsLoose(int32 Number, bool bBefore) const;
	/** How fast the fastest of the liquid goes as the steps are begun whose push comes next (cm/s): none of it comes at anybody faster than that. */
	float Fastest = 0.f;

	/** Somebody or something that has been pushed. */
	struct FBody
	{
		/** What it is made of, if that is parts; and the mesh that has its physics (of a mesh of many instances: which of them it is). */
		TSharedPtr<FSomaFluidLimbs> Limbs;
		TWeakObjectPtr<UPrimitiveComponent> Mesh;
		int32 Nth = INDEX_NONE;
		/** How much there is behind each of its parts when that is struck (kg): the part itself, and something of all that it hangs together with. */
		TArray<double> Behind;
		/** How far each of those parts (the thing: the first) is taken to have a coat of liquid lying on it, and not to be struck: 0 to 1. */
		TArray<double> Coats;
		/** The push it has had over about the time it takes to step (N): what its legs are told to stand against. */
		FVector Steady = FVector::ZeroVector;
		bool bTold = false;
		/** In this frame: what each of its parts got (kg cm/s), where (the world), and how fast the liquid came at it (cm/s); and all of that together. */
		struct FGot
		{
			FName Bone;
			FVector Push = FVector::ZeroVector;
			FVector At = FVector::ZeroVector;
			double Came = 0.0;
		};
		TArray<FGot> Got;
		FVector Given = FVector::ZeroVector;
		/** One of its parts gets that much more (a part may be struck, and have the blow on another go through into it as well). */
		void Gets(FName Bone, const FVector& Push, const FVector& At, double Came);
		/** In this frame: all that the liquid lost on it (kg cm/s), whether its parts could take that or not. */
		FVector Lost = FVector::ZeroVector;
		/** Since Forgets: the hardest it was pushed for longer than a blow (N), and all that was a blow (kg cm/s). For saying so. */
		double SaidPush = 0.0;
		double SaidBlow = 0.0;
		double SaidLost = 0.0;
		FName SaidMost;
	};
	TArray<FBody> Bodies;
	void Forgets();

private:
	/** What has a number: a part of a body, or a thing; and where its weight lay (in the world) when what is solid was found. */
	struct FPushed
	{
		TSharedPtr<FSomaFluidLimbs> Limbs;
		int32 Part = INDEX_NONE;
		TWeakObjectPtr<UPrimitiveComponent> Mesh;
		FName Bone;
		int32 Nth = INDEX_NONE;
		FVector Centre = FVector::ZeroVector;
	};
	struct FNumbers
	{
		/** (the first is nobody's) */
		TArray<FPushed> Of;
		FVector Origin = FVector::ZeroVector;
	};
	FNumbers Now;
	FNumbers Before;
	/**
	 * Whose each number is, and of a body how many it has, one for each of its parts. It stays theirs while the liquid is near them: what lies on other liquid goes by the number of
	 * what that leaned on a step ago (FSomaFluidSolver::Leans), and if something else had the number by then, that was given the push: an orb burst on a wall, and a stone at the
	 * other end of the room jumped.
	 */
	struct FWhose
	{
		TWeakObjectPtr<const UPrimitiveComponent> Mesh;
		FName Bone;
		int32 Nth = INDEX_NONE;
		friend bool operator==(const FWhose& A, const FWhose& B) { return A.Mesh == B.Mesh && A.Bone == B.Bone && A.Nth == B.Nth; }
		friend uint32 GetTypeHash(const FWhose& Of) { return HashCombineFast(HashCombineFast(GetTypeHash(Of.Mesh), GetTypeHash(Of.Bone)), GetTypeHash(Of.Nth)); }
	};
	struct FKept
	{
		int32 First = 0;
		int32 Num = 0;
		/** When it was last asked for (Rounds). */
		uint32 Asked = 0;
	};
	TMap<FWhose, FKept> Kept;
	/** Which numbers are somebody's (the first is nobody's, and never given). */
	TBitArray<> Taken;
	/** How many times what is solid has been found. */
	uint32 Rounds = 0;
	/** The first of so many numbers for somebody: those they had, or if they had none the first that are free. There is room for them in Now. */
	int32 Keeps(const FWhose& Whose, int32 Num);
	FWho Who;
	/** How long the frame before this one was (s): the steps whose push is handed on are that one's. */
	float Went = 0.f;

	/** The number of the first of a body's parts, the rest following in the order that it has them. 0: it is not to be told of any push. */
	int32 NumberOf(const TSharedPtr<FSomaFluidLimbs>& Limbs);
	/**
	 * What a part of a body was struck with and cannot take goes to what it is driven against by it: the arm that hangs at somebody's side is
	 * pressed into their ribs. Whose: that part's number among those of Its. At, Way: where it was struck, and which way. Left: how much of
	 * the blow is left (kg cm/s). Came: how fast the liquid did (cm/s). Took: for how long (s).
	 */
	void GoesThrough(FBody& Body, const FNumbers& Its, int32 Whose, FVector At, const FVector& Way, double Left, double Came, double Took) const;
	/** The one whose parts these are, or whose physics this mesh is, or that instance of it (Limbs: none); made if there is none yet. */
	FBody& BodyOf(const TSharedPtr<FSomaFluidLimbs>& Limbs, UPrimitiveComponent* Mesh, int32 Nth);
};
