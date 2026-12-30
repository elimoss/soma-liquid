#include "SomaLiquids.h"

#include "Misc/ScopeRWLock.h"
#include "UObject/UnrealType.h"

/** The looks that a game has given presets (SetPresetLook). A preset may be asked for on any thread. */
static FRWLock SomaLiquidsLooksLock;
static TMap<ESomaLiquidPreset, FSomaLiquidLook> SomaLiquidsLooks;

FSomaLiquidBehaviour USomaLiquids::BehaviourOfThickness(float Thick)
{
	// Water at one end, thick honey at the other; how hard it is to shear goes by the same ratio for each step of
	// the way between. The two hold together about as hard as each other (their surface tensions are much the
	// same): what makes honey hang in long strands is that it is hard to shear, not that it holds together harder. Two
	// particles that touch hold each other with about half a particle's weight: three under a layer carry one more
	// particle and no second, so a layer of it keeps to the layer under it round a curve and under a gentle
	// overhang, and what gathers at a low place parts when it is a few particles heavy. That is honey, which is
	// given what it takes to keep a coat of it together at this size of particle. Water is given what its surface
	// has: a sixth of a particle's weight, for a particle of it is more than the largest drop that hangs; held
	// harder, a jet of it gathered into knots along its length sooner than a real one does, and it ran over skin
	// in lumps.
	const float T = FMath::Clamp(Thick, 0.f, 1.f);
	FSomaLiquidBehaviour Is;
	// (Thick honey is cool honey, 200 cm2 a second: at 50, which is honey on a warm day, a coat of it ran from
	// one end of a leg to the other in a dozen seconds, and read as quick. Up to oil the scale is as it was.)
	Is.Viscosity = 0.01f * FMath::Pow(5000.f, T) * FMath::Pow(4.f, FMath::Square(FMath::Max(T - 0.65f, 0.f) / 0.35f));
	Is.Coheres = FMath::Lerp(0.16f, 0.55f, T);
	Is.Clings = FMath::Lerp(0.3f, 0.5f, T);
	Is.Drags = FMath::Lerp(6.f, 0.f, T);
	Is.Pins = FMath::Lerp(60.f, 0.f, T);
	Is.Wets = FMath::Lerp(0.85f, 1.f, T);
	Is.Stays = T;
	Is.Density = 1.f + 0.4f * T;
	// (Slippery: water a little, oil most of all: a bare sole on it holds a twentieth of what it holds on dry stone, as on wet ice. What is thicker
	// than oil gives a foot more of a grip than it takes, the more the thicker.)
	Is.Slips = T <= 0.65f ? FMath::Lerp(0.2f, 0.95f, T / 0.65f) : FMath::Lerp(0.95f, 0.25f, (T - 0.65f) / 0.35f);
	// (Sticky: nothing thinner than oil is; honey a little.)
	Is.Sticks = T > 0.65f ? 0.0125f * FMath::Square((T - 0.65f) / 0.35f) : 0.f;
	// (Water and milk dilute the film of glue or honey that they run over, and take it along. Oil and anything thicker runs over such a film and leaves it there.)
	Is.bRinses = T <= 0.3f;
	// (In the cold: water is ice, and slippery. Oil is hard to move and no more than that. What is thicker than oil sets as toffee does, and is
	// no more slippery than that.)
	Is.Hardens = T <= 0.3f ? 1.f : T <= 0.65f ? FMath::Lerp(1.f, 0.6f, (T - 0.3f) / 0.35f) : FMath::Lerp(0.6f, 1.f, FMath::Min((T - 0.65f) / 0.2f, 1.f));
	Is.SlipsCold = T <= 0.65f ? FMath::Lerp(0.7f, 0.2f, T / 0.65f) : FMath::Lerp(0.2f, 0.1f, (T - 0.65f) / 0.35f);
	return Is;
}

float USomaLiquids::ViscosityWhenCold(const FSomaLiquidBehaviour& Behaviour, float Cold)
{
	// (a thousand cm2 a second is what the loose liquid takes for as good as solid: FSomaFluidSolver::Coldest)
	constexpr float Coldest = 1000.f;
	const float Own = FMath::Max(Behaviour.Viscosity, 1.e-6f);
	return Own * FMath::Pow(FMath::Max(Coldest / Own, 1.f), FMath::Clamp(Cold, 0.f, 1.f) * FMath::Clamp(Behaviour.Hardens, 0.f, 1.f));
}

float USomaLiquids::SlipsWhenCold(const FSomaLiquidBehaviour& Behaviour, float Cold)
{
	return FMath::Clamp(FMath::Lerp(Behaviour.Slips, Behaviour.SlipsCold, FMath::Clamp(Cold, 0.f, 1.f)), 0.f, 1.f);
}

/** Every number and colour of a struct part way from one to another, structs within it too; what is neither stays as it is in Out. */
static void SomaLiquidBetween(const UStruct* Of, const void* One, const void* Other, void* Out, float Part)
{
	for (TFieldIterator<FProperty> It(Of); It; ++It)
	{
		if (const FFloatProperty* Number = CastField<FFloatProperty>(*It))
		{
			const float A = Number->GetPropertyValue_InContainer(One), B = Number->GetPropertyValue_InContainer(Other);
			// (how hard it is to shear is a matter of how many times: half way from water to honey is not half as thick as honey)
			const bool bByRatio = Number->GetFName() == GET_MEMBER_NAME_CHECKED(FSomaLiquidBehaviour, Viscosity) && A > 0.f && B > 0.f;
			Number->SetPropertyValue_InContainer(Out, bByRatio ? A * FMath::Pow(B / A, Part) : FMath::Lerp(A, B, Part));
		}
		else if (const FStructProperty* Struct = CastField<FStructProperty>(*It))
		{
			if (Struct->Struct == TBaseStructure<FLinearColor>::Get())
			{
				*Struct->ContainerPtrToValuePtr<FLinearColor>(Out) = FMath::Lerp(*Struct->ContainerPtrToValuePtr<FLinearColor>(One), *Struct->ContainerPtrToValuePtr<FLinearColor>(Other), Part);
			}
			else
			{
				SomaLiquidBetween(Struct->Struct, Struct->ContainerPtrToValuePtr<void>(One), Struct->ContainerPtrToValuePtr<void>(Other), Struct->ContainerPtrToValuePtr<void>(Out), Part);
			}
		}
	}
}

/**
 * What lies between the look of a metal and that of a liquid that is none, so far along (above 0 and below 1), where Is has every number of it part way already. Each of the two is drawn in a material of its own (USomaLiquidMaterials::MaterialFor),
 * and neither draws well what is half the one and half the other: a metal as dull as the other is pale, or a clear liquid with a skin of chalk. So it goes by way of black glass. The metal throws back less and less, until that is no more than glass
 * does; the other is black glass too for as long as nobody sees into it. Half way the two look the same, and from there it clears up.
 */
