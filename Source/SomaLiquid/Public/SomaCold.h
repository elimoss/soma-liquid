#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/Interface.h"
#include "SomaCold.generated.h"

class AActor;
class USceneComponent;

/**
 * Experimental. Cold that goes into whatever liquid it reaches, in this frame: a gust of frost, a bottle that bursts, a draught out of a cold wall. It says where it is and how much it freezes, and USomaColds::Chill
 * tells it to all that it reaches. With a little of it a liquid is harder to shear; with enough it is solid, stays so for a while, and thaws. Warmth is the same the other way round (Much below 0): a torch held to ice.
 *
 * It is a cone, from From to To, with a width at either end. With both places the same it is a ball.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaCold
{
	GENERATED_BODY()

	/** Where it begins, and where it ends (in the world). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FVector From = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FVector To = FVector::ZeroVector;

	/** How far it reaches to all sides of its middle where it begins, and where it ends (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Wide = 8.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float WideAtEnd = 60.f;

	/**
	 * How much it freezes this time in its middle: 1 is all the way from liquid to solid. Towards its sides and its end it is less. For one that goes on: in each frame DeltaSeconds over how many seconds that
	 * is to take. Below 0 it is warm, and thaws so much.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	float Much = 1.f;

	/** What is solid by it stays so for so long once no more of it comes (s), and from then on is liquid again within so much longer. What is only thickened by it has less of that to go. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float StaysFor = 7.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.05"))
	float ThawsIn = 2.5f;

	/** How far what brings it ruffles the surface of a pool of something thin (cm), as a breath or a draught does. What is so ruffled sets with its ripples in it. 0: it comes without any wind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Ruffles = 0.f;

	/** How far from From it gets if it goes on as it does (cm), for whoever has the wits to see it come: a breath that has only just left the mouth is on its way to what it is meant for. 0: no further than To. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Reaches = 0.f;

	/** Who it comes from, if from anybody. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<AActor> By;

	/**
	 * How far it gets each way before something stands in it (cm from From): so many ways across its width by as many (Ways), row by row. None: nothing does. LooksAhead finds it out.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TArray<float> Stops;
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Ways = 0;

	/** Looks what stands in it: whatever stops a ray of that channel, but nothing of these actors. Every ray is asked for anew, so for a breath ten times a second is enough: the rest of the time Stops may be handed on. */
	void LooksAhead(const UWorld* World, TConstArrayView<const AActor*> But = {}, ECollisionChannel Channel = ECC_Visibility, int32 InWays = 9);

	/** How much of it a place gets: 1 in its middle, 0 where it doesn't reach. (For many places at once: FSomaColdReach.) */
	float At(const FVector& Place) const;

	/** Whether it reaches a place, or is on its way there (Reaches): what is no further than Round (cm) beside that way counts. What stands in between isn't asked for. */
	bool ComesTo(const FVector& Place, double Round = 0.0) const;

	/** The box round all of it. */
	FBox GetBox() const;
};

/** How much of a cold each of many places gets: what is the same for all of them is worked out once. It is not to outlive the cold. */
struct SOMALIQUID_API FSomaColdReach
{
	explicit FSomaColdReach(const FSomaCold& Of);
	float At(const FVector& Place) const;

private:
	friend struct FSomaCold;
	const FSomaCold& Its;
	/** Its own three axes, the first along it; how long it is; and half of how wide a square of it holds all of its ways, one cm on. */
	FVector Along = FVector::ForwardVector;
	FVector Right = FVector::RightVector;
	FVector Up = FVector::UpVector;
	double Long = 0.0;
	double Opens = 0.0;
};

UINTERFACE(BlueprintType, Blueprintable, meta = (DisplayName = "Soma Chills"))
class SOMALIQUID_API USomaChills : public UInterface
{
	GENERATED_BODY()
};

/**
 * Experimental. Something that cold does something to. The plugin's pools and its loose liquid are this, and an actor or a component of a game's own can be: a fire that dies down, a lock that gets brittle, a beast
 * that gets slow. Whatever can be found by where it is (it has a collision) is told by itself, once in each frame that the cold reaches it. Anything else says that it answers: USomaColds::Answers.
 */
class SOMALIQUID_API ISomaChills
{
	GENERATED_BODY()

public:
	/** Cold reaches it, or passes near it: Cold.At says how much of it a place gets, and Much and that together how much it freezes there. Says whether it has taken any of it. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Soma|Cold")
	bool Chill(const FSomaCold& Cold);
};

/** What ice does (USomaColds::OnIce). */
UENUM(BlueprintType)
enum class ESomaIce : uint8
{
	/** It sets hard: from now on it bears whoever treads on it. */
	Sets,
	/** It cracks: it gives way in a moment. */
	Cracks,
	/** It gives way. */
	Gives,
};

/** Cold is let out (USomaColds::OnChill): told in each frame that it lasts. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaColdEvent, const FSomaCold&, Cold);
/** Ice does something (USomaColds::OnIce): on what (a pool; none: it is loose liquid that has set), what, about where, and how much of it does (cm2). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FSomaIceEvent, USceneComponent*, On, ESomaIce, Does, FVector, At, float, Area);

/** Experimental. The cold of a world: tells it to whatever it reaches, and says what comes of that. */
UCLASS()
class SOMALIQUID_API USomaColds : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The one of the world that something is in. */
	static USomaColds* Of(const UObject* In);

	/**
	 * Cold goes out, for this frame: it is told to all in its reach that answer to it (ISomaChills): whatever has said so (Answers; every pool and all loose liquid of the plugin's have), and every actor and component
	 * that has a collision there. Says how many of them took any of it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Cold", meta = (WorldContext = "In"))
	static int32 Chill(const UObject* In, const FSomaCold& Cold);

	/** Who is told of every cold in its world, wherever that is, though it has no collision to be found by: something that is an ISomaChills. Until it is gone, or says that it doesn't any more. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Cold", meta = (DefaultToSelf = "Who"))
	static void Answers(UObject* Who, bool bDoes = true);

	/** Told of every cold that is let out. */
	UPROPERTY(BlueprintAssignable, Category = "Soma|Cold")
	FSomaColdEvent OnChill;

	/** Told of what ice does, for a sound or whatever else a game makes of it: some times a second at the most for each piece of liquid. */
	UPROPERTY(BlueprintAssignable, Category = "Soma|Cold")
	FSomaIceEvent OnIce;

private:
	TArray<TWeakObjectPtr<UObject>> Answerers;
};
