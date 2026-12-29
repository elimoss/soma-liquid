#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class FRHITexture;
class FSomaThickCoatGpu;
class FSomaWetMapGpu;
class UMaterialInstanceDynamic;
class USkinnedMeshComponent;
class UTexture2D;
class UTextureRenderTargetVolume;
struct FSomaThickCoatLay;
struct FSomaThickCoatStep;
struct FSomaWetMapMesh;

/**
 * How the bones of one skinned mesh have turned since its reference pose, as a small texture: by that the vertex shader knows which way the thick coat stands out at the mesh's creases (FSomaThickCoatLay::Creases). Only for a mesh that has any and goes with its bones.
 */
class FSomaThickTurns
{
public:
	/** Bones: whose, as the mesh numbers them; Lod: of which level of detail they are. */
	FSomaThickTurns(TConstArrayView<int32> Bones, int32 Lod);
	/** They are as they are now on that mesh. Goes: how each of its bones has moved (USkinnedMeshComponent::GetCurrentRefToLocalMatrices). */
	void Follows(TConstArrayView<FMatrix44f> Goes);
	/** The same for a mesh that nobody has asked for that yet: only if it has moved since the last time. */
	void Follows(const USkinnedMeshComponent& Mesh);
	/** The coat's material finds them there. */
	void Dresses(UMaterialInstanceDynamic& Is) const;
	/** For another mesh with the same bones. */
	TSharedRef<FSomaThickTurns> Another() const { return MakeShared<FSomaThickTurns>(Bones, Lod); }

private:
	TArray<int32> Bones;
	int32 Lod = 0;
	/** What the texture has: a row to a bone, with where its three axes point to now. */
	TArray<FVector4f> Rows;
	TStrongObjectPtr<UTexture2D> Table;
	uint32 MovedAt = MAX_uint32;
};

/**
 * The thick coat of a viscous liquid on one skinned mesh, on top of the mesh's film (FSomaWetMap, which makes it, feeds it and draws it): the game's side of FSomaThickCoatGpu. Laid out beside the game, and then moved one step for each tick of its world.
 * It takes a second or more to lay one out (FSomaThickCoatLay). The last few that were made are kept, so the next mesh component that shows the same mesh has its own at once.
 */
class FSomaThickCoat
{
public:
	/** Whether there can be any here: the console variable soma.FluidThickCoat, a renderer, and the plugin's material for it. */
	static bool CanBe();

	/** Whether they are laid out as soon as a mesh is near a liquid that leaves one, and not only when the first of it lies on the mesh: the console variable soma.ThickCoatAhead. */
	static bool GoesAhead();

	/**
	 * Begins to lay one out, if none is kept for such a mesh. Read: the mesh as its film was laid out from it (Film, laid out). Lod, VertexOf: which level of detail its vertices are of, and which of that level's vertices each is (none: the same).
	 * bByBones: the mesh goes with its bones, and is not a cloth that something else moves.
	 */
	FSomaThickCoat(const USkinnedMeshComponent& Mesh, int32 Lod, TConstArrayView<int32> VertexOf, const TSharedRef<const FSomaWetMapMesh, ESPMode::ThreadSafe>& Read, const TSharedRef<const FSomaWetMapGpu, ESPMode::ThreadSafe>& Film, bool bByBones);

	/** Whether the coat may still be as thick at each place of this mesh as it could be when it was laid out (FSomaThickCoats::OnLays: whoever listens may know more of the mesh by now, whose it is for example). Goes by some hundred of its vertices. */
	bool Fits(const USkinnedMeshComponent& Mesh) const;
	/** Laid out, and the shaders that draw it on this mesh are there. */
	bool IsLaid();
	/** It is still being laid out, or its shaders are still being made. */
	bool IsComing() { return !IsLaid() && Laying.IsValid(); }
	/** Laid out, and it can be moved and drawn: with the first time that it says so the coat has its memory on the graphics chip. */
	bool IsReady();
	/** Gives that memory back. What is laid out stays, so it is ready again as soon as it is asked for. */
	void LetsGo();
	/** The numbers and the texture by which its material finds it (M_SomaLiquidThick). */
	void Dresses(UMaterialInstanceDynamic& Is) const;
	UTextureRenderTargetVolume* GetVolume() const { return Volume.Get(); }
	/** For the mesh's creases: how its bones have turned. Null: it has none, or none that go with its bones (FSomaThickCoatLay::bCreasesByBones). */
	const TSharedPtr<FSomaThickTurns>& GetTurns() const { return Turns; }
	const TSharedPtr<FSomaThickCoatGpu, ESPMode::ThreadSafe>& GetGpu() const { return Gpu; }