static void SomaLiquidLeavesMetal(const FSomaLiquidLook& Metal, const FSomaLiquidLook& Other, float Part, FSomaLiquidLook& Is)
{
	const bool bMetal = Part < 0.5f;
	const FSomaLiquidLook& Its = bMetal ? Metal : Other;
	// (how much is there of what the one whose turn it is has of its own: nothing half way)
	const float Own = FMath::Abs(2.f * Part - 1.f);
	// (a metal throws back what its colour says, and glass a twenty-fifth of what falls on it straight on. What is no metal does that whatever its colour)
	const FLinearColor Glass = bMetal ? FLinearColor(0.04f, 0.04f, 0.04f) : FLinearColor::Black;
	Is.Metal = Its.Metal;
	Is.Gleam = Own * Its.Gleam;
	Is.Iridescence = Own * Its.Iridescence;
	for (float FSomaLiquidLook::* Each : { &FSomaLiquidLook::Shows, &FSomaLiquidLook::ShowsInAir, &FSomaLiquidLook::ShowsThin, &FSomaLiquidLook::PoolCovers, &FSomaLiquidLook::PoolCoversShallow })
	{
		Is.*Each = FMath::Lerp(1.f, Its.*Each, Own);
	}
	const auto Colours = [&Is, &Its, &Glass](float By, std::initializer_list<FLinearColor FSomaLiquidLook::*> Which)
	{
		for (FLinearColor FSomaLiquidLook::* Each : Which)
		{
			Is.*Each = FMath::Lerp(Glass, Its.*Each, By);
		}
	};
	// (What is seen of its own colour comes evenly: the colour times how much of it shows. If the colour itself did, it would be pale long before it is clear.)
	const auto Seen = [Own](float Shows, float Now) { return Own * FMath::Min(Shows / FMath::Max(Now, UE_KINDA_SMALL_NUMBER), 1.f); };
	Colours(Seen(Its.Shows, Is.Shows), { &FSomaLiquidLook::Colour, &FSomaLiquidLook::RimColour });
	Colours(Seen(Its.PoolCovers, Is.PoolCovers), { &FSomaLiquidLook::PoolColour, &FSomaLiquidLook::PoolRimColour });
	Colours(Seen(Its.PoolCovers + Its.PoolCoversBroken, Is.PoolCovers + Is.PoolCoversBroken), { &FSomaLiquidLook::PoolBrokenColour });
	Colours(Own, { &FSomaLiquidLook::BeadColour });
}

FSomaLiquid USomaLiquids::Between(const FSomaLiquid& One, const FSomaLiquid& Other, float Part)
{
	const float By = FMath::Clamp(Part, 0.f, 1.f);
	FSomaLiquid Is = By < 0.5f ? One : Other;
	SomaLiquidBetween(FSomaLiquid::StaticStruct(), &One, &Other, &Is, By);
	// (Whose strands there are in it says what becomes of them: honey, which has none, doesn't make cheese forget the sooner. And they go by one
	// over how long, or how far, each of the two has them do it, for at nothing they do it for ever.)
	const float Mine = One.Behaviour.Springs * (1.f - By), Theirs = Other.Behaviour.Springs * By;
	if (Mine + Theirs > 0.f)
	{
		for (float FSomaLiquidBehaviour::* Number : { &FSomaLiquidBehaviour::Remembers, &FSomaLiquidBehaviour::Stretches, &FSomaLiquidBehaviour::Tears, &FSomaLiquidBehaviour::Knits })
		{
			const float A = One.Behaviour.*Number, B = Other.Behaviour.*Number;
			const float Over = FMath::Lerp(A > 0.f ? 1.f / A : 0.f, B > 0.f ? 1.f / B : 0.f, Theirs / (Mine + Theirs));
			Is.Behaviour.*Number = Over > 0.f ? 1.f / Over : 0.f;
		}
	}
	if (const bool bMetal = One.Look.Metal > 0.5f, bOther = Other.Look.Metal > 0.5f; bMetal != bOther && By > 0.f && By < 1.f)
	{
		SomaLiquidLeavesMetal((bMetal ? One : Other).Look, (bMetal ? Other : One).Look, bMetal ? By : 1.f - By, Is.Look);
	}
	Is.Name = NAME_None;
	Is.bLeavesFilm = One.bLeavesFilm || Other.bLeavesFilm;
	Is.FilmDriesIn = One.FilmDriesIn > 0.f && Other.FilmDriesIn > 0.f ? FMath::Lerp(One.FilmDriesIn, Other.FilmDriesIn, By) : 0.f;
	Is.bOnFilm = One.bOnFilm || Other.bOnFilm;
	return Is;
}

double FSomaFilmSheen::Fineness() const
{
	// (the material's own patches are some 150 cm long: M_SomaLiquidPool)
	return Covers > 0.f ? 150.0 / FMath::Max(double(Patches), 10.0) : 1.0;
}

FSomaLiquidLook USomaLiquids::LookOfFilm(const FSomaLiquidLook& Look, float Lies, float LooksThick, const FSomaFilmSheen& Sheen)
{
	FSomaLiquidLook Is = Look;
	if (LooksThick > 0.f)
	{
		// (seen into as much further, and its own colour hides as much of what is under it as so thick a layer of it does)
		const float Thin = FMath::Clamp(LooksThick / FMath::Max(Lies, 0.1f), 0.02f, 1.f);
		Is.PoolSeenIntoShallow /= Thin;
		Is.PoolCoversShallow = 1.f - FMath::Pow(1.f - FMath::Clamp(Is.PoolCoversShallow, 0.f, 0.999f), Thin);
	}
	if (Sheen.Covers > 0.f)
	{
		// (The colours of a film come of its thinness, and lie on it: they don't get fainter with its depth, as its own colour does. All that the layer on top shows is then this sheen, in patches (PoolPatchy). The material mixes two shades and the
		// colours of the rainbow by SheenOwn, and takes PoolSheenLevel times that: with these two numbers it is the shades, and so much of the rainbow on top.)
		const float Bright = 1.f + FMath::Clamp(Sheen.Rainbow, 0.f, 1.f);
		Is.PoolColour = Sheen.Shade;
		Is.PoolRimColour = Sheen.OtherShade;
		Is.PoolRimByRides = Is.PoolRimBySlant = 0.f;
		Is.Iridescence = Is.PoolSheenStraight = Is.PoolSheenSlant = Is.PoolPatchy = 1.f;
		Is.SheenOwn = 1.f / Bright;
		Is.PoolSheenLevel = Bright;
		Is.PoolCovers = Is.PoolCoversShallow = FMath::Clamp(Sheen.Covers, 0.f, 1.f);
		// (the more slantwise it is seen the more it shines, as a film does. Where nothing stirs it the material has a patch glow with an eighth of that)
		Is.PoolGlowStraight = 0.25f;
		Is.PoolGlow = FMath::Clamp(Sheen.Glows, 0.f, 1.f) * Bright / 0.12f;
	}
	return Is;
}

FSomaLiquidLook USomaLiquids::MixLooks(const FSomaLiquidLook& One, const FSomaLiquidLook& Other, float Part)
{
	const float By = FMath::Clamp(Part, 0.f, 1.f);
	FSomaLiquidLook Is = By < 0.5f ? One : Other;
	SomaLiquidBetween(FSomaLiquidLook::StaticStruct(), &One, &Other, &Is, By);
	return Is;
}

