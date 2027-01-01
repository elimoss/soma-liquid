#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaCold.h"
#include "SomaLiquidTryCommandlet.generated.h"

class UActorComponent;
class UPrimitiveComponent;
class USceneComponent;
class USomaLiquidComponent;
class USomaUprightPoolComponent;
struct FSomaLiquidStage;
struct FSomaOrbStruck;

/**
 * The plugin tried by itself, in an empty world without a game, and without a renderer or with one (FSomaLiquidStage): every liquid there is, a pour on a floor, an orb against a box and against a body, a pool that is
 * dripped into, a skeletal mesh that is wetted and dried, one that is drawn by masked materials alone, a spout and a drain, a pool and a spout with nothing set, a landscape, that what is pushed is what the liquid is at,
 * what falls into a deep pool, is shot into it or bursts out of it, what a metal is drawn in, an upright pool of a gel that something comes out of, what cold does to pools and to loose liquid, and what a pull does with
 * liquid that it holds and with liquid that it only draws, how fast ripples go, and that drops at impossible places or speeds are left out.
 *
 *   -run=SomaLiquidTry [-Only=Cold, Splashes, Pulls, Creases, Films, Waves, Wild or Materials] (what cold does alone, what is struck out of a pool, or what a pull does, in a minute; or whether the materials read the numbers that they are to, or impossible drops are left out, in seconds) [-Set=name=value,name=value] (console variables)
 *
 * Each finding is a line in the log (LogSomaLiquidTest), the last line says how many were right, and it ends with 0 if all were. Tools/try.py runs it.
 */
UCLASS()
class USomaLiquidTryCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;

private:
	/** What goes into deep pools and out of them, and what that strikes up (USomaSplashComponent). */
	void Splashes(FSomaLiquidStage& On);

	/** What cold does to pools and to loose liquid (USomaColds): each liquid sets in its own way, bears, and thaws. */
	void Freezes(FSomaLiquidStage& On);

	UFUNCTION()
	void Struck(const FSomaOrbStruck& What);
	UFUNCTION()
	void Splashed(USomaLiquidComponent* Pool, FVector At, float How, float Volume);
	UFUNCTION()
	void Passed(USomaUprightPoolComponent* Pool, AActor* Who, FVector At, FVector Going);

	UFUNCTION()
	void Iced(USceneComponent* What, ESomaIce Does, FVector At, float Area);
	/** One who takes whatever it hears of out of the world, there and then. */
	UFUNCTION()
	void Takes(USceneComponent* What, ESomaIce Does, FVector At, float Area);

	/** What an orb has struck: whose body, which mesh or thing, and with how much of it. */
	struct FStruck
	{
		TWeakObjectPtr<AActor> Body;
		TWeakObjectPtr<UPrimitiveComponent> Mesh;
		float Share = 0.f;
	};
	TArray<FStruck> Has;
	/** How much it was told of that has splashed (cm3). */
	double Told = 0.0;
	/** Who has gone through an upright pool, and how fast out of its opening (cm/s; less than nothing: into it). */
	TArray<TPair<TWeakObjectPtr<AActor>, double>> Through;

	/** How often it was told that ice sets, cracks and gives way (ESomaIce). */
	int32 Ices[3] = {};
	/** What goes when it hears of ice that no pool has (Takes), and how often it has heard of any. */
	TWeakObjectPtr<UActorComponent> Nameless;
	int32 Taken = 0;
};