	/** The film under it has changed, or something lies on it: it moves for some time from now on. */
	void Stirs() { AwakeFor = AwakeSeconds; }
	/** For the next step: the mesh is in a pool of the liquid whose surface is at this height in the world (cm). What is under it comes out with a fresh coat. */
	void Dips(double Surface) { Pool = Surface; }
	/** A step of so many seconds. Film: gives the film's texture on the drawing thread. Thick: how thick a fresh coat of each of the film's four liquids is (cm). Runs, Rests: as FSomaLiquidLook::CoatRuns and CoatRests say. */
	void Steps(const USkinnedMeshComponent& Mesh, TFunction<FRHITexture*()>&& Film, const FVector4f& Thick, float Runs, float Rests, float DeltaTime);
	/** It is as thick as the coat that this volume was copied from, as soon as it is ready. */
	void TakesOver(UTextureRenderTargetVolume* Was) { Before.Reset(Was); }

	/** A volume like this one, for a copy; and a getter of its texture for the drawing thread. */
	static UTextureRenderTargetVolume* MakeVolume(UObject* Outer, const FIntVector& Size);
	static TFunction<FRHITexture*()> TextureOf(const UTextureRenderTargetVolume* Is);

private:
	/** A coat that nothing has come to, and on a body that hasn't turned, is at rest after so long (s). */
	static constexpr float AwakeSeconds = 12.f;

	using FLaid = TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe>;
	/** One that was laid out, by what it was laid out from (FSomaThickCoatLay::KeyOf). */
	struct FKept
	{
		uint64 Key = 0;
		UE::Tasks::TTask<FLaid> Laying;
	};
	/** The last few that were asked for, the latest at the end. */
	static TArray<FKept>& Kept();
	static constexpr int32 KeptMost = 12;

	/** Some of the mesh's vertices, as OnLays was handed them, and what it said of them. */
	TArray<FVector3f> AsksAt, AsksFaces;
	TArray<float> Told;

	/** Valid until what it came to is in Lay (none: there can be no coat on this mesh). */
	UE::Tasks::TTask<FLaid> Laying;
	FLaid Lay;
	TSharedPtr<FSomaThickCoatGpu, ESPMode::ThreadSafe> Gpu;
	/** The shader pipelines that the mesh is drawn with once the coat is on it, as they are made ready. The engine leaves a mesh out of the picture for as long as those of its materials are missing. */
	FGraphEventArray Shaders;
	int32 LodOf = 0;
	bool bReady = false;
	float AwakeFor = AwakeSeconds;
	TOptional<double> Pool;
	/** soma.ThickCoatTrace. */
	void Traces(FSomaThickCoatStep& By, const USkinnedMeshComponent& Mesh);
	float TracesIn = 0.f;
	/** What the steps have taken of the game's thread since the last trace (s), and how many there were. */
	double Took = 0.0;
	int32 Times = 0;
	/** Which way was down for each of its bones as it was last found to have turned. */
	TArray<FVector4f> DownsThen;
	TStrongObjectPtr<UTextureRenderTargetVolume> Volume;
	TStrongObjectPtr<UTextureRenderTargetVolume> Before;
	/** The table of the mesh's creases (FSomaThickCoatLay::Creases; none: it has no creases), and how its bones have turned (none: they turn no crease). */
	TStrongObjectPtr<UTexture2D> Creases;
	TSharedPtr<FSomaThickTurns> Turns;
	FString Name;
};