float USomaLiquids::ThicknessOf(const FSomaLiquidBehaviour& Behaviour)
{
	// (how hard it is to shear rises all the way along the scale: halved a few times)
	float Low = 0.f, High = 1.f;
	for (int32 Step = 0; Step < 24; ++Step)
	{
		const float Mid = 0.5f * (Low + High);
		(BehaviourOfThickness(Mid).Viscosity < Behaviour.Viscosity ? Low : High) = Mid;
	}
	return 0.5f * (Low + High);
}

/**
 * What is as clear as water. What is seen of a drop of it is what shines through it and what it mirrors. The engine lights whatever colour its water has of its own by every lamp near by and by the whole
 * sky, with no shadow of anything, and so a twentieth of white made a flake of plaster of each larger lump before dark stone, and white paper of a puddle. So what has a body shows next to none, and
 * scatters next to nothing. Small drops and threads keep theirs (ShowsThin): without it they are all but gone in a dark hall.
 */
static FSomaLiquidLook SomaLiquidsClearLook()
{
	FSomaLiquidLook L;
	L.Scatters = FLinearColor(0.002f, 0.003f, 0.0035f);
	L.Shows = L.ShowsInAir = 0.015f;
	L.ShowsThin = 0.15f;
	return L;
}

/** Honey's look: the deep amber of 2026-12-20. */
static FSomaLiquidLook SomaLiquidsHoneyLook()
{
	FSomaLiquidLook L;
	L.Iridescence = 0.f;
	L.Colour = FLinearColor(0.70f, 0.36f, 0.04f);
	L.RimColour = FLinearColor(0.95f, 0.66f, 0.16f);
	L.RimBy = 0.5f;
	// (a cm of it lets through most of the red, a third of the green and none of the blue, so that a couple of
	// millimetres of it are golden already and do not show as a pale place in a thicker coat; and what it
	// scatters is golden)
	L.Takes = FLinearColor(0.22f, 1.17f, 4.8f);
	L.Scatters = FLinearColor(0.25f, 0.14f, 0.02f);
	// (in the air it shows more of its own: a thread of it is so thin that next to nothing of what is behind it
	// is taken, and it would be the colour of the floor)
	L.Shows = 0.1f;
	L.ShowsInAir = 0.4f;
	L.ShowsThin = 0.55f;
	L.Roughness = 0.03f;
	L.Shine = 0.6f;
	L.ShineInAir = 0.2f;
	L.SheenInAir = 1.f;
	L.DeepensInAir = 1.f;
	// (a coat of honey hides next to nothing of the skin: it tints it, as three millimetres of honey do. That is the
	// honey's own look where it is thin: painted in amber instead, white skin was beige with it, and the honey on it
	// lay in patches with hard edges.)
	L.CoatColour = L.Colour;
	L.CoatShows = L.CoatShowsLeft = 0.12f;
	L.CoatTints = 0.3f;
	L.CoatRoughness = 0.04f;
	L.CoatRoughnessOnCloth = 0.1f;
	L.CoatShine = 1.f;
	// (paler and yellower where it is heaped up or drawn thin)
	L.PoolColour = FLinearColor(0.62f, 0.30f, 0.03f);
	L.PoolRimColour = FLinearColor(0.95f, 0.66f, 0.16f);
	L.PoolRimByRides = 0.6f;
	L.PoolRimBySlant = 0.25f;
	L.PoolBrokenBy = 0.f;
	L.PoolRoughness = 0.025f;
	L.PoolShine = 0.6f;
	L.PoolCovers = 0.22f;
	L.PoolCoversShallow = 0.45f;
	L.PoolCoversBroken = 0.3f;
	L.PoolCoversBrokenShallow = 0.3f;
	L.PoolSeenInto = 32.f;
	L.PoolSeenIntoShallow = 10.f;
	L.PoolTakes = FLinearColor(0.28f, 0.95f, 3.2f);
	L.PoolScatters = FLinearColor(0.22f, 0.11f, 0.01f);
	L.BeadColour = FLinearColor(0.78f, 0.42f, 0.05f);
	L.Frosts = 0.35f;
	return L;
}

