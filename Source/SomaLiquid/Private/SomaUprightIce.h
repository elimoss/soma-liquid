#pragma once

#include "CoreMinimal.h"
#include "SomaCold.h"

class FSomaUprightMesh;
class FSomaUprightSheet;

/**
 * The cold in the surface of a pool that stands on its side (USomaUprightPoolComponent): how cold each place of its sheet is, for how long it stays so, and where it is solid. It takes cold as the ice of a pool in a floor
 * does (USomaPoolIceComponent), and with the same numbers: what gets enough of it sets, with whatever waves are on it just then, stands so for as long as that cold said, cracks, and is liquid again a little later. Nobody
 * treads on it, so it bears nothing and has no floes.
 */
class FSomaUprightIce
{
public:
	/** Some cold, or warmth, for a frame. Stands: the pool's own space, in the world. Readily: how much of it goes in (1: all of it). bHardens: it gets solid by that, and not only thick. Now: the world's time (s). Says whether it took any. */
	bool Takes(const FSomaCold& By, const FTransform& Stands, FSomaUprightSheet& Of, double Readily, bool bHardens, double Now);

	/** So much time goes by (s). */
	void Goes(double Seconds, FSomaUprightSheet& Of);

	/** Somebody goes through it there: it breaks as wide as that. */
	void Breaks(double Aside, double Up, double Radius, FSomaUprightSheet& Of);

	/** All of it is gone, at once. */
	void Forgets(FSomaUprightSheet& Of);

	/** There is cold in it anywhere. */
	bool IsAny() const { return bAny; }
	/** Whether it looks any other than it did when this was asked last. */
	bool TakesChange();
	/** How cold a place is (0: not at all; 1: as cold as can be, and so solid if its liquid hardens), and whether it is solid there. */
	double At(double Aside, double Up, const FSomaUprightSheet& Of) const;
	bool IsSolidAt(double Aside, double Up, const FSomaUprightSheet& Of) const;
	/** How much of the opening is solid (0 to 1). */
	double GetSolid() const { return Solid; }

	/** For each corner of its picture what the material of ice asks for (as USomaPoolIceComponent has it): how cold it is, how much of it is cracks and how far it has given way, and when it set and how high it stood then. */
	void Paints(const FSomaUprightMesh& On, const FSomaUprightSheet& Of, TArray<FColor>& OutSays, TArray<FVector2D>& OutFroze);

	/** What it has done since it was asked last: how many places of it, and about where (its own space). False: nothing of that kind. */
	bool TakesNews(ESomaIce What, int32& OutPlaces, FVector& OutAt);

private:
	enum EIs : uint8 { IsSolid = 1, Melts = 2, Cracked = 4, Chilled = 8, Stiff = 16 };

	void Fits(const FSomaUprightSheet& Of);
	void Does(ESomaIce What, int32 Place, const FSomaUprightSheet& Of);

	TArray<float> Cold;
	TArray<float> Stays;
	TArray<float> SetAt;
	TArray<uint8> Is;
	/** What is drawn of it, evened out so that it ends in a round line: how cold, how cracked and how far given way. */
	TArray<FVector3f> Drawn;
	TArray<FVector3f> Scratch;
	int32 NumY = 0;
	int32 NumZ = 0;
	double Solid = 0.0;
	float ThawsIn = 2.5f;
	bool bAny = false;
	bool bChanged = false;
	FVector SumAt[3] = { FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector };
	int32 SumOf[3] = { 0, 0, 0 };
};
