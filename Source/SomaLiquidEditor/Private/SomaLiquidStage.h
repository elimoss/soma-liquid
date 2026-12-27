#pragma once

#include "CoreMinimal.h"

class AStaticMeshActor;
class UStaticMesh;
class UWorld;

DECLARE_LOG_CATEGORY_EXTERN(LogSomaLiquidTest, Log, All);

/** An empty world without a game for the plugin's tests, and the count of what they found in it. There is a renderer only with -AllowCommandletRendering (and without -nullrhi): then the liquid goes on the graphics chip, as in a game. */
struct FSomaLiquidStage
{
	explicit FSomaLiquidStage(const TCHAR* Name);
	~FSomaLiquidStage();
	UE_NONCOPYABLE(FSomaLiquidStage);

	/** What the command line sets (-Set=name=value,name=value: console variables). Before that: loose liquid has its skin although nobody sees it (soma.FluidSkinUnseen 1). */
	static void Sets(const FString& Params);
	/** Sets a console variable, and says so if there is none of that name. */
	static void SetTo(const TCHAR* Name, const TCHAR* Value);

	/** The world goes on for so long, at sixty frames a second, or as many as said. */
	void Go(double Seconds, double FramesASecond = 60.0);
	/** A block so large about a place, which liquid and bodies can't pass if it is solid. */
	AStaticMeshActor* Block(const FVector& At, const FVector& Size, bool bSolid = true);
	/** One more thing found: a line in the log, and counted. */
	void Finds(bool bRight, const FString& What);
	/** The last line: how many were right. What a commandlet ends with: 0 if all were. */
	int32 Ends(const TCHAR* Test) const;

	UWorld* World = nullptr;
	UStaticMesh* Cube = nullptr;
	int32 Right = 0;
	int32 Wrong = 0;
};