FSomaLiquid USomaLiquids::PresetAsItComes(ESomaLiquidPreset Which)
{
	FSomaLiquid Is;
	FSomaLiquidLook& L = Is.Look;
	switch (Which)
	{
	case ESomaLiquidPreset::Water:
		Is.Name = TEXT("Water");
		Is.Behaviour = BehaviourOfThickness(0.f);
		L = SomaLiquidsClearLook();
		// (lit as flatly as its drops are: with 0.3 of the colour of broken water a pale blue board lay on a dark pool wherever that had been stirred, and the drops before it were black
		// holes. Iridescent water keeps it, for its colours are seen by it)
		L.PoolCoversBroken = 0.05f;
		break;
	case ESomaLiquidPreset::Pearl:
		Is.Name = TEXT("Pearl");
		Is.Behaviour = BehaviourOfThickness(0.f);
		L.Iridescence = 1.f;
		// (white, with more of the sheen the more slantwise it is seen. It scatters nearly all it stops, evenly: milk.)
		L.Colour = L.RimColour = FLinearColor(0.90f, 0.91f, 0.94f);
		L.Takes = FLinearColor(0.03f, 0.022f, 0.017f);
		L.Scatters = FLinearColor(1.2f, 1.22f, 1.25f);
		L.Shows = 0.5f;
		L.ShowsInAir = 0.5f;
		L.ShowsThin = 0.55f;
		L.Roughness = 0.07f;
		L.Shine = 0.45f;
		L.ShineInAir = 0.2f;
		L.SheenStraight = 0.15f;
		L.SheenSlant = 0.55f;
		L.SheenPower = 1.4f;
		// (a jet or a thread of it is all rim to look at, and with a rim's share of the sheen it is a grey strand)
		L.SheenInAir = 0.25f;
		L.DeepensInAir = 0.f;
		// (a thin milky coat with the liquid's colours)
		L.CoatColour = FLinearColor(0.16f, 0.16f, 0.168f);
		L.CoatShows = L.CoatShowsLeft = 0.55f;
		L.CoatRoughness = 0.1f;
		L.CoatShine = 0.75f;
		L.CoatSheen = 0.85f;
		L.CoatGlow = 0.06f;
		// (where it is broken, whiter)
		L.PoolColour = L.PoolRimColour = FLinearColor(0.90f, 0.91f, 0.94f);
		L.PoolBrokenColour = FLinearColor(0.97f, 0.97f, 0.97f);
		L.PoolBrokenBy = 0.5f;
		L.PoolSheenStraight = 0.20f;
		L.PoolSheenSlant = 0.62f;
		L.PoolSheenPower = 1.4f;
		L.PoolGlowColour = FLinearColor(0.55f, 0.57f, 0.62f);
		L.PoolGlowStraight = 0.35f;
		L.PoolGlow = 0.02f;
		L.PoolRoughness = 0.07f;
		L.PoolShine = 0.45f;
		L.PoolCovers = 0.66f;
		L.PoolCoversShallow = 0.80f;
		L.PoolCoversBroken = L.PoolCoversBrokenShallow = 0.25f;
		L.PoolSeenInto = 13.f;
		L.PoolSeenIntoShallow = 6.f;
		L.PoolTakes = FLinearColor(0.06f, 0.045f, 0.035f);
		L.PoolScatters = FLinearColor(0.94f, 0.95f, 0.97f);
		L.PoolShimmer = 1.f;
		L.BeadColour = FLinearColor(0.93f, 0.93f, 0.96f);
		L.BeadRoughness = 0.05f;
		L.BeadSheen = 0.6f;
		// (white as it is, it hardly needs any, and keeps its colours)
		L.Frosts = 0.6f;
		break;
	case ESomaLiquidPreset::Oil:
		Is.Name = TEXT("Oil");
		Is.Behaviour = BehaviourOfThickness(0.65f);
		// (dark and glossy first: its sheen of colours is faint)
		L.Iridescence = 0.4f;
		// (a millimetre of it is brown, three are black; and it scatters next to nothing)
		L.Colour = L.RimColour = FLinearColor(0.010f, 0.008f, 0.007f);
		L.Takes = FLinearColor(9.f, 12.f, 16.f);
		L.Scatters = FLinearColor(0.02f, 0.012f, 0.006f);
		L.Shows = L.ShowsInAir = 0.45f;
		L.ShowsThin = 0.55f;
		L.Roughness = 0.03f;
		L.Shine = 0.5f;
		L.ShineInAir = 0.2f;
		// (its film of colours shows only where it is seen slantwise)
		L.SheenStraight = 0.f;
		L.SheenSlant = 0.5f;
		L.SheenPower = 2.f;
		L.SheenInAir = 1.f;
		L.DeepensInAir = 1.f;
		// (what it has been on is black with it and as glossy as the oil: a film of oil far thinner than the
		// liquid's particles stays wherever it has been)
		L.CoatColour = FLinearColor(0.012f, 0.009f, 0.008f);
		L.CoatShows = L.CoatShowsLeft = 0.975f;
		L.CoatRoughness = 0.04f;
		L.CoatRoughnessOnCloth = 0.25f;
		L.CoatShine = 0.45f;
		L.CoatSheen = 0.3226f;
		L.CoatGlow = 0.06f;
		// (a faint sheen lies on a pool of it in drifting patches, and a little more of it shows where the surface
		// is disturbed. Nothing is seen through more than a finger's breadth of it.)
		L.PoolColour = L.PoolRimColour = FLinearColor(0.09f, 0.117f, 0.135f);
		L.PoolBrokenBy = 0.f;
		L.PoolSheenStraight = 0.15f;
		L.PoolSheenSlant = 0.5f;
		L.PoolSheenPower = 1.f;
		L.PoolSheenLevel = 0.9f;
		L.PoolPatchy = 1.f;
		L.PoolGlowStraight = 1.f;
		L.PoolGlow = 0.03f;
		L.PoolRoughness = 0.03f;
		L.PoolShine = 0.5f;
		L.PoolCovers = L.PoolCoversShallow = 0.22f;
		L.PoolCoversBroken = 0.15f;
		L.PoolCoversBrokenShallow = 0.12f;
		L.PoolSeenInto = 2.f;
		L.PoolSeenIntoShallow = 1.2f;
		L.PoolTakes = FLinearColor(0.8f, 1.05f, 1.4f);
		L.PoolScatters = FLinearColor(0.0024f, 0.0066f, 0.0078f);
		L.BeadColour = FLinearColor(0.012f, 0.010f, 0.008f);
		L.BeadSheen = 0.45f;
		// (in the cold it is dull and stays dark: a breath of frost)
		L.Frosts = 0.22f;
		break;
	case ESomaLiquidPreset::Syrup:
		// (a quarter as thick as honey: what honey is on a warm day. Paler and more golden.)
		Is.Name = TEXT("Syrup");
		Is.Behaviour = BehaviourOfThickness(0.91f);
		L = Tinted(SomaLiquidsHoneyLook(), FLinearColor(0.88f, 0.50f, 0.06f));
		break;
	case ESomaLiquidPreset::Honey:
		Is.Name = TEXT("Honey");
		Is.Behaviour = BehaviourOfThickness(1.f);
		L = SomaLiquidsHoneyLook();
		break;
	case ESomaLiquidPreset::Glue:
		// (about as thick as syrup; it holds to what it lies on harder than honey does, and hangs in strings)
		Is.Name = TEXT("Glue");
		Is.Behaviour = BehaviourOfThickness(0.93f);
		Is.Behaviour.Clings = 0.6f;
		Is.Behaviour.Slips = 0.f;
		Is.Behaviour.Sticks = 1.f;
		// (in the cold it sets, and one walks on that as on any floor)
		Is.Behaviour.SlipsCold = 0.f;
		// (yellow, and cloudy: nothing is seen through a finger's breadth of it. Yellow as wood glue is, so that it
		// shows on pale skin, where a white glue would not.)
		L.Colour = FLinearColor(0.90f, 0.72f, 0.24f);
		L.RimColour = FLinearColor(0.97f, 0.90f, 0.58f);
		L.RimBy = 0.5f;
		L.Takes = FLinearColor(0.06f, 0.22f, 1.3f);
		L.Scatters = FLinearColor(1.2f, 1.0f, 0.45f);
		L.Shows = 0.8f;
		L.ShowsInAir = 0.8f;
		L.ShowsThin = 0.75f;
		L.Roughness = 0.08f;
		L.Shine = 0.5f;
		L.ShineInAir = 0.25f;
		L.DeepensInAir = 0.f;
		L.CoatColour = FLinearColor(0.74f, 0.58f, 0.18f);
		// (a litre of it goes a long way: it is pressed out flat where it lies, and little of the skin is seen through it)
		L.CoatSpreads = 10.f;
		L.CoatSplat = 0.4f;
		L.CoatShows = 0.8f;
		L.CoatShowsLeft = 0.7f;
		L.CoatRoughness = 0.1f;
		L.CoatRoughnessOnCloth = 0.15f;
		L.CoatShine = 0.7f;
		// (somebody drawn out of a liquid of 10 Pa s has some 2 cm of it on them. That runs off within a few seconds; this one thickens where it lies, and runs a third as fast.)
		L.CoatThick = 1.3f;
		L.CoatRuns = 1.8f;
		L.CoatRests = 0.36f;
		L.PoolColour = FLinearColor(0.88f, 0.70f, 0.24f);
		L.PoolRimColour = FLinearColor(0.97f, 0.90f, 0.58f);
		L.PoolRimByRides = 0.6f;
		L.PoolRimBySlant = 0.25f;
		L.PoolBrokenBy = 0.f;
		L.PoolRoughness = 0.08f;
		L.PoolShine = 0.5f;
		L.PoolCovers = 0.8f;
		L.PoolCoversShallow = 0.85f;
		L.PoolCoversBroken = L.PoolCoversBrokenShallow = 0.15f;
		L.PoolSeenInto = 6.f;
		L.PoolSeenIntoShallow = 4.f;
		L.PoolTakes = FLinearColor(0.06f, 0.22f, 1.3f);
		L.PoolScatters = FLinearColor(0.94f, 0.78f, 0.35f);
		L.BeadColour = FLinearColor(0.90f, 0.72f, 0.24f);
		L.BeadRoughness = 0.08f;
		L.Frosts = 0.6f;
		break;
	case ESomaLiquidPreset::Iridescent:
		// (water, and its look, with the sheen turned up: a film of colours on something clear shows by what it throws back, and
		// that is next to nothing seen straight on)
		Is.Name = TEXT("Iridescent");
		Is.Behaviour = BehaviourOfThickness(0.f);
		L = SomaLiquidsClearLook();
		L.Iridescence = 1.f;
		L.SheenStraight = 0.05f;
		L.SheenSlant = 1.2f;
		L.SheenPower = 2.5f;
		L.Frosts = 0.7f;
		break;
	case ESomaLiquidPreset::Slime:
		// (honey, a seventh as thick and a little lighter. A foot slips on it no more than on honey, and it is a third as sticky as
		// glue is)
		Is.Name = TEXT("Slime");
		Is.Behaviour = BehaviourOfThickness(1.f);
		Is.Behaviour.Viscosity = 30.f;
		Is.Behaviour.Density = 1.2f;
		Is.Behaviour.Slips = 0.1f;
		Is.Behaviour.Sticks = 0.35f;
		// (in the cold it sets to a jelly that bears, wet on top)
		Is.Behaviour.SlipsCold = 0.3f;
		L.Frosts = 0.45f;
		// (clear, of a deep blue as a gemstone has it, with a sheen as a pearl has it: what is behind it is seen through it, without its red. The sheen goes by
		// how it is looked at, so that it slides over whatever moves. A colour that torches and candles don't have themselves: in the light it stands apart from
		// them, and in a dark corner little of it is left but a glint. Most of the sheen keeps to its own blues (SheenOwn): with all the colours of a
		// film of oil it was blue in dim light only, and green, pink and yellow with a lamp right beside it. And its rim has hardly any red: a paler one, with
		// half as much red as blue, was as chalk in that light. All of these numbers together are the one colour. For it in another: USomaLiquids::Tinted.
		// They are those of liquid that lies, up to a few cm deep; an animal that wears it on a mesh deepens them itself)
		L.Iridescence = 0.3f;
		L.SheenOwn = 0.8f;
		L.Colour = FLinearColor(0.004f, 0.13f, 0.85f);
		L.RimColour = FLinearColor(0.1f, 0.5f, 0.95f);
		L.RimBy = 0.6f;
		L.Takes = FLinearColor(0.45f, 0.15f, 0.0125f);
		L.Scatters = FLinearColor(0.0125f, 0.075f, 0.225f);
		L.Shows = L.ShowsInAir = L.ShowsThin = 0.2f;
		L.Roughness = 0.25f;
		L.Shine = L.ShineInAir = 1.f;
		L.SheenStraight = 0.18f;
		L.SheenSlant = 1.2f;
		L.SheenPower = 1.1f;
		// (on skin a film of it: the skin is seen through that as through a few millimetres of it. Of the sheen as much as iridescent water leaves)
		L.CoatColour = FLinearColor(0.004f, 0.08f, 0.50f);
		L.CoatShows = 0.3f;
		L.CoatShowsLeft = 0.22f;
		L.CoatTints = 0.3f;
		L.CoatSheen = 0.75f;
		L.CoatGlow = 0.1f;
		// (a pool of it: a gel, and what lies in it is seen. It takes green as well as red out of what is seen through it: torchlight has hardly any blue, and with the green left in it that would be teal)
		L.PoolColour = FLinearColor(0.004f, 0.11f, 0.8f);
		L.PoolRimColour = FLinearColor(0.18f, 0.45f, 0.90f);
		L.PoolRimByRides = 0.6f;
		L.PoolRimBySlant = 0.25f;
		L.PoolBrokenColour = FLinearColor(0.18f, 0.45f, 0.90f);
		L.PoolSheenStraight = 0.12f;
		L.PoolSheenSlant = 1.f;
		L.PoolCoversShallow = 0.4f;
		L.PoolTakes = FLinearColor(0.95f, 0.6f, 0.05f);
		L.PoolScatters = FLinearColor(0.001f, 0.012f, 0.045f);
		L.BeadColour = FLinearColor(0.015f, 0.17f, 0.85f);
		L.BeadSheen = 0.8f;
		L.BeadGlow = 0.06f;
		break;
	case ESomaLiquidPreset::Cheese:
		// (as thick as warm honey. What none of the others has are the strands in it: they are drawn out with it, pull back and
		// have let go half a second later, so that it hangs in strands and sheets where honey this thin has long parted)
		Is.Name = TEXT("Cheese");
		Is.Behaviour = BehaviourOfThickness(1.f);
		Is.Behaviour.Viscosity = 100.f;
		Is.Behaviour.Coheres = 0.45f;
		Is.Behaviour.Density = 1.1f;
		Is.Behaviour.Springs = 400.f;
		Is.Behaviour.Remembers = 0.5f;
		Is.Behaviour.Stretches = 9.f;
		Is.Behaviour.Sticks = 0.2f;
		// (it has only just melted: a little cold, and it has set)
		Is.Behaviour.Freezes = 1.5f;
		Is.Behaviour.SlipsCold = 0.05f;
		// (a deeper yellow than the glue's, and nothing is seen through half a finger's breadth of it. It shines softly, as fat does)
		L.Colour = FLinearColor(0.93f, 0.56f, 0.11f);
		L.RimColour = FLinearColor(0.97f, 0.74f, 0.30f);
		L.RimBy = 0.5f;
		L.Takes = FLinearColor(0.05f, 0.30f, 1.7f);
		L.Scatters = FLinearColor(1.9f, 1.5f, 0.55f);
		L.Shows = 0.9f;
		L.ShowsInAir = 0.9f;
		L.ShowsThin = 0.85f;
		L.Roughness = 0.14f;
		L.Shine = 0.4f;
		L.ShineInAir = 0.2f;
		L.DeepensInAir = 0.f;
		L.CoatColour = FLinearColor(0.78f, 0.45f, 0.09f);
		L.CoatShows = 0.85f;
		L.CoatShowsLeft = 0.6f;
		L.CoatRoughness = 0.16f;
		L.CoatRoughnessOnCloth = 0.22f;
		L.CoatShine = 0.5f;
		L.PoolColour = FLinearColor(0.91f, 0.54f, 0.11f);
		L.PoolRimColour = FLinearColor(0.97f, 0.74f, 0.30f);
		L.PoolRimByRides = 0.6f;
		L.PoolRimBySlant = 0.25f;
		L.PoolBrokenBy = 0.f;
		L.PoolRoughness = 0.14f;
		L.PoolShine = 0.4f;
		L.PoolCovers = 0.9f;
		L.PoolCoversShallow = 0.9f;
		L.PoolCoversBroken = L.PoolCoversBrokenShallow = 0.1f;
		L.PoolSeenInto = 3.f;
		L.PoolSeenIntoShallow = 2.f;
		L.PoolTakes = FLinearColor(0.05f, 0.30f, 1.7f);
		L.PoolScatters = FLinearColor(0.95f, 0.75f, 0.28f);
		L.BeadColour = FLinearColor(0.93f, 0.56f, 0.11f);
		L.BeadRoughness = 0.14f;
		L.Frosts = 0.25f;
		break;
	case ESomaLiquidPreset::Alabaster:
		// (melted stone, and as heavy as stone is: what a jet of it pushes with goes by that. A little thinner than the cheese, so that it falls
		// fast. The strands in it keep a jet of it whole, and what hangs down of it, and remember for twice as long as the cheese's do. It isn't
		// sticky, for so much of it stays on what it strikes)
		Is.Name = TEXT("Alabaster");
		Is.Behaviour = BehaviourOfThickness(1.f);
		Is.Behaviour.Viscosity = 60.f;
		Is.Behaviour.Coheres = 0.3f;
		Is.Behaviour.Density = 2.7f;
		Is.Behaviour.Springs = 400.f;
		Is.Behaviour.Remembers = 1.f;
		Is.Behaviour.Stretches = 12.f;
		Is.Behaviour.Sticks = 0.f;
		// (and is stone again as soon as it is cold)
		Is.Behaviour.Freezes = 2.f;
		Is.Behaviour.SlipsCold = 0.f;
		// (as white marble with grey veins, a few broad ones: a strand of it 6 cm thick shows them from across a room. Light goes a little way
		// in: a centimetre of it still lets some of what is behind it through, two fingers' breadth hide that. It takes the red first, so that it is cool
		// where it is thin, and it shines hardly at all: the glare of a lamp in front lay white over a whole puddle of it. The veins are dark and broad enough to be seen on a leg as
		// well, where it has been stirred, and with a lamp shining through it; what it leaves on skin is grey and dull, as stone dust is)
		L.Colour = FLinearColor(0.80f, 0.82f, 0.83f);
		L.RimColour = FLinearColor(0.50f, 0.59f, 0.66f);
		L.RimBy = 0.6f;
		L.Takes = FLinearColor(0.15f, 0.085f, 0.055f);
		L.Scatters = FLinearColor(0.85f, 0.95f, 1.05f);
		L.ScattersOn = 0.84f;
		L.Shows = 0.45f;
		L.ShowsInAir = 0.55f;
		L.ShowsThin = 0.45f;
		L.Roughness = 0.2f;
		L.Shine = 0.05f;
		L.ShineInAir = 0.05f;
		L.DeepensInAir = 0.f;
		L.CoatColour = FLinearColor(0.17f, 0.185f, 0.20f);
		L.CoatShows = 0.7f;
		L.CoatShowsLeft = 0.7f;
		L.CoatRoughness = 0.62f;
		L.CoatRoughnessOnCloth = 0.62f;
		L.CoatShine = 0.12f;
		L.CoatSheen = 0.2f;
		L.PoolColour = FLinearColor(0.78f, 0.80f, 0.82f);
		L.PoolRimColour = FLinearColor(0.50f, 0.59f, 0.66f);
		L.PoolRimByRides = 0.f;
		L.PoolRimBySlant = 0.5f;
		L.PoolBrokenBy = 0.f;
		L.PoolRoughness = 0.2f;
		L.PoolShine = 0.05f;
		L.PoolCovers = 0.7f;
		L.PoolCoversShallow = 0.75f;
		L.PoolCoversBroken = L.PoolCoversBrokenShallow = 0.1f;
		L.PoolSeenInto = 5.f;
		L.PoolSeenIntoShallow = 3.f;
		L.PoolTakes = FLinearColor(0.12f, 0.07f, 0.05f);
		L.PoolScatters = FLinearColor(0.86f, 0.94f, 1.f);
		L.BeadColour = FLinearColor(0.78f, 0.80f, 0.82f);
		L.BeadRoughness = 0.3f;
		L.Veins = 1.f;
		L.VeinColour = FLinearColor(0.05f, 0.058f, 0.068f);
		L.VeinsWide = 2.f;
		L.Frosts = 0.2f;
		break;
	case ESomaLiquidPreset::Quicksilver:
		// (It is as thin as water, draws itself together three times as hard, and weighs thirteen and a half times as much. It wets nothing, so there is no edge that holds
		// it back on skin (Drags, Pins): two seconds after it has come down on a body half as much of it is left there as with water's numbers for that. How hard it is to shear is really 0.0011,
		// which drops as large as these can't tell from 0.015.)
		Is.Name = TEXT("Quicksilver");
		Is.Behaviour = BehaviourOfThickness(0.f);
		Is.Behaviour.Viscosity = 0.015f;
		Is.Behaviour.bRinses = false;
		Is.Behaviour.Coheres = 0.5f;
		Is.Behaviour.Clings = Is.Behaviour.Wets = Is.Behaviour.Drags = Is.Behaviour.Pins = 0.f;
		Is.Behaviour.Density = 13.5f;
		// (in the cold it is a metal as others are, and smooth)
		Is.Behaviour.SlipsCold = 0.5f;
		Is.bLeavesFilm = false;
		// (A metal: what it throws back is all that is seen of it, in its own colour.)
		L.Metal = 1.f;
		L.Colour = L.RimColour = L.BeadColour = L.PoolColour = L.PoolRimColour = L.PoolBrokenColour = FLinearColor(0.72f, 0.73f, 0.75f);
		L.Shows = L.ShowsInAir = L.ShowsThin = 1.f;
		L.Shine = L.ShineInAir = L.PoolShine = 1.f;
		L.Roughness = L.BeadRoughness = L.PoolRoughness = 0.04f;
		L.PoolCovers = L.PoolCoversShallow = 1.f;
		L.PoolCoversBroken = L.PoolCoversBrokenShallow = 0.f;
		L.Frosts = 0.4f;
		break;
	default:
		Is.Behaviour = BehaviourOfThickness(0.f);
		break;
	}
	return Is;
}

