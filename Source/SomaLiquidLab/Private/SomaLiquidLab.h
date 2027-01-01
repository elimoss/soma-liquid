#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "SomaLiquids.h"
#include "SomaLiquidLab.generated.h"

class ADirectionalLight;
class ASkyLight;
class UStaticMeshComponent;
class USomaLiquidColumnComponent;
class USomaLiquidComponent;
class USomaSpoutComponent;

/**
 * Experimental. A bare room to look at the plugin's liquids in: one scene at a time, a camera that stands still, and nobody there. The moving pictures in README.md are filmed in it, by
 *
 *     python3 Tools/try.py build film
 *
 * and any of its scenes can be looked at live in any project that has the plugin:
 *
 *     UnrealEditor <project> "/Engine/Maps/Entry?game=/Script/SomaLiquidLab.SomaLiquidLab" -game -LiquidLab=honey
 *
 * A scene is a function that puts things into the room and says what happens when. Each uses the plugin as a game does, by its public headers alone, so they are examples as well. For one more: write its function and
 * name it in StartPlay, and in SCENES of Tools/try.py.
 *
 *   -LiquidLab=<scene>       honey (if none is named), kinds, splash, ice, melt, upright, title, column, falls, tube, pillar, streams, coat
 *   -LiquidLabFilm=<folder>  a picture of every second frame goes there (0000.png, 0001.png, ...), and the program ends with the scene. The room's time goes by even frames then, sixty a second, however
 *                            long each takes to draw, and a picture is half as wide and high as what is drawn (-ResX, -ResY), four points to one. Without it the scene goes on for as long as the window is open.
 *   -LiquidLabStills=<s>,... with a folder: pictures at these seconds of the scene alone, and it ends after the last of them
 *   -Set=<name>=<value>,...  console variables that are set before anything is put into the room
 */
UCLASS(NotBlueprintable)
class ASomaLiquidLab : public AGameModeBase
{
	GENERATED_BODY()

public:
	ASomaLiquidLab();
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// ---- The scenes

	void Honey();
	void Kinds();
	void Splash();
	void Ice();
	void Melt();
	void Upright();
	void Column();
	void Falls();
	void Tube();
	void Pillar();
	void Streams();
	void Coat();
	void Title();

	// ---- What they are put together with (cm and seconds; the camera looks along x, y is to its right)

	/** How fine the loose liquid is (cm), and how many particles of it there may be. Before any liquid. */
	void Fine(float Size, int32 Most);
	/** One of the engine's own meshes about a place, so large. */
	UStaticMeshComponent* Put(const TCHAR* Mesh, const FVector& Middle, const FVector& Size, const FLinearColor& Colour);
	/** The liquid of the scene, or the one that it is to be seen with instead (-LiquidLabOf=pearl). */
	FSomaLiquid Of(ESomaLiquidPreset Preset) const;
	/** A liquid that is poured straight down, from the scene's beginning on. */
	USomaSpoutComponent* Pours(ESomaLiquidPreset Preset, const FVector& From, float Flow, float Speed);
	/** Loose liquid that has fallen as low as this is gone. */
	void GoneUnder(double Height);
	/** A basin with a pool in it, reaching so far to either side, its surface so high over the floor, and so deep. */
	USomaLiquidComponent* Basin(ESomaLiquidPreset Preset, const FVector2D& Half, double Level, double Deep);
	/** A ball that is let go and falls by its own weight. */
	UStaticMeshComponent* Throws(const FVector& From, const FVector& Going, double Size, const FLinearColor& Colour);
	/** The room's sun and sky are so bright (1: as they are for every scene that doesn't say). */
	void Dims(float Sunlight, float Skylight);
	/** Where the scene is seen from, and what of it: so wide a picture at that place. */
	void Seen(const FVector& From, const FVector& Middle, double Wide);
	/** This happens then. */
	void At(double Time, TFunction<void()> Does) { Waiting.Emplace(Time, MoveTemp(Does)); }

	void Room();
	void Pictured(int32 Width, int32 Height, const TArray<FColor>& Bitmap);

	/** What is still to happen, and what is done in every frame (with how long that is). */
	TArray<TPair<double, TFunction<void()>>> Waiting;
	TFunction<void(double Dt)> Always;
	/** How long the scene goes on before the first picture, and how long it is seen. Now: 0 at the first picture. */
	double Before = 1.0;
	double Lasts = 6.0;

	/** A film that is to run round goes on for so long after its end, and that goes over into its first pictures (0: it does not run round). */
	double Joins = 0.0;
	double Now = 0.0;

	UPROPERTY(Transient)
	TObjectPtr<ADirectionalLight> Sun;
	UPROPERTY(Transient)
	TObjectPtr<ASkyLight> Sky;
	UPROPERTY(Transient)
	TObjectPtr<AActor> Camera;
	/** Whatever hangs on nothing else in the room, such as a spout. */
	UPROPERTY(Transient)
	TObjectPtr<AActor> Holds;
	/** The columns that are to fall (the scene falls). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USomaLiquidColumnComponent>> ToFall;

	FString Scene = TEXT("honey");
	FString Instead;
	FString Folder;
	/** The seconds at which there is a picture, if not of every second frame. */
	TArray<double> Stills;
	int64 Frame = 0;
	int32 Pictures = 0;
	/** The first pictures of a film that runs round. */
	TArray<TArray<FColor>> First;
	/** Frames of the film in which Unreal was still making something ready to be drawn: what was seen then may not look as it does. */
	int32 Unready = 0;
	FDelegateHandle Shot;
};