FSomaLiquid USomaLiquids::Preset(ESomaLiquidPreset Which)
{
	FSomaLiquid Is = PresetAsItComes(Which);
	FReadScopeLock Reads(SomaLiquidsLooksLock);
	if (const FSomaLiquidLook* const Given = SomaLiquidsLooks.Find(Which))
	{
		Is.Look = *Given;
	}
	return Is;
}

void USomaLiquids::SetPresetLook(ESomaLiquidPreset Which, const FSomaLiquidLook& Look)
{
	FWriteScopeLock Writes(SomaLiquidsLooksLock);
	SomaLiquidsLooks.Add(Which, Look);
}

void USomaLiquids::ForgetPresetLook(ESomaLiquidPreset Which)
{
	FWriteScopeLock Writes(SomaLiquidsLooksLock);
	SomaLiquidsLooks.Remove(Which);
}

bool USomaLiquids::HasPresetLook(ESomaLiquidPreset Which)
{
	FReadScopeLock Reads(SomaLiquidsLooksLock);
	return SomaLiquidsLooks.Contains(Which);
}

bool USomaLiquids::PresetByName(const FString& Name, FSomaLiquid& OutLiquid)
{
	for (const ESomaLiquidPreset Each : { ESomaLiquidPreset::Water, ESomaLiquidPreset::Pearl, ESomaLiquidPreset::Oil, ESomaLiquidPreset::Syrup, ESomaLiquidPreset::Honey, ESomaLiquidPreset::Glue, ESomaLiquidPreset::Iridescent, ESomaLiquidPreset::Slime, ESomaLiquidPreset::Cheese, ESomaLiquidPreset::Alabaster, ESomaLiquidPreset::Quicksilver })
	{
		FSomaLiquid Is = Preset(Each);
		if (Is.Name.ToString().Equals(Name, ESearchCase::IgnoreCase))
		{
			OutLiquid = MoveTemp(Is);
			return true;
		}
	}
	return false;
}

/** A colour, each part raised to a power. */
static FLinearColor SomaLiquidsShade(const FLinearColor& Colour, float Power, float Times = 1.f)
{
	return FLinearColor(Times * FMath::Pow(Colour.R, Power), Times * FMath::Pow(Colour.G, Power), Times * FMath::Pow(Colour.B, Power));
}

FSomaLiquidLook USomaLiquids::Tinted(const FSomaLiquidLook& Look, FLinearColor Through)
{
	// The colour is said as what a cm of the liquid lets through. The liquid takes the light in that colour's
	// proportions; what it scatters, and its own surface colours, are shades of it: paler seen slantwise and
	// where it is heaped up, deeper in a coat. A pool of it takes as much of the light in all as it did, and
	// everything scatters as much as it did, so a cloudy liquid stays cloudy and a clear one clear.
	const FLinearColor T(FMath::Clamp(Through.R, 0.001f, 0.999f), FMath::Clamp(Through.G, 0.001f, 0.999f), FMath::Clamp(Through.B, 0.001f, 0.999f));
	const FLinearColor A(-FMath::Loge(T.R), -FMath::Loge(T.G), -FMath::Loge(T.B));
	FSomaLiquidLook Is = Look;
	Is.Colour = SomaLiquidsShade(T, 0.6f);
	Is.RimColour = SomaLiquidsShade(T, 0.3f);
	Is.Takes = A;
	Is.Scatters = T * FMath::Max3(Look.Scatters.R, Look.Scatters.G, Look.Scatters.B);
	Is.CoatColour = SomaLiquidsShade(T, 0.9f, 0.6f);
	Is.PoolColour = SomaLiquidsShade(T, 0.7f);
	Is.PoolRimColour = SomaLiquidsShade(T, 0.3f);
	Is.PoolTakes = A * ((Look.PoolTakes.R + Look.PoolTakes.G + Look.PoolTakes.B) / FMath::Max(A.R + A.G + A.B, 1.e-3f));
	Is.PoolScatters = T * FMath::Max3(Look.PoolScatters.R, Look.PoolScatters.G, Look.PoolScatters.B);
	Is.BeadColour = SomaLiquidsShade(T, 0.7f);
	for (FLinearColor* Each : { &Is.Colour, &Is.RimColour, &Is.Takes, &Is.Scatters, &Is.CoatColour, &Is.PoolColour, &Is.PoolRimColour, &Is.PoolTakes, &Is.PoolScatters, &Is.BeadColour })
	{
		Each->A = 1.f;
	}
	return Is;
}

FSomaLiquidLook USomaLiquids::InMetal(const FSomaLiquidLook& Look, FLinearColor Colour, FLinearColor Rim, float Gloss)
{
	FSomaLiquidLook Is = Look;
	Is.Metal = 1.f;
	Is.Colour = Is.BeadColour = Is.PoolColour = Colour;
	Is.RimColour = Is.PoolRimColour = Is.PoolBrokenColour = Rim;
	Is.SheenOwn = 1.f;
	Is.Shows = Is.ShowsInAir = Is.ShowsThin = 1.f;
	Is.Shine = Is.ShineInAir = Is.PoolShine = 1.f;
	Is.Roughness = Is.BeadRoughness = Is.PoolRoughness = FMath::Lerp(0.3f, 0.02f, FMath::Clamp(Gloss, 0.f, 1.f));
	Is.PoolCovers = Is.PoolCoversShallow = 1.f;
	Is.PoolCoversBroken = Is.PoolCoversBrokenShallow = 0.f;
	// (a film of it hides the skin as well, and has no rainbow of its own. The engine finds less for it to mirror than for what is solid, for it is laid over the picture: a little duller it shows that less)
	Is.CoatColour = Colour;
	Is.CoatShows = 1.f;
	Is.CoatShowsLeft = 0.9f;
	Is.CoatTints = Is.CoatSheen = Is.CoatGlow = 0.f;
	Is.CoatShine = 1.f;
	Is.CoatRoughness = FMath::Max(Is.Roughness, 0.08f);
	for (FLinearColor* Each : { &Is.Colour, &Is.BeadColour, &Is.PoolColour, &Is.RimColour, &Is.PoolRimColour, &Is.PoolBrokenColour, &Is.CoatColour })
	{
		Each->A = 1.f;
	}
	return Is;
}

FSomaLiquidLook USomaLiquids::MakeLook(FLinearColor Through, float Milky, float Iridescence, float Gloss)
{
	// Between two liquids of the colour: a clear one, as honey is clear (the light goes through it and is taken
	// by the way; next to none of its own surface colour shows where it lies), and a cloudy one, as milk is
	// (it scatters what it stops, and is its own colour wherever it is).
	const float M = FMath::Clamp(Milky, 0.f, 1.f), G = FMath::Clamp(Gloss, 0.f, 1.f);
	FSomaLiquidLook Is = SomaLiquidsHoneyLook();
	const float Cloud = FMath::Lerp(0.25f, 1.25f, M), PoolCloud = FMath::Lerp(0.22f, 0.95f, M);
	Is.Scatters = FLinearColor(Cloud, Cloud, Cloud);
	Is.PoolScatters = FLinearColor(PoolCloud, PoolCloud, PoolCloud);
	Is = Tinted(Is, Through);
	Is.Iridescence = FMath::Max(Iridescence, 0.f);
	Is.SheenStraight = 0.15f;
	Is.SheenSlant = 0.55f;
	Is.SheenPower = 1.4f;
	Is.SheenInAir = FMath::Lerp(1.f, 0.25f, M);
	Is.DeepensInAir = 1.f - M;
	// (a cloudy liquid is its own colour wherever it is, thick or thin, and hides what it lies on)
	Is.Shows = FMath::Lerp(0.1f, 0.8f, M);
	Is.ShowsInAir = FMath::Lerp(0.4f, 0.8f, M);
	Is.ShowsThin = FMath::Lerp(0.55f, 0.8f, M);
	Is.Roughness = FMath::Lerp(0.14f, 0.02f, G);
	Is.Shine = FMath::Lerp(0.25f, 0.6f, G);
	Is.CoatShows = FMath::Lerp(0.12f, 0.85f, M);
	Is.CoatShowsLeft = FMath::Lerp(0.12f, 0.7f, M);
	Is.CoatTints = FMath::Lerp(0.3f, 0.f, M);
	Is.CoatRoughness = FMath::Lerp(0.2f, 0.04f, G);
	Is.CoatShine = FMath::Lerp(0.4f, 1.f, G);
	Is.CoatSheen = 0.85f;
	Is.PoolSheenStraight = 0.2f;
	Is.PoolSheenSlant = 0.62f;
	Is.PoolSheenPower = 1.4f;
	Is.PoolRoughness = FMath::Lerp(0.12f, 0.025f, G);
	Is.PoolShine = FMath::Lerp(0.25f, 0.6f, G);
	Is.PoolCovers = FMath::Lerp(0.22f, 0.7f, M);
	Is.PoolCoversShallow = FMath::Lerp(0.45f, 0.8f, M);
	Is.PoolSeenInto = FMath::Lerp(32.f, 12.f, M);
	Is.PoolSeenIntoShallow = FMath::Lerp(10.f, 6.f, M);
	Is.BeadRoughness = FMath::Lerp(0.12f, 0.03f, G);
	Is.BeadSheen = 0.6f;
	return Is;
}

/** A colour from text: r/g/b or r;g;b, each from 0 to 1. */
static bool SomaLiquidsColour(const FString& Text, FLinearColor& Out)
{
	TArray<FString> Bits;
	Text.ParseIntoArray(Bits, TEXT("/"));
	if (Bits.Num() < 3)
	{
		Text.ParseIntoArray(Bits, TEXT(";"));
	}
	if (Bits.Num() < 3)
	{
		return false;
	}
	Out = FLinearColor(FCString::Atof(*Bits[0]), FCString::Atof(*Bits[1]), FCString::Atof(*Bits[2]), Bits.Num() > 3 ? FCString::Atof(*Bits[3]) : 1.f);
	return true;
}

/** Sets a number or a colour of a struct by its name, from text. */
static bool SomaLiquidsSet(const UScriptStruct* Kind, void* In, const FString& Field, const FString& Value)
{
	const FProperty* Found = Kind->FindPropertyByName(FName(*Field));
	if (const FFloatProperty* Number = CastField<FFloatProperty>(Found))
	{
		Number->SetPropertyValue_InContainer(In, FCString::Atof(*Value));
		return true;
	}
	if (const FBoolProperty* Flag = CastField<FBoolProperty>(Found))
	{
		Flag->SetPropertyValue_InContainer(In, Value.ToBool());
		return true;
	}
	if (const FNameProperty* Named = CastField<FNameProperty>(Found))
	{
		Named->SetPropertyValue_InContainer(In, FName(*Value));
		return true;
	}
	if (const FStructProperty* Colour = CastField<FStructProperty>(Found); Colour && Colour->Struct == TBaseStructure<FLinearColor>::Get())
	{
		return SomaLiquidsColour(Value, *Colour->ContainerPtrToValuePtr<FLinearColor>(In));
	}
	return false;
}

bool USomaLiquids::SetByName(FSomaLiquid& Liquid, const FString& Field, const FString& Value)
{
	if (Field.Equals(TEXT("Tint"), ESearchCase::IgnoreCase))
	{
		FLinearColor Through;
		if (!SomaLiquidsColour(Value, Through))
		{
			return false;
		}
		Liquid.Look = Tinted(Liquid.Look, Through);
		return true;
	}
	if (Field.Equals(TEXT("InMetal"), ESearchCase::IgnoreCase))
	{
		FLinearColor Colour;
		if (!SomaLiquidsColour(Value, Colour))
		{
			return false;
		}
		Liquid.Look = InMetal(Liquid.Look, Colour, Colour);
		return true;
	}
	if (Field.Equals(TEXT("Thick"), ESearchCase::IgnoreCase))
	{
		Liquid.Behaviour = BehaviourOfThickness(FCString::Atof(*Value));
		return true;
	}
	if (Field.Equals(TEXT("Look"), ESearchCase::IgnoreCase))
	{
		// (a look from nothing, as MakeLook makes one: the colour, then how cloudy, how much of a sheen, how glossy)
		TArray<FString> Bits;
		Value.ParseIntoArray(Bits, Value.Contains(TEXT(";")) ? TEXT(";") : TEXT("/"));
		if (Bits.Num() < 3)
		{
			return false;
		}
		Liquid.Look = MakeLook(FLinearColor(FCString::Atof(*Bits[0]), FCString::Atof(*Bits[1]), FCString::Atof(*Bits[2])),
			Bits.Num() > 3 ? FCString::Atof(*Bits[3]) : 0.f, Bits.Num() > 4 ? FCString::Atof(*Bits[4]) : 0.f, Bits.Num() > 5 ? FCString::Atof(*Bits[5]) : 0.8f);
		return true;
	}
	return SomaLiquidsSet(FSomaLiquidBehaviour::StaticStruct(), &Liquid.Behaviour, Field, Value)
		|| SomaLiquidsSet(FSomaLiquidLook::StaticStruct(), &Liquid.Look, Field, Value)
		|| ((Field.Equals(TEXT("Name"), ESearchCase::IgnoreCase) || Field.Equals(TEXT("bLeavesFilm"), ESearchCase::IgnoreCase) || Field.Equals(TEXT("FilmDriesIn"), ESearchCase::IgnoreCase)) && SomaLiquidsSet(FSomaLiquid::StaticStruct(), &Liquid, Field, Value));
}

bool USomaLiquids::Same(const FSomaLiquid& A, const FSomaLiquid& B)
{
	return FSomaLiquid::StaticStruct()->CompareScriptStruct(&A, &B, PPF_None);
}

/** The names of what differs between two of a kind: of how a liquid moves and of how it looks, each number by itself. */
static void SomaLiquidsDiffer(const UStruct* Of, const void* A, const void* B, TArray<FString>& Out)
{
	for (TFieldIterator<FProperty> It(Of); It; ++It)
	{
		const FStructProperty* Struct = CastField<FStructProperty>(*It);
		if (Struct && (Struct->Struct == FSomaLiquidBehaviour::StaticStruct() || Struct->Struct == FSomaLiquidLook::StaticStruct()))
		{
			SomaLiquidsDiffer(Struct->Struct, Struct->ContainerPtrToValuePtr<void>(A), Struct->ContainerPtrToValuePtr<void>(B), Out);
		}
		else if (!It->Identical_InContainer(A, B))
		{
			Out.Add(It->GetName());
		}
	}
}

FString USomaLiquids::Differ(const FSomaLiquid& A, const FSomaLiquid& B)
{
	TArray<FString> Names;
	SomaLiquidsDiffer(FSomaLiquid::StaticStruct(), &A, &B, Names);
	return FString::Join(Names, TEXT(", "));
}

USomaLiquids::FBodyWashed& USomaLiquids::OnBodyWashed()
{
	static FBodyWashed Is;
	return Is;
}

USomaLiquids::FBodyCleaned& USomaLiquids::OnBodyCleaned()
{
	static FBodyCleaned Is;
	return Is;
}

void USomaLiquids::WashBody(AActor* Body, const FSomaLiquidWash& By)
{
	if (Body)
	{
		OnBodyWashed().Broadcast(Body, By);
	}
}

void USomaLiquids::CleanBody(AActor* Body)
{
	if (Body)
	{
		OnBodyCleaned().Broadcast(Body);
	}
}
