# Soma Liquid: API guide

Soma Liquid is an experimental C++ plugin for Unreal Engine 5.8 and 5.9 that simulates liquids in real time. The plugin contains a particle solver in GPU compute shaders, pools with a height-field wave simulation, and wet-surface textures for skeletal meshes. The only dependency is the engine plugin `ProceduralMeshComponent`.

[README.md](README.md) summarises the method, the tested platforms, the installation and the performance. This guide documents each class with examples, parameters, measured costs, test results and known gaps. [LIQUID.md](LIQUID.md) documents the solver for developers who modify the plugin.

| Class | Function |
|---|---|
| `USomaFluidComponent` | Particle simulation of all liquid outside pools. Each world has one shared instance, created on first use. |
| `USomaSpoutComponent` | Emitter with a specified flow rate, speed and width |
| `USomaLiquidComponent` | Pool with a wave simulation, on any actor |
| `USomaBlobComponent` | Ball of liquid that retains its shape and bursts under load, on any actor |
| `USomaMeltComponent` | Replaces a mesh, for example a door, a chair or a floor slab, with particles of the same shape and appearance. The liquid can solidify again. |
| `USomaFluidFootingComponent` | Collision for characters on solidified particle liquid |
| `USomaSplashComponent` | Emits particles where a body enters or leaves a pool |
| `USomaColds`, `FSomaCold`, `ISomaChills` | Freezing within a cone or sphere, and the interface for objects that react to cold |
| `USomaPoolIceComponent` | Ice on a pool, with collision, a limited duration, cracking and melting |
| `USomaUprightPoolComponent` | Vertical pool in a doorway or frame, without collision |
| `USomaLiquidColumnComponent` | Narrow column of liquid along any path, with gravity toward the path instead of down |
| `USomaLiquidPillarComponent` | Wide, straight column of liquid with gravity toward its axis, large enough for a body |
| `USomaLiquids`, `FSomaLiquid` | Definition of a liquid: name, physical properties and visual properties. The plugin includes eleven presets. |
| `USomaLiquidAsset` | Data asset with the definition of a liquid, for pools and spouts |
| `USomaFluidBudgetComponent` | Upper limit for the amount of particle liquid in a level |
| `USomaLiquidMaterials` | Access to the liquid materials for other meshes of a game |
| `USomaFilmCopy` | Snapshot of the wet surfaces of a skeletal mesh, for display on another mesh component with the same asset |
| `USomaLiquidMirrors` | Representation of liquids in hardware ray-traced reflections and lighting |
| `USomaLiquidHall` | Artificial reflection environment for metallic liquids in levels without reflections |

The solver reads the skinned mesh of any character without additional setup. A game with additional bodies per character, for example simulated soft tissue or cloth, can supply the bodies to the solver, see [Bodies of your own](#bodies-of-your-own).

The sections below use the following terms:

| Term | Meaning |
|---|---|
| loose liquid | Particle liquid of a `USomaFluidComponent`, as opposed to a pool |
| skin of a liquid | Triangle mesh of the liquid surface |
| film | Thin liquid on a body, stored in a texture instead of particles |
| solid | Collider |
| put away | At rest and excluded from the simulation |
| graphics chip, processor | GPU, CPU |
| step, round | Substep of the simulation, iteration of a linear solver |

## Put it in, or leave it out

1. Put the folder into your project as `Plugins/SomaLiquid`, and name `SomaLiquid` in your `.uproject`. C++ has to be compiled: a project of Blueprints alone needs a (blank) C++ class once.
2. In the `Build.cs` of a module that includes one of its headers, name `SomaLiquid`.
3. Its shaders are the engine's to compile at the first start, which takes some seconds. Its materials (`Content/Liquid`) are asked for by code alone; the plugin's
   `Config/Game.ini` has them put into a packaged game.

`python3 Tools/try.py` builds it in an empty project of its own and runs its tests there (`--at-once 5`: all five side by side, 14 minutes for 25 with four cores and 15 GB); `python3 Tools/try.py game` compiles it as a finished game has it.

**To look at it first**, there is a bare room with seven scenes in it (honey that is poured, five liquids side by side, a splash, ice, something that melts, a pool on its side, and the plugin's name in letters of honey that fall into a pool and melt), which are the moving pictures of [README.md](README.md). In any project that has the plugin:
`UnrealEditor <project> "/Engine/Maps/Entry?game=/Script/SomaLiquidLab.SomaLiquidLab" -game -LiquidLab=honey` (or `kinds`, `splash`, `ice`, `melt`, `upright`, `title`, `coat`). `coat` dips a character with the engine's own mannequin into a basin of glue and lifts it out, for the coat with a thickness that glue leaves (`CoatThick`). Five more scenes show the columns with radial gravity: `column` (three narrow columns, balls thrown through them), `falls` (narrow columns whose gravity ends, by `FallDown` and `FallDownFrom`), `tube` (a column whose path swings), `pillar` (a wide column) and `streams` (for measuring; `-LiquidLabMany=<n>` columns). `-LiquidLabStills=<s>,...` together with `-LiquidLabFilm=<folder>` renders single pictures at the given seconds. Each scene is a function of a few lines in `Source/SomaLiquidLab/Private/SomaLiquidLab.cpp`
that uses the plugin as a game does, so they are examples too. `-LiquidLabOf=pearl` shows one with another liquid (`kinds` keeps its five). `python3 Tools/try.py build film` films them. The module is loaded only where a game runs uncooked, and nothing else needs it: to be rid of it, take it out of `SomaLiquid.uplugin` and delete its folder.

The first liquid, in any actor of a running game (one with a root component: an actor that is only code has none until you make one, and is at 0, 0, 0 wherever it was put):

```cpp
#include "SomaFluidComponent.h"
#include "SomaLiquids.h"

USomaFluidComponent* Loose = USomaFluidComponent::Of(GetWorld());
const int32 Honey = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Honey));
Loose->Pour(Honey, GetActorLocation() + FVector(0.0, 0.0, 150.0), FVector::ZeroVector, 300.f);   // 300 cm3, at rest, and it falls
```

**In the editor**, without a line of code: Add Component on any actor, group Soma. "Soma Liquid Pool" is a pool (`USomaLiquidComponent`), "Soma Liquid Spout" pours (`USomaSpoutComponent`), "Soma Loose Liquid" is all that is out of a pool, for the whole
world and with its settings (`USomaFluidComponent`; a spout needs none, it makes it by itself), "Soma Loose Liquid Budget" how much of that may lie about (`USomaFluidBudgetComponent`), and "Soma Pool Splash", one for the level, has what falls into its pools splash (`USomaSplashComponent`). Pick a liquid in `Preset`; as they come, with nothing set, a pool and a spout are of water. All of it begins with play. Before that a blob
("Soma Blob", `USomaBlobComponent`) is seen as it will lie, a pool shows its surface and how deep it is, and a spout its mouth and the way its stream takes in its first second, with a head on the line for each quarter of one (fainter: it doesn't pour yet, `bPours`): lines in the liquid's colour, in the level's
view and in a Blueprint's, which follow every change. A game has none of these lines. A liquid as a file is in the content browser under Add, Miscellaneous, Data Asset, `SomaLiquidAsset`; a new one is water.

To leave it out, leave out the folder.

### In a game that is given out

- **Shader model 6, for loose liquid.** Only with it is loose liquid worked out on the graphics chip. Without it the processor does the same,
  which takes many times as long, and the log says so once. Everything else of the plugin is content with 5. What a game is packed with is in Project Settings,
  Platforms ("D3D12 Targeted Shader Formats" for Windows, "Targeted RHIs" for Linux). Where a project says nothing of it, Unreal packs 5 alone for Windows, both for a Mac,
  and for Linux 5 alone on 5.8 and both on 5.9. A project that the editor makes anew from one of Epic's templates says 6, and that alone, for all three: there is nothing to do in it.
  In `Config/DefaultEngine.ini`:

  ```ini
  [/Script/WindowsTargetPlatform.WindowsTargetSettings]
  +D3D12TargetedShaderFormats=PCD3D_SM6

  [/Script/LinuxTargetPlatform.LinuxTargetSettings]
  +TargetedRHIs=SF_VULKAN_SM6
  ```

  Shader model 5 stays beside it for a chip that has no 6, unless the project has taken it out, as those templates do.
- **The first drops of a play.** The plugin has 57 programs of its own on the graphics chip. A finished game for Windows or Linux has them made ready by Unreal as it starts (`r.PSOPrecache.GlobalShaders`; by
  its source, not measured). On a Mac Unreal makes each as it is first asked for, which held up the frame in which the first drops fell by 0.7 to 0.8 s where the system didn't have them from an earlier run. So there
  the plugin has them made ready itself, once in a run, as the first of its pools, spouts, loose liquids or budgets comes into a level that is played (`soma.FluidMakesReady`, 1; the log says how long it took).
  If liquid first comes into your level with something that is made in play, call `FSomaFluidGpu::MakesReady()` behind the loading screen (`SomaFluidGpu.h`, module `SomaLiquidShaders`).
  Those are the programs that move the liquid and shape its skin. What draws that skin is another matter: where pipelines aren't made beforehand (the editor's program doesn't), it is made as the first drop comes into sight.
  `USomaLiquidMaterials::MakesReady(On, At)` hangs liquid with nothing in it on a component of yours: a frame or two of it before the camera, in the dark, and it is made.
  In a level where something can melt, say so (`bMelted`), and hand over those things and their `Neighbours`, one in each look (`Melts`): they are photographed before they melt, by pipelines of their own.
  And each loose liquid (`USomaFluidComponent`) reads everybody's skin once, for its own size of drops, beside the game's thread: some 10 ms of another thread for a whole body, half a second or so
  after the liquid's component is there. So make the component that a splash or a burst goes into together with the level or the creature, not in the frame that it bursts in: there the skin has to be read
  at once, 5 to 9 ms on the game's thread.

## A pool of liquid: `USomaLiquidComponent`

**Experimental.** A standing pool: a level surface inside a rectangle (or a circle, or any outline), so deep, that carries waves. The pool is not a volume of liquid: it does not flow, its level
does not rise by what is put in, and only its surface is drawn. The basin is yours: it needs a floor and walls of the level's own to stand in, and nothing of it stops anybody at its edge.

```cpp
#include "SomaLiquidComponent.h"

// A pool 6 m by 3 m and 60 cm deep. The second argument is the middle of its surface, the third turns it about
// the upright (degrees), the fourth is how far it reaches to either side of its middle, the fifth its depth.
USomaLiquidComponent* Pool = USomaLiquidComponent::Pour(PoolActor, FVector(600.0, 0.0, -10.0), 0.f, FVector2D(300.0, 150.0), 60.f);
Pool->Preset = ESomaLiquidPreset::Pearl;      // one of the plugin's, in the plugin's own materials

// Or of the game's own: a preset to start from, and any of its numbers changed (the next part lists them).
Pool->Preset = ESomaLiquidPreset::Custom;
Pool->Liquid = USomaLiquids::Preset(ESomaLiquidPreset::Honey);
Pool->Liquid.Name = TEXT("Treacle");
Pool->Liquid.Look = USomaLiquids::Tinted(Pool->Liquid.Look, FLinearColor(0.35f, 0.08f, 0.01f));

// Or one that was saved as a file in the editor (USomaLiquidAsset): it goes before Preset and Liquid.
Pool->LiquidAsset = TreacleFile;

// Or simply so thick (0 to 1; Preset left at ByThickness), in materials of the game's own. (With no Material it is as clear as water.)
Pool->Thick = 1.f;
Pool->Material = SurfaceMaterial;
```

Or add the component to an actor in the editor: its place is the middle of the surface, `HalfSize` and `Depth` its size. Only its yaw is used: the surface is level however the component is tipped.
`bRound`: it is the ellipse that fits `HalfSize`. Any other outline, in C++: `SetShape`, with a function that says for a place how far within the pool it is (cm; below 0: beside it).

- **What stirs it.** Whoever stands in the surface (a pawn, as round as its capsule is) and whatever physics moves: where something comes into it the liquid is heaped up round it, where it leaves the
  liquid is drawn down, so whoever wades pushes a bow wave and trails a wake, and what falls in throws a ring, also if it is through between one frame and the next. `Disturb(Place, Height, Radius)` stirs it from the game, and
  `GoesThrough(A, B, Radius, Rises)`, told in each frame, tells it of something that it doesn't find by itself, such as a creature that is no pawn (`USomaSplashComponent` does so for all that it sees): a rod with
  round ends, and how fast that goes up where the surface cuts it. A fast one takes the liquid beside it along: up to 8 cm heaps up round what dives in, and sinks round what leaps out.
  A thick liquid is drawn up after what leaves it, by a few centimetres (4 cm in glue after a character lifted out in 1.8 s), and then levels. Whether something is in the surface is asked of the surface at rest, so
  the liquid that has been drawn up doesn't follow somebody who hangs over the pool.
- **Something draws it to itself** (experimental): a magnet over a pool of metal, or a spell. `DrawTo(Place, Height, Across)` raises the surface into a low dome on the side of the pool that is nearest to
  a place in the world: up to `Height` at its top (30 cm at the most) and `Across` wide (110 cm). Everywhere else the surface sinks by the volume that the dome takes, and nothing runs over the edge. Call it in each frame for a place that moves, and raise `Height` by a few centimetres a second
  for a slow creep, because waves run out from every quick change. `DrawTo(Place, 0)` lets the surface become level again. A frozen surface isn't drawn anywhere.
- **How fast its waves travel** (`WaveSpeed`, 0). With 0 they have the speed of real water waves 60 cm long, the length that a body makes, over liquid of this `Depth`: 97 cm/s from half a metre on, 91 at 14 cm, 67 at 5 cm. No waves run in
  oil, glue or honey. There the setting decides how fast a dent closes, and 0 stands for up to 150 cm/s: half of a dent 40 cm wide is gone after 0.3 s in oil and 0.8 s in honey, and later in a layer less than 23 cm deep. Any other value applies to
  every liquid. `GetWaveSpeedNow()` returns the speed in use. Up to 2026-12-30 the default was 150 cm/s.
- **Loose liquid** that falls into it is the pool's: it is taken out of the simulation, and a ring goes out from there.
- **Who has been in it is wet** up to where it stood on them, in the liquid's own film: the world's loose liquid shows that (the next part says on whom). That goes for pawns: where a pawn is in the pool is told by its root component. Another actor with a skeletal mesh stays dry in it.
- `GetSurfaceHeight(Place)`: how high it stands there now, with its waves (world z). `IsOver(Place)`: whether a place is over, in or under it. `GetLiquid()`: what it is.
  `IsUnder(Place)`: whether a place is in the liquid itself. Whoever has thousands of places to ask about asks `MayHold(Box)` for a box round many of them first: where that says no, none of them is in it.
- **It bears nobody up and slows nobody down by itself**: a character walks through it as through air until your movement component does something about it. What a plugin with bodies of its own can do
  there is in "Bodies of your own".

**A film on a floor** (experimental) is the same component with next to no depth, `bLies`: a slick of oil, with an edge that wanders like that of something spilt. It lies as the floor does, on a slope too.

```cpp
// On the floor, about a place, reaching 1.5 m to either side; the rotation is the floor's own.
USomaLiquidComponent* Slick = USomaLiquidComponent::Spill(FloorActor, OnTheFloor, FRotator::ZeroRotator, FVector2D(150.0, 150.0), ESomaLiquidPreset::Oil);
Slick->LooksThick = 0.3f;     // cm: a few millimetres of oil, through which the floor shows
Slick->Sheen.Covers = 0.7f;   // and patches in two shades on it, which cover up to seven tenths of the floor
```

Particles that fall on a film lie on it. With `bTakesIn` (since 2026-12-31, experimental) the film takes them in as a pool does: each is removed as it touches the surface, which ripples there. Set it where many particles come down on a film of a dark liquid, because particles that lie on such a film stand out as pale lumps. How far the rings run depends on the liquid and on `Calms`: none run in oil or in anything thicker, and with `Calms` at 5, as `Spill` sets it, they die within
some 12 cm. A liquid with the viscosity of water and `Calms` at 1.2 gives rings that cross a puddle.

A film is a rectangle with round corners. With `bRound` (since 2026-12-31 also for films) it is the ellipse that fits `HalfSize`, and with `SetShape` any outline; `EdgeWanders` draws the edge in from there. The bays of a small round puddle lie closer together than those of a large one.

`LooksThick` makes a film clear, and a clear film can't be told from a dry floor a few metres away, least of all in a dark room. `Sheen` (`FSomaFilmSheen`) draws patches of a shimmer on it, as on a wet road that oil has dripped on: `Covers` is how much
of the floor they hide where they are strongest (0, as it comes: there are none), `Shade` and `OtherShade` are their two colours, `Rainbow` how much of a film of oil's other colours comes on top, `Patches` how long they are (cm), and `Glows` how much light
they give of their own, which a dark room needs a little of. In stills of dark rooms, one even colour over the whole film looked like a painted board, and a strong rainbow like neon. `Sheen` changes the look alone: not how slippery the film is, nor the coat that
it leaves on skin. A game that draws a film on a mesh of its own gets the same look from `USomaLiquids::LookOfFilm`, and multiplies that mesh's texture coordinates, which go by the metre, by `FSomaFilmSheen::Fineness`.

## What goes into a pool splashes, and what leaps out of it: `USomaSplashComponent`

**Experimental (since 2026-12-25).** A pool by itself is a surface that carries waves: whoever falls in makes a ring, and nothing leaves it. With this component, what goes into the pools of a level and what comes
out of them strikes some of them out, as loose liquid: a crown round an arm or a leg that goes in fast, more ahead of one that sweeps along near the surface, and a column where something large has gone
under and the hole behind it closes. Whoever leaps up out of a pool bursts through its surface, draws a tail of it up after them, and rains the rest off on the way. All of it tears as it flies, into strands and
drops of many sizes, and falls back into the pool, on to the floor beside it and on whoever stands there, who is wet by it.

```cpp
#include "SomaSplashComponent.h"

USomaSplashComponent* Splash = USomaSplashComponent::Of(GetWorld());     // one for the level, on an actor of its own. Or add the component to any actor in the editor
Splash->OnSplash.AddDynamic(this, &AMyLevel::PlaySplash);                 // for a sound: which pool, where, how fast it was struck (cm/s), how much was thrown (cm3)
Splash->AddThing(Oar, FVector(-90.0, 0.0, 0.0), FVector(90.0, 0.0, 0.0), 4.f);   // something that it can't find by itself: a rod with round ends, in the thing's own space
Splash->AddThing(Harpoon, FVector(-90.0, 0.0, 0.0), FVector(90.0, 0.0, 0.0), 4.f, 250.f);   // the same with an upper limit for its drops: about 250 cm. Drops leave as fast as the thing goes, and at 12 m/s they rise 7 m, above most ceilings
```

It finds the pools by itself, and who may go in: every character whose skeletal mesh has a physics asset, by the shapes in that and as thick as the skin lies round them; a pawn without one by its capsule; and
whatever physics moves. The component tag `USomaFluidComponent::PoursThroughTag` leaves a mesh out. It tells the pool of all whom it sees go through the surface (`GoesThrough`), so that this heaps up, sinks and
sends its rings for a creature that is no pawn as well. Who goes in is left alone: the pool bears them by its surface as that stands, those waves like any others. Leaving it off: have none; taken away, it takes
along what is still about of its drops.

**However fast, and from however near** (since 2026-12-27). Something that you let go 5 cm over a pool, or shoot into it at 30 m/s, splashes as much as what falls from high up. For each pool looks in every frame who is
at its surface (`GetAtSurface()`, for a part of yours that has to know as soon), and what physics moves says itself how fast it goes. Whoever is moved by anything else has to be seen on their way: two frames, and no faster
than 20 m/s. Beyond that they were put there, and that strikes nothing. What is no component of anybody's is found by nobody: loose liquid that is thrown into a pool makes rings and strikes no drops out of it.

Nothing in it says that this is a fall, that a wade and that a leap. For each shape that the surface cuts it is worked out how much that takes along there, and how fast ([LIQUID.md](LIQUID.md), "What is struck out
of a pool"), and what of that would rise higher than `LeastHeight` is thrown. So whoever falls in flat throws far more than somebody who goes in like a knife, a leg that is pulled out at a run throws a glassful, and
whoever slips in or out slowly throws nothing. The thicker the liquid the less of it leaves, and the lower: drops of
glue, honey or any other liquid with a viscosity over 10 cm2/s go no higher than about half a metre.

**A creature that comes out of a pool** (or anything else that isn't there until it does) needs no call of its own. Its mesh has to go up through the surface, at the pace of the leap: one that appears over the
surface, or is over it a frame later, has cut nothing. Two frames in which it is drawn before its nose is through are enough, and it may come from under the floor of a shallow pool, which hides it until then. A mesh
that isn't drawn throws nothing.

| | |
|---|---|
| `Pools` (none named: every one of the level) | Which. Never a film on a floor (`bLies`) nor a pool that lets nothing go (`bLoose` off). |
| `LeastDepth` (10 cm) | A pool less deep than this is left out. |
| `Strikes` (1) | So many times as much as comes of the reckoning, for the look of it: 2, with a `DropSize` of 1.25, looks fuller from across a room and is no more drops than 1 with a `DropSize` of 1. 0: nothing. |
| `LeastHeight` (8 cm) | Only what would rise higher is thrown: the pool's own waves show the rest. |
| `MostDrops` (4000) | So many drops a second for each pool at the most, and no more than that at once. Where there would be more, what is thrown has more and larger holes in it, and the strands between them stay as thick. |
| `DropSize` (1 cm) | How wide a drop is. Half as wide is eight times as many for the same splash; drops of 1.5 cm look like crumbs. |
| `Into` (one of its own) | Another `USomaFluidComponent` for the drops, such as the level's (`USomaFluidComponent::Of`): they are as wide as that has them then. |
| `SeenFrom` (3000 cm) | Further than this from every player's view nothing is thrown, and no surface is stirred by it. 0: wherever it is. |

`MakeDrops()` gives the loose liquid that its drops go into, and makes it if nothing has been thrown yet: for a part of yours that throws drops of its own, or to have it made before the first leap. What it throws is drawn with the pool's own water behind it, which the engine leaves out by itself; drops of yours that come up out of a pool need that said: `SetSeenBefore(Middle, HalfSize, Yaw)` on the loose liquid that they go into, with the pool's place and size. `GetNumThrown()`, `GetThrown()` (cm3), `GetDrops()` and `GetCostMs()` say what it has done. `soma.FluidTrace 1` has a line for each splash, and one a second for what its own work takes.

**What it costs**, on a cloud machine without a graphics chip (not measured on a Mac yet): its own work is 0.01 ms a frame, 0.1 ms in the two frames a second in which it looks round for pools and characters, and
1 to 3 ms in the dearest frame of a leap. (Who is at its surface each pool asks by itself, 5 to 10 microseconds a frame, with or without this component.) A creature with a skin of 423,000 triangles takes 2 ms once, when it is first found. The rest is its drops', which cost what loose liquid does (they are solved in two
steps a frame at the most, `MostSteps`): the 5,200 of a large animal that bursts out of glue took 14 ms a frame in the solver in the first second, 7 in the next and 5 to 7 after that, on one core. Glue creeps for long:
with nobody near its puddle was still being worked out 17 s later, so a level that wants it to end sooner says so in its cleanup (`USomaFluidBudgetComponent`, 20 s as it comes).

**Keep a wall or a floor behind it.** The engine draws its water, which is what every liquid of this plugin is drawn as, before the sky's own atmosphere and the fog that lies in front of it. Drops that
fly in front of nothing but such a sky are dark for that reason; in front of anything solid they are as they should be.

## Cold, and ice on a pool: `USomaColds`, `USomaPoolIceComponent` (experimental)

Let cold out somewhere, and whatever liquid it reaches freezes for a while: a gust of frost, a bottle that bursts, a draught out of a wall. **It is told once in each frame that it goes on**, as a cone (or a ball, where both of its ends are the same place), and needs nothing set up on the pool.

```cpp
#include "SomaCold.h"

// In each frame in which it blows: from a mouth to a place on the water, 1.2 m wide there. Its middle is solid after half a second.
FSomaCold Cold;
Cold.From = Mouth;
Cold.To = OnTheWater;
Cold.WideAtEnd = 60.f;
Cold.Much = DeltaSeconds / 0.5f;     // 1 is all the way from liquid to solid at once; below 0 it is warm, and thaws
Cold.StaysFor = 7.f;                 // s that what is solid stays so once no more cold comes
Cold.Reaches = 320.f;                // cm that it will get to if it goes on, for whoever has the wits to see it come (a creature that is in there); may be left out
Cold.LooksAhead(GetWorld(), { Breather });     // what stands in it keeps it from what is behind (rays: ten times a second is enough, keep Stops in between)
USomaColds::Chill(this, Cold);
```

- **On a pool frost comes first**: it creeps over the surface like fern and bears nothing. Where enough has gone in it sets, and is solid to everything: whoever walks up to it walks on over the pool, and what falls on it lies there.
- **What has set is the liquid's own surface**: it sets at the height at which the liquid stands there and in the waves that run through it at that moment, and rises and sinks with the pool. What lets the cold out can ruffle the liquid as it does so (`FSomaCold::Ruffles`, cm): so a calm pool too sets with ripples in it. `USomaPoolIceComponent::Relief` is how much
  steeper than they are those waves look to the light.
- **What it comes to is up to the liquid** (the next table): water to slippery ice, glue to something as firm underfoot as any floor, oil to nothing that bears, only to oil that is much thicker.
- **It is slippery as water ice is, and its rim stops nobody**: whoever goes slowly gets across, whoever runs onto it falls, and can slide off it into the liquid that is still open.
- **It thaws as it was made**: each place has a time of its own, so a path that somebody froze ahead of them opens behind them. It cracks `Warns` seconds before it gives way, breaks up into floes, and melts.
- **It keeps clear of what stands in the liquid**, and breaks open over whoever gets in under it.
- On a film on a floor (`Spill`) it bears nothing, for the floor does; what treads there has it under the soles as it is now: ice where it was water, and oil that is hardly slippery any more.
- `USomaLiquidComponent::Freezes` is how readily that pool does it (0: not at all; 1: as its liquid does), `IceClass` your own class of the ice with other numbers or another material, `GetIce` the ice of this moment, `IsSolid(Place)` whether it bears there, `GetFrozen(Place)` how far it is on the way.
- **Your own things can answer**: any actor or component with a collision that is an `ISomaChills` gets `Chill(Cold)` in each frame that it is reached, and `Cold.At(Place)` says how much of it a place gets. One without a collision says `USomaColds::Answers(this)`.
- **What comes of it**, for a sound or a bit of play: `USomaColds::Of(this)->OnIce` says what sets, cracks and gives way, where and how much of it; `OnChill` every cold that is let out.
- To try it in any level: the console command `soma.ChillHere` freezes whatever liquid is ahead of who plays (`soma.ChillHere 200 80 1 7`: so far ahead, so far to either side, how much, for how long).

Each liquid says in its own numbers what the cold does to it (`FSomaLiquidBehaviour`; the last in `FSomaLiquidLook`):

| Number | As it comes | Says |
|---|---|---|
| `Freezes` | 1 | How readily: 2, in half the time; 0, not at all. |
| `Hardens` | 1 | How far: 1, it gets solid and bears. Less, and it only gets thicker, by that share of the way to 1000 cm2/s, and bears nobody. |
| `SlipsCold` | 0.7 | The share of its grip that whoever treads on it loses once it is as cold as can be (`Slips` says that for the liquid as it is). |
| `Frosts` | 1 | How much frost is seen on it. |

| Ready-made | What the cold makes of it | `Freezes` | `Hardens` | `SlipsCold` | `Frosts` |
|---|---|---|---|---|---|
| `Water`, `Pearl`, `Iridescent` | Slippery ice, clear and dark, white on the crests of its waves and along its rim | 1 | 1 | 0.7 | 1, 0.6, 0.7 |
| `Oil` | Oil as thick as something between syrup and honey (91 cm2/s), dull, and far less slippery; it bears nobody | 1 | 0.6 | 0.2 | 0.22 |
| `Syrup`, `Honey` | It sets like toffee, with nearly the grip of a floor | 1 | 1 | 0.13, 0.1 | 0.35 |
| `Glue` | It sets, with the grip of a floor, and sticks to nothing | 1 | 1 | 0 | 0.6 |
| `Slime` | A firm jelly that bears, and is a little slippery | 1 | 1 | 0.3 | 0.45 |
| `Cheese` | It sets, sooner than the others | 1.5 | 1 | 0.05 | 0.25 |
| `Alabaster` | Stone again, in half the time | 2 | 1 | 0 | 0.2 |
| `Quicksilver` | Dull metal, and smooth | 1 | 1 | 0.5 | 0.4 |

A liquid made with `BehaviourOfThickness` has all of them by how thick it is. `USomaLiquids::ViscosityWhenCold` and `SlipsWhenCold` say what comes of them on the way.

It is drawn in `M_SomaLiquidIce`, in the pool's own colours; on a metal only its frost and its cracks are, and between them the pool mirrors as it did. With a surface material of your own on the pool, or where the plugin's isn't there, name yours in the ice's `Material`: what each point's colour says is written there.

What has been run: on 5.8.4 for Linux, a pool 5 m long and 62 cm deep that somebody freezes a path across and walks over: without a picture for the numbers, and drawn. The ice's work on the game's thread was 0.01 to 0.4 ms a frame.
On water, twenty walks onto it: with half the stick (150 cm/s) nobody slipped; at 200 cm/s the first step slid 20 cm and could be caught; at 500 cm/s they went down and ended 53 cm deep in the water beyond it; crouched, at 225, feet skidded 6 to 11 cm. At `SlipsCold` 0.8 to 0.9 a careful walk was so slow that it didn't get across 5 m before the ice gave way.
On glue they walked and ran across at their own pace; on oil they were carried nowhere, stood 62 cm deep in it and waded at 20 to 50 cm/s. With a stream of 1.6 l/s falling into the water beside it, it set in that stream's waves. On films of water, oil, glue and slime. The other liquids only by their numbers. Not on a Mac or Windows yet, nor on a pool that slopes or moves.

### On liquid that runs, falls and lies loose

The world's loose liquid (`USomaFluidComponent`) and every spout (`USomaSpoutComponent`) answer by themselves, on the graphics chip and on the processor.

- **A puddle sets where it lies**, about a second after the cold has begun. **A stream builds up**: what comes down on what has set there already sets on it, so a stream of 0.9 l/s that is breathed on for three seconds becomes a column 80 cm high.
- **What flies is held back** for as long as the cold blows over it: a jet of 1.5 l/s at 750 cm/s that hit somebody with 12 N fell short of them from the first second on. In the air nothing sets that hangs together with nothing: that falls, thick and as lumps.
- **A mouth freezes** as well, if the cold gets to it: less and less comes out, and at last nothing, and what was on its way hangs from it as an icicle, 70 cm long under a tap at 170 cm. When it thaws that falls, and it runs again.
- **Set liquid is solid to other liquid and stays where it is.** It bears nobody by itself: where somebody or something moving comes into it, it breaks there. Next to somebody's skin nothing sets, so nobody is walled in. What it rests on may give way or go off: then it is let go of within a tenth of a second.
  A mesh that it lies on as it is drawn (`LiesOnTag`) is skin only while it moves, and a quarter of a second longer. What has been told to set (`SetAll`, `SetWhere`, below 0) sets and thaws by that alone: cold is seen on it as frost, and goes again; and what is loose beside it sets on it as on stone.
- **It thaws unevenly**: the lumps of it at different times, what lies bare a third sooner than what is all inside. So a column gives way at its foot first, falls, and may set again as a heap.
- A liquid whose `Hardens` is below 1 (oil) never sets: it gets thick, and slow, and runs on.
- **What it costs**: 0.05 to 0.35 ms a frame on the game's thread for 5000 particles of it, and nothing while nothing is cold. What is cold is not put away when nobody sees it.

| To call | Does |
|---|---|
| `USomaFluidComponent::Freezes` | How readily all of it does it (1: as each liquid does; 0: not at all). |
| `GetFrozen(At, Round, OutSet)` | How far what lies round a place is frozen, and how much of it is set. The spout has a `GetFrozen()` of its own. |
| `AddFrozen(Liquid, At, Velocity, Cold, StaysFor, bSet)` | Puts a particle in that is cold already, or set from the start: something solid that is to melt can be put into a level as frozen liquid. |
| `HoldFrozen(At, Round)` | For this frame, frozen liquid holds on to a place where nothing solid stands: a wire mesh, a thread, a spout of your own. |

`USomaColds::OnIce` says it here too, with nothing for `On`. **Frost is seen on it** as on a pool's ice: feathers on what is only cold, which goes dull under them, and on what is set clear ice with white on top of it, along its outline and
where the cold ends (`Frosts` of its look; `Shaders/Private/SomaLiquidFrost.ush`). A material of your own is told how cold the skin is at each point by the red and the green of its vertex colour: both full where nothing is cold, less red the colder it is, less green the further it is
set. (Its blue and alpha say something else: "How fast it goes", below.) In mirrors that are traced by rays there is none on it.
What has been run, all of it without a picture on 5.8.4 for Linux, in a game: water in a puddle, a stream, a tap and jets; oil, glue, honey and cheese in some of them; and the steps of the graphics chip held against the processor's with cold and set liquid, on a software Vulkan. Not on Metal.

## A pool on its side, to walk through: `USomaUprightPoolComponent` (experimental)

A doorway, an arch or a frame on a wall, filled with liquid that stands: a pool with a gravity of its own, into its plane. A deep one swells before whoever comes through it, flows round them and closes behind them. Out of a thin one they strike rings, as a stone does out of a pond, and real drops, which
its gravity draws back into it (`bKeepsDrops`). A thick one they press in, and it lies over them as a film for as long as a liquid like that lets itself be drawn out, opens over a hand or a knee first and over the rest of them after that, closes behind them and hangs on to them by a few strings that part and draw back.
**Nothing of it stays on anybody:** no film, no drops, and what they had on them they still have. (What flies out of a frame on a wall that something is to leap out of can be the level's liquid instead, which falls to the floor and wets: `bSplashes`.)

```cpp
#include "SomaUprightPoolComponent.h"

USomaUprightPoolComponent* Pool = NewObject<USomaUprightPoolComponent>(Arch);
Pool->Wide = 120.f; Pool->High = 220.f; Pool->Spring = 160.f;   // a round arch; ESomaUprightShape::Oval for a frame, SetOutline for any other
Pool->Preset = ESomaLiquidPreset::Iridescent;                   // any liquid: a thin one lets go at once and rings, a thick one stretches after them
Pool->bKeepsDrops = true;                                       // whoever breaks through it strikes real drops out of it, and they fall back into it
Pool->bFull = false;
Pool->SetupAttachment(Arch->GetRootComponent());                // its origin: the middle of the opening's lowest edge. X points out of the opening, Z up
Pool->RegisterComponent();
Pool->Fill();                                                   // it wells up from the sill, in FillsIn seconds; Fill(false) drains it
```

- **What it does follows from what it is of** (`Viscosity`, `Springs`, `Coheres`) **and from how hard it is pulled into its plane** (`Pulls`, 260 cm/s2 as it comes, about a quarter of the world's gravity: the less, the slower
  it swings back). A gel (viscosity 200, springs 400) is drawn out by some 17 cm over a chest before it opens, comes back slowly and is flat again without having swung. Where `Deep` is less than 30 cm there is less of it to be drawn
  out, and it tears the sooner: in a frame 10 cm deep three times as soon. What is drawn out of that is a skin as clear as the rest, where so much comes out of a deep one that it pales.
- **What is thick lies round over whoever comes out of it, and hollow about whoever goes in** (new). A gel over somebody is a mound that runs out into the surface about it, with their hands and knees coming out of it first, and not the cast of their body; what they leave in it is a hollow or a hill, and no print of them: where nobody holds it any more it draws itself even within a few pictures. How round: 17 times the
  root of its thickness over `Pulls`, in cm (a gel of 60: 8; one of 200, or honey: 15), and where `Deep` is less than 30 cm as much less as that is. What comes to less than two of the places that it is worked out at (`Cell`) is left out: water, oil and quicksilver, and glue in a frame 10 cm deep, lie as tight as a wet
  cloth for the moment until they open.
- **What is thin rings as a pond does** (new). Water, quicksilver and whatever else is less than some 2 cm2/s thick parts at the first touch, so nothing of it is drawn over anybody. Whoever comes strikes it where they first touch it, the harder the faster they are and the more of it they press aside: with their head, chest and
  hips hardest, with a hand or a foot a little, and not again with what follows through where it is open already. What goes down there comes up round it, and runs out at some 55 cm/s. Long waves run faster in it than shorter ones and very short ones faster again, so one blow becomes several rings, which cross those of the others,
  come back from the rim and die down. (In one that stood out by 32 cm while somebody walked through, 5 were left after two and a half seconds, 3 after four and 0.3 after ten.) No blow throws it up faster than its waves run. Nothing of this is switched on: a gel's thickness swallows it.
- **A deep one is a body of liquid, and not only its surface** (new). Where `Deep` is more than 10 cm, and wholly from 40 on, whoever moves in it moves what is before them and beside them too, as far as some four times the width of a limb: it swells while they are still on their way, flows round them, and leaves one round hollow
  behind them, which closes with a jet in its middle and rings round that. All of somebody counts as one there (their flow is evened out over 14 cm): limb by limb it kept the outline of a body in it for a third of a second. Whoever is taken away behind it, as a game may do with whoever goes in, moves it for 0.4 s longer, as if
  they went on, so that it closes. What gets too steep topples, and is gone the sooner.
- **Its edge may slide along the stone** (`Slides`, cm; new), as that of a liquid in a basin does. Then all of it swings from one side to the other and back when somebody has gone through. The stone has to go on that far before its plane and behind it, or a gap is seen there. 0, as it comes: it is held fast where it
  meets the stone. What is thick slides less (one of 60 cm2/s a fifth as much).
- **Its own drops** (`bKeepsDrops`, new; off as it comes). What breaks through it strikes real liquid out of it, by the same reckoning as out of a pool in a floor: a crown that tears into strands and drops. They leave its surface where that opens, fly out along its X, run along whoever they meet, and fall back into it, for their gravity is the pool's
  (`DropsFall`, 450 cm/s2) and not the world's. Where they come down they strike small rings. They leave no film, wet neither skin nor hair and go along with nobody. `DropSize` (1.6 cm) says how wide one is, `DropsReach` (160 cm) how far out about the furthest get, `Strikes` (3) how many times as much leaves it as a body that goes in
  strikes out of a pool, `MostDrops` (4,000) how many a second at the most. `Jets` (3) is for what shoots out where it closes behind somebody who has gone in: a ragged jet, parts of which go up to so many times as fast as that was measured behind a ball in water, and which comes apart as it flies. With 1 it is one smooth
  column that is no longer than wide at a walk. They are a loose liquid of this pool alone (`GetLoose()`, with `bByItself`), made as play begins: they never run together with the level's, and cost nothing while none of them fly. A level's budget counts them while they do. What comes down beside the opening
  dries up within some two seconds. `GetNumThrown()` and `GetNumBack()` say how many have left it and come back.
- **Small ripples all over it at rest** are its look's (`PoolNet`, `PoolNetWide`: "What a liquid looks like"), drawn in its material and worked out nowhere, so they cost the game's thread nothing.
- **A light deep in it** is its look's too (`PoolGlowDeep`, new): what it glows with lies that far behind it, as in a swimming pool at night with its lamps on. It is bright in the middle and dark toward its walls, and seen through the surface, which bends it with every wave: so the small ripples and the rings draw bright lines and
  dark ones, a hollow is a dark one, and whoever is in it stands dark before it. Its own drops are lenses before that light, bright in the middle and dark at the rim, and where they have run together to a sheet one sees the pool through it. With `PoolGlowDeep` 0 the light lies in the surface itself, evenly.
- **Going into a shallow one, somebody has it rise round them** (new). What they press aside has nowhere to go where there is only a wall behind it, so it comes up as a collar round whoever goes in, twice as much of it as that is in one that has next to nothing
  behind its surface and less the deeper it is, runs together behind them and settles. From 30 cm of `Deep` on there is none, and none for whoever comes out.
- **It is solid to nobody, holds nobody back, and leads nowhere.** Where one gets to through it is up to the game. `OnPassed` says who goes through, where and how fast.
- **Who is there** it finds by itself, four times a second, and whoever is new some twenty times while a player has it near and in view (`bLooks`): characters with their shapes in physics, and what physics moves. Or tell it, with `bLooks` off: `Comes(Who, Going)` (with `Going` as they are put
  somewhere else, right behind it: coming out of it they have it over them from the first moment, as if they had pushed it out that far), `Leaves(Who)` (gone in the middle of it: what hung on to them parts, and it closes), and `GoesThrough(A, B, Radius, Going)` in each frame for what isn't an actor of its own.
- **Behind it** needs something solid that is `Deep` behind it at the most: it is never pressed in further than 2 cm short of that. A wall a few cm behind it is seen dimly through the liquid (its look's `PoolSeenInto`).
- `GetStandsOut(At)` says how far it stands out of its plane at a place, and `GetSwell()` how far at the most. `Disturb(At, Height, Radius)` heaps it up about a place, `Push(At, Pace, Radius)` gives it speed: for whatever is about to come out of it. `SetFrozen(1)` has it stand as it stood.
- **It can climb out along somebody** (`Climb(Who, Out, Pace)`, new): a coat of it creeps up on them from wherever they touch it, `Out` cm out of its plane at the most and `Pace` cm/s fast, first on what touched it first. `Climb(Who, 0)` lets go, and it falls back in waves. It is only its shape: it holds nobody and draws nobody in.
- **Cold freezes it over** as it does a pool in a floor ("Cold, and ice on a pool"), as readily as `Freezes` says (0: not at all) and as its liquid does. Where it has set it stands still, with the waves that ran through it then and with frost on it, cracks and thaws. **It is
  solid to nobody even so:** whoever goes through breaks it there. Whoever is to be kept in by it, or out, asks: `IsSolid(Place)`, `GetFrozen(Place)`, `GetSolid()` (how much of the opening it is). `IceMaterial` is what the ice is drawn in.
- **A material of your own** (`Material`) is told how far the surface bulges at each point by its second texture coordinate (its first number: how much it is bent there both ways together, in 1/cm, more than 0 where it stands out as a hill), and that this is so by the scalar parameter `Bulges`, which is 1 on this pool and on nothing else that wears the plugin's pool material. `OpensWide` and `OpensHigh` say how large its opening is (cm). Its tangents run along the sill. Its own drops are drawn in the `Material` of its liquid; without one in the plugin's, which is
  told where the pool stands as well (`LitAt`, `LitOut`, `LitUp`).
- **`bSplashes`** (off as it comes) has whatever strikes it, or breaks out of it, strike drops out of it as out of a pool in a floor: real ones of its liquid, which fly out along its X, fall to the floor, run there and
  wet whoever they hit. The level's splash throws them, by its own numbers (`USomaSplashComponent`: `Strikes`, `LeastHeight`, `MostDrops`, `DropSize`), and is made if there is none. The surface itself is drawn out and closes as ever. With `bKeepsDrops` this isn't read.
- **As still as a painting** it lies with `Heaves` 0. Then nothing of it is worked out until somebody comes (`Comes`), or something stirs it.
- **What it costs**, on one core of a cloud machine without a graphics chip (not measured on a Mac yet): at rest nothing but its picture, some 22 times a second while a player is near, and with `Heaves` 0 and `bLooks` off it doesn't even tick. One of water 1.2 x 2.2 m
  takes up to 0.6 ms a frame while somebody goes through, 0.2 as long as it swings after them (`GetCostMs()`), and 0.4 more for its picture. In a gel as thick as honey each step takes more than twice as long. Drops of its own cost what so much loose liquid does: somebody at a walk
  struck 3,700 out of one and 5,100 out of another, 4,500 of them in the air at the most, and the last were gone two and a half seconds later. `Strikes`, `DropSize` and `MostDrops` make them fewer.

## Columns with radial gravity: `USomaLiquidColumnComponent`, `USomaLiquidPillarComponent` (experimental)

Both components simulate a column of liquid whose gravity points to the axis of the column from all sides instead of down. The column needs no container and can stand, lie or hang at any angle. Bodies and physics objects displace the liquid; the displaced volume leaves the surface as particles, which the radial gravity returns to the column. Neither component has collision or exerts forces on a body.

| | `USomaLiquidColumnComponent` | `USomaLiquidPillarComponent` |
|---|---|---|
| Axis | Any path: a list of points or a spline component of the actor, open or closed, fixed or moved every frame | Straight: Z of the component |
| Radius | 1 to 10 cm | 20 to 100 cm, wide enough for a body |
| Simulation | One-dimensional shallow-water equations for a round cross-section along the path, plus the displacement of the axis and Fourier modes of the cross-section | Height field on the lateral surface and on the rounded top (linear potential flow, solved per mode), a coarse 3D flow inside, air bubbles |
| Particles | A `USomaFluidComponent` with an `FSomaFluidPull` toward the axis, shared by all columns of a world with the same `DropSize` | The same |
| Application | Trigger lines, swinging tubes, strands of a viscous liquid, decoration | Tanks without glass, decoration |

The material of both is `M_SomaLiquidColumn`, and a column with a second look has `M_SomaLiquidColumnTwoLooks`. Clear water is invisible in a dark room, because the room offers nothing to refract or reflect. Set `Glow` in such a room: the liquid then emits light in proportion to its depth along the line of sight.

### Narrow columns along a path

```cpp
#include "SomaLiquidColumnComponent.h"

USomaLiquidColumnComponent* Line = NewObject<USomaLiquidColumnComponent>(Wall);
Line->Points = { FVector(0, 0, 30), FVector(140, 40, 55), FVector(280, 0, 30) };   // component space, cm
Line->Radius = 2.4f;
Line->Runs = 90.f;                                   // flow speed along the path, cm/s
Line->Glow = FLinearColor(0.045f, 0.115f, 0.135f);   // for a dark room
Line->bLetsGoWhenTouched = true;                     // a trigger line. Default: the liquid closes again behind the body
Line->SetupAttachment(Wall->GetRootComponent());
Line->OnTouched.AddDynamic(this, &AMine::OnLine);    // FSomaColumnTouch: actor, bone, place, velocities
Line->RegisterComponent();
...
Line->Fill();                                        // the liquid runs in again from the first point
```

- **Path.** `Points` are connected by a smooth curve, or by straight lines with `bSmooth` off. `bRing` closes the path. `bAlongSpline` reads a spline component instead. `Radii` sets one radius per point.
- **Ends.** An end is assumed to lie inside a wall or another object, where the column widens by `Flares` over `FlaresOver`. `bOpenStart` and `bOpenEnd` round an end that lies in the open, for example the lower end of a tube that hangs from a ceiling.
- **Moving paths.** Call `SetPoints` every frame, or move the component. The liquid has inertia and lags behind its axis. `Pulls` is the radial gravity and determines the lag. A pendulum of 3 m needs 1500 to 2500 cm/s²; at the default of 600 the column loses a part of its liquid. `bFastAtEnds` makes the liquid follow the path exactly at each end that is not open; the permitted lag grows with the distance from that end. Set it for a column that connects two moving objects.
- **Interruption.** `LetGo(From)` removes the radial gravity, starting at the point of the path nearest to `From` and spreading at `LetsGoAt`. The column breaks up into particles, which fall. `FallDown(Past)` (since 2026-12-31, experimental) removes it everywhere in the same moment, and the column falls with the velocity that the liquid had. On the way it breaks up as a falling stream does: lengths of 7 to 30 radii draw together into one drop each, with a round head below and a tail above, and the threads between two drops tear. `FallDownFrom(From, Pace, Past)` begins at the point of the path nearest to `From` and spreads in both directions at `Pace`; the rest of the column stands still until then. The liquid becomes particles where it meets something solid, the surface of a pool or a body, and runs off to all sides from there. The ground under each part is found by line traces in the moment of the call; bodies and physics objects can move into the way later. `Past` is an actor that the liquid falls through, for example the object that it rose from. `Falls` limits the share of the volume that is converted into particles, for all three functions; a thick column otherwise produces thousands. `Fill` lets the liquid run in from the first point, or from both ends toward the middle with `bFillsFromBoth`. `Empty` removes the liquid at once. After its level was hidden and shown again, a column is full if `bFull` is set, and empty otherwise.
- **A second look.** With `bSecondLook` on, set before the column is first drawn, a column can change its appearance during play. `TakesSecondLook(From, Pace)` spreads `SecondLook`, `SecondGlow` and `SecondGlowDeep` over the column at `Pace` cm/s in both directions, starting at the point of the path nearest to `From` (0: the whole column at once). `SecondLookOver` is the length of the transition. `TakesFirstLook()` restores the first look, and `GetSecondLook()` returns the share of the column that has the second one. One material blends the numbers of both looks (`M_SomaLiquidColumnTwoLooks`; the red channel of the vertex colour is the weight of the first). The simulation is not affected, and particles have the first look.
- **Viscous liquids.** Ripples, foam and unevenness decrease with the viscosity of the preset. Honey is smooth and opaque and needs no `Glow`. Suggested values for a hanging strand of honey: `Runs` 10 to 20, `Splashes` 0.3, `Pulls` 1500 if the path moves.
- **Detection.** A body displaces the liquid, so a point inside a body is never inside the liquid. For contact tests use `OnTouched`, or compare the distance to the axis (`GetPlaceAt`, `GetLiquidAt`), not `GetDistance`.
- **Particles.** `DropSize` is the edge length of the cube of liquid that one particle represents. `Splashes` multiplies the displaced volume. The radial gravity acts on particles within `Reach` of the axis and fades over the last third. A particle that falls back into the column is absorbed: its volume and momentum return to the liquid. All other particles evaporate within 2 s. They leave no film on a body. The shared `USomaFluidComponent` stops ticking when the last particle is gone.
- **Washing** (since 2026-12-29). A column of a liquid with `FSomaLiquidBehaviour::bRinses` (water, pearl and iridescent water) washes a body with a skeletal mesh that touches it, as a shower does: films and loose drops of other liquids go from the skin, and the skin is wet afterwards. The wash covers the skin where the column flows round the body. From there the water runs down the body at 150 cm/s, during the contact and for `RunsOnFor` (1 s) after the body has left the column. That time is for a column 10 cm thick or more; it is shorter for a thinner one, and 0 at 5 cm and less: such a thin stream washes only the skin that touches it. Before 2026-12-30 the wash ended with the contact, and a body that walked at 2 m/s through a column 10 cm thick had glue on 71 % of its skin afterwards. `WashesBy` is the rate; at the default of 12 per second, nine tenths of a liquid are gone 0.2 s after the water has arrived. `bWashes` turns washing off. Columns of oil, honey, glue and other liquids without `bRinses` neither wash nor leave a film.
- **Bodies that stay.** Liquid that reaches a body at less than 60 cm/s relative speed flows round it without spray, so a body that stands in a column with the default `Runs` causes spray for the first two seconds only. From 200 cm/s on all of the displaced share becomes spray.
- **Out of sight.** While no player sees a column, it throws no particles, and its mesh is updated ten times a second at most, also with a body in it. A column whose path moves, that lets go or that falls is updated every frame, because it can enter the picture at any moment. `OnTouched`, `bLetsGoWhenTouched` and `LetGo` work as in sight.
- **Cost**, measured on one core of a cloud machine without a GPU, six columns of 4 m in view: 0.05 to 0.07 ms per column and frame at rest, 0.24 to 0.35 ms while a body displaces the liquid, excluding particles. Not measured on a Mac yet. `soma.ColumnTrace=1` logs the cost and the number of particles thrown and absorbed in the last second, `GetCostMs()` returns the cost.

### A wide column

```cpp
#include "SomaLiquidPillarComponent.h"

USomaLiquidPillarComponent* Column = NewObject<USomaLiquidPillarComponent>(Hall);
Column->Radius = 46.f; Column->Height = 215.f; Column->RoundedTop = 34.f;
Column->Glow = FLinearColor(0.005f, 0.036f, 0.054f); Column->GlowDeep = 130.f;     // dim in the middle ...
Column->GlowAtFoot = 14.f; Column->GlowAtTop = 11.f; Column->GlowEndsOver = 32.f;  // ... and bright at both ends
Column->Shines = 2.4f;                               // light on the surroundings and on a body inside, lux
Column->SetupAttachment(Hall->GetRootComponent());   // origin: centre of the foot
Column->RegisterComponent();
...
Column->ReachFor(Hand);                              // an arm of liquid extends to a place; call it again as the place moves
Column->Engulf(Somebody, Hand);                      // the liquid spreads over a body and follows it
Column->EndReach(); Column->LetOff(Somebody);
```

- **Appearance.** With an even glow the column looks like gel. The values above give the appearance of lit water: little light in the middle, bright ends, light shafts, and the reflection of both ends in the waves on the far side of the surface.
- **A camera in the column.** The engine draws the surface of water from outside only. While the camera of a player is in the column or within 70 cm of it, a post-process material (`M_SomaLiquidWithin`, `ESomaLiquidSurface::Within`) therefore adds the view from within to the picture: the haze and the glow of the liquid along the line of sight, and on the far side the waves, the refraction of what is outside and the reflection of both lamps. It takes the column for a cylinder with a rounded top; an arm or a bulge is not part of it. `bSeenFromWithin` turns it off. For anybody farther away it costs nothing.
- **Lights.** `Shines` places two point lights without shadows on the axis. Their light decreases gradually to zero at `ShinesFar` and not with the square of the distance, because the whole column represents the light source. For the same reason their soft source radius is 0.8 times that of the column: a pool beside the column reflects a point light as a glaring spot, and a light with `SourceRadius` as a white disc. Place other lights inside a column the same way (`SetUseInverseSquaredFalloff(false)`, `SetSoftSourceRadius`), otherwise a body next to such a light is overexposed. Lights inside the column do not contribute to the light that the material scatters.
- **Bodies.** The component moves nobody. The forces on a body in the column, for example buoyancy, are the task of the game; the scene `pillar` of the test room contains an example. `GetShareInside` returns the submerged share of a body, `GetFlowAt` the velocity of the liquid.
- **Spreading over a body.** `Engulf(Who, From, Pace, OutTo)` covers every part of the body, however far out of the column it is. `OutTo` (cm) limits this: the liquid then covers less and less of a part with its distance from the column and closes round a limb that sticks out further like a collar. Use 30 for a body that something else draws into the column. The surface is a height field over the column, and its grid is too coarse for a single leg far outside: without the limit, the liquid stands about the leg in flat blades. `FoamsAtBodies` (0 to 1, default 1) is the share of the usual foam where the liquid spreads over a body and where limbs pass through the side; with a lower value, a body that is drawn into clear liquid stays visible.
- **A bulge without foam.** The last argument of `ReachFor`, `Froth`, is the share of the foam that the surface makes while an arm extends and falls back: 1 for an arm that breaks out of the liquid, 0 to 0.2 for a side that only bulges and stays clear.
- **A mesh that is part of the column** (since 2026-12-30). `MakePart(Outer, Wide, Joins, Runs, Brighter, Denser)` returns a material instance for a mesh that comes out of the side, such as a limb or a stream: the look of the column's liquid, the column's light, and the column behind it. The component updates the instance when the liquid, the light or the place of the column changes. The engine draws only the nearest water surface of a pixel. A mesh in this material whose end lies in the column therefore joins with it, and nothing of the mesh is visible inside. The mesh states the thickness of the liquid and how stirred it is in its first texture coordinates, and the distance along it and the angle round it in the second; its tangents point along it. Two things make the transition continuous. The end of the mesh widens until it is tangent to the side (`GetDistance` returns the distance and the outward direction). The mesh states more liquid than it has, up to the diameter of the column, because water a hand wide is pale next to a column a metre wide; `Denser` gives the material the same factor, which it needs where the mesh lies directly in front of a body.
- **A second look** (since 2026-12-30). A wide column has the same settings and functions for this as a narrow one: `bSecondLook`, `SecondLook`, `SecondGlow`, `SecondGlowDeep`, `SecondLookOver`, `TakesSecondLook`, `TakesFirstLook` and `GetSecondLook`. The second look spreads through the volume of the liquid from the given place, in billows, as a dye does in water. `SecondShinesIn` is the colour of the two lights of the column in the second look, and the light components in `LampsBeside` change to it as well, for a game that lights the column with lights of its own. All that belongs to the liquid takes part: the bubbles, the view from within, and every mesh with a material of `MakePart` or `MakeCurrent`. An arm or a mesh outside the column has the second look as soon as it starts to spread. Drops that the column throws change once 0.4 of the column has.
- **A current in the column, and ice** (since 2026-12-30). Behind the surface of its water the engine shows opaque objects only, so a second body of liquid inside a column is invisible. `MakeCurrent(Outer, Runs, bIce)` returns an opaque material instance for a strand of liquid in the column. It calculates the light of the column behind the strand, refracted by it, and adds twisting threads and beads of air. The third texture coordinates state how much of the strand is there and how faint it is. Where the first number falls below 1 the strand separates into threads, and at 0 it is gone. Where the second one rises to 1 the strand loses its threads, its air and its rim, and only refracts the light of the column: visible while it moves, and hard to see otherwise. With `bIce` the strand is clear ice with facets, cracks and frost; `EndsCurrent` sets the place along the mesh at which the ice ends in splinters. Neither is visible within 10 cm of the near side of the column or at its foot. Outside the column the strand is visible only where the column stands between it and the camera (since 2026-12-31): the engine draws no water surface behind another one, so the surface that the strand has there from `MakePart` is missing in the picture, and the opaque material stands in for it. The ice is not visible outside the column. Other objects behind a strand are hidden by it.
- **A swirl in the liquid** (since 2026-12-30). `Bend(At, Along, Wide, Much, Going)` places a swirl in the column that is as clear as the rest of the liquid. Two things show it. It carries the air bubbles along that it meets. And it bends the line of sight, so the light shafts of the column shift where it is, as things do behind warm air. `At` is its middle and `Along` half of its length, both in world space; `Wide` is its radius in cm. `Much` is the strength of the bend from 0 (none) to 1 (0.5 rad). Above about 0.9 the light breaks into rings, which look like an object. `Going` is the velocity of the liquid on the middle line of the swirl (world space, cm/s); at `Wide` from that line it is a third. Zero leaves the bubbles alone. A column has one swirl at a time, and it stays in place until the next call. Call the function every frame to let it drift, and with `Much` 0 and `Going` zero to remove it. The swirl does not act on the surface or on the flow that the bubbles drive, and what stands behind the column does not shift. The bend has no effect with a `Material` of your own, unless that material reads the parameters `ColumnSwirl`, `ColumnSwirlAlong`, `ColumnSwirlWide` and `ColumnSwirlBends`.
- **Washing.** A wide column washes as a narrow one does (`bWashes`, `WashesBy`, only a liquid with `bRinses`), but the whole part of the skin that is inside the column at once, and all limbs over which `Engulf` has spread the liquid. What is left on the body as it leaves the column goes within `RunsOnFor` (1 s, since 2026-12-30), while the water runs down the body. The foot of a body that runs through a column 90 cm wide is in it for as little as 0.1 s; without this time a part of the other liquid stayed on it.
- **Splashes.** `Splash` produces a crown of particles at a place on the surface, for a body that enters or leaves faster than the simulation resolves. Limbs that cut the surface strike out particles without such a call. The column absorbs particles that fall back into it; all others evaporate within 2 s. As with narrow columns, there are none while no player sees the column.
- **Bubbles.** `Bubbles` and `BubbleSize` define a plume from the foot to the top. The bubbles drive the flow in the column (`bBubblesDrive`) and disturb the surface where they leave it (`Seethes`). `Breathe` adds bubbles at a place, for example at a mouth. While the column is out of view, or further from the camera than 1400 times `BubbleSize`, the bubbles rest and none are added. A bubble has 42 corners for a camera within 220 cm of the column and 12 for any other; right before a camera, closer than 14 cm, none is drawn.
- **Filling.** `Fill(Share, Over)` changes the volume within `Over` seconds. The column loses radius and height.
- **Collapse.** `Collapse(Out, MostDrops)` ends the radial gravity of the whole column. The liquid falls straight down, spreads over the floor as a sheet with a round edge and throws up `MostDrops` particles at the most. The sheet extends up to `Out` cm from the side of the column, less for viscous liquids. It stops at walls and runs down over edges of the floor; the component looks for both with line traces when the collapse begins. About three seconds after the last of the liquid has landed, the sheet has sunk away. `OnFilled` is called then, and `GetFilled` returns 0. `IsCollapsing` is true until that moment. `Fill` restores the column. Intended for a column whose axis is roughly vertical.
- **Cost**, measured on one core of a cloud machine without a GPU, excluding particles: 0.1 ms per frame at rest at the most, 0.25 to 0.45 ms with a body inside, 0.65 ms while an arm reaches out and draws a body in. Bubbles add 0.15 ms on average with `bBubblesDrive`, 0.02 ms without. Not measured on a Mac yet. `soma.PillarTrace=1` logs the cost and the number of particles thrown and absorbed in the last second, `GetCostMs()` returns the cost.

The scenes `column`, `falls`, `tube`, `pillar` and `streams` of the test room show both components (`-LiquidLab=pillar`).

## Liquid that runs, pours and clings: `USomaFluidComponent`, `USomaSpoutComponent`

**Experimental.** The loose liquid of a world: all of it that is not standing in a pool. It is a simulation of
the liquid itself, as free particles that each stand for a small volume of it, moved by the equations a liquid
goes by, solved for all of it together in every step: its weight, its pressure (which holds it together as
hard as it keeps it from being pressed together), how hard it is to shear, the pull of its surface, and how it
holds to what it lies on. Nothing in it is a drop, a stream, a sheet or a thread: what is poured runs, spatters,
gathers, hangs, draws out into strands and falls by what its particles do, water quickly and honey slowly, on whoever is under it, on props and on the level alike.

It is worked out on the graphics chip, and so is the skin that is drawn over it (**since 2026-12-24**; "On the
graphics chip" below). Where there is no chip that can, it is worked out on the processor, in the same steps and
many times slower, and the log says so once.

One serves a world. A pool makes it when something first comes up out of it (`bLoose`), a spout when it first
pours, a game with `USomaFluidComponent::Of(World)`. Put one on an actor of the level to set its properties
there. Nothing is added to the character and nothing is called on it. Leaving it off: have no spout, call
nothing of it, and set `bLoose` off on the pools.

```cpp
#include "SomaFluidComponent.h"
#include "SomaSpoutComponent.h"

// A stream of honey as thick as a finger: 40 cm3 a second at 50 cm/s, from a place toward another. The liquid is
// one of the plugin's, or one of the game's own making (below); a last argument is how wide a sheet it is (cm).
USomaSpoutComponent* Spout = USomaSpoutComponent::StandOf(SpoutActor, FVector(0.0, 0.0, 220.0), FVector(0.0, 0.0, 0.0), 40.f, 50.f,
	USomaLiquids::Preset(ESomaLiquidPreset::Honey));
Spout->bPours = false;                       // off and on at any time
Spout->Preset = ESomaLiquidPreset::Oil;      // another liquid at any time: what is out already stays what it was

// Or liquid from the game: a liquid, and so many cm3 of it at a place, moving so.
USomaFluidComponent* Loose = USomaFluidComponent::Of(World);
const int32 Honey = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Honey));
Loose->Pour(Honey, Place, FVector(0.0, 0.0, -50.0), 200.f);

// As before there were presets, both still there: a thickness from 0 to 1, and materials of the game's own.
USomaSpoutComponent* Plain = USomaSpoutComponent::Stand(SpoutActor, FVector(0.0, 0.0, 220.0), FVector(0.0, 0.0, 0.0), 40.f, 50.f, 0.f, 0.f, LiquidMaterial);
Plain->WetMaterial = FilmMaterial;           // optional: what the liquid leaves on skin, as a pool's
Plain->WetOverMaterial = FilmOverMaterial;   // optional: the same on a head that is a mesh of its own
const int32 Thin = Loose->AddLiquid(0.f, LiquidMaterial);
Loose->SetLiquidFilm(Thin, FilmMaterial, FilmOverMaterial);
```

A spout is a scene component: it pours along its own x, a sheet along its own y (`Width`), `Flow` cm3 a second
at `Speed` cm/s. A stream as thick as a finger is 40 at 50; a sheet 60 cm wide and a few millimetres thick,
1500 at 100. What falls gets faster, and as much thinner: that finger's is thinner than a particle (6 mm) after a hand's
breadth and comes down as a file of single drops, which nobody sees from across a room. A stream that is to be seen for half a
metre and more wants 150 and up, and a spout just added has that. (Where one is too thin from the mouth on the log says so.) `GetPoured()` and `GetSpilt()` say how much it has poured and how much of that there was no room
for. It pours into the world's loose liquid; with `PoursInto` (experimental) into another `USomaFluidComponent`, one with `bByItself`: for a stream of so many litres
that the world's would have no room for them, in a coarser grain.

A round stream leaves it whole, in close-packed layers of particles, and as unsteady as a real stream of its
size, pace and liquid is (`Wavers`, 1). Thin liquid that leaves a mouth fast is turbulent (the pace times the
stream's width over the liquid's viscosity past a few thousand): a jet of water at 4 m/s leaves smooth,
ripples and snakes a little as it flies, and where it lands moves about by a few centimetres. Honey and oil,
and anything slow, leave as steady as glass whatever `Wavers` is. 0 leaves every particle on the same path,
and the stream is one arc that does not change from frame to frame. At about twice the amount a jet of water
kinked, and at four times it flew in pieces (run on the build before, when the scale was twice
what it is). The waver is the same every time for a spout of the same name.

**The liquid.** `ParticleSize` (0.6 cm) is how far apart the particles lie at rest: each stands for that much
cubed (0.216 cm3), and nothing finer than that is in it: a strand breaks up when it is thinner than about two of
them, and a film thinner than a third of one is not drawn as liquid but as the wetness it leaves (below). Half
the size is eight times the particles for the same liquid. 0.4 shows thin streams and coats best, a level that much is spilled in is played with 0.8, and 3 to 6,
which is as coarse as it goes, are for what comes by the bucketful: a jet as thick as an arm.
`SkinCell` (1, experimental) is how finely the skin over them is worked out, as a share of that. What liquid costs goes for the most part by
how many particles it has, and what it looks like by this: a creature of 11.5 litres at 1.4 cm and 0.7 cannot be told from one of three times
as many at 1 cm and 1. `soma.FluidCell`, for the whole world, goes on top.
`MostParticles` (24,000: 5.2 litres at 0.6) is all there may be at a time. Room is made once all but a tenth of that is out, or once an orb as large
as the largest so far would find none: what nobody sees goes first, then what lies at rest ("Liquid at rest" below), and then liquid that has lain still on the ground for `LiesFor` (4 s), what lies
barest first. It sinks away in three quarters of a second, and quicker where more comes than that leaves room for. What there is no room for does not
come out (`USomaSpoutComponent::GetSpilt`): a jet of honey runs dry, since honey creeps for minutes and never lies
still. With `bOldestMakesRoom` (experimental, off as it comes) what has been out longest goes then, what lies on a body last of all, and a
spout always flows; what is poured or thrown all at once and is larger than any before has its room made at once. With `DriesIn` (s; experimental, 0 as it comes: nothing does)
liquid that no pull holds (below) dries up once it has been out for so long: it sinks away too, and is gone half as long again after that. That is for what a creature is made of,
which leaves some of itself wherever it goes. `ClearLiquid(Number)` takes all of one liquid away at once. The size is read when the
first liquid comes in.
**One budget for all the loose liquid of a level (experimental, since 2026-12-25): `USomaFluidBudgetComponent`.** A level where much is thrown and spilled fills up: what runs, drips and
creeps is worked out in every frame, and what lies at rest as soon as somebody comes to it. Put this component on any actor of the level, or have one made (`USomaFluidBudgetComponent::Of(World)`): four
times a second it looks at all there is, whichever `USomaFluidComponent` it is of, and where there is too much, what is missed least dries up.

| | |
|---|---|
| `MostInLevel` (8000 particles) | In the whole level, awake or at rest, a creature's own body too. Not counted: what lies on bodies, what is in a basin, and a stream that waits, put away, with its mouth. Where there is more, a tenth of the number is made free besides, so that a puddle at rest is not woken for a few drops again and again. 0: any number. |
| `MostInSight` (4000) | Of what has been left over (out for longer than `SparesFor`, held by nothing, on nobody): so much may be worked out in every frame. That is what runs, drips and creeps about in sight, and what lies near somebody; not what is put away, at rest in sight or unseen (`GetNumAway`). 0: any number. |
| `DriesAfter` (20 s) | What has lain still for so long dries up though there be room. 0: it doesn't. |
| `SparesFor` (3 s) | Where any has come out less long ago than that, none dries. |
| `SparesWoken` (5 s) | What was at rest and has come back less long ago than that doesn't count as worked out yet, nor does it dry. So nothing goes because somebody walks up to a puddle, or because a room comes into view: as a rule all of it is at rest again by then. |
| `DriesOver` (2 s) | For how long it sinks away. |
| `HowLittleMissed(Fluid, Patch)` | Whose turn it is, for a game to say otherwise (a Blueprint can): the highest first, and less than nothing stays. As it comes: what nobody sees first, and then what is the farthest away; each second that it has lain still counts for ten centimetres, up to two metres, and a film goes before what lies deep. |
| `OnDries(Fluid, Patch)` | Some begins to dry up there: for a stain of your own. |
| `GetCounts(InLevel, InSight, Dried)` | As it counted them at the last look. `soma.FluidTrace 1` says them once a second, and what a look takes. |

It never takes what lies on a body or within half a metre of one, so nobody loses their coat or the puddle that they stand in; what a pull holds; a stream that comes out just now; and what
is in a basin. And it keeps nothing from coming out: whatever is thrown finds room as ever, and what lies about makes it. A stream that something pours into a tub, or a puddle that your
level began with, is no leftover: say so with `USomaFluidComponent::AddBasin(Middle, HalfSize, Yaw)`, a box in the world in which loose liquid is there to stay (told as a drain is;
`RemoveBasin`). A pool is no loose liquid and needs none.

**Or by hand.** `GetPatches(Patches, Across)` gives what there is of one component's liquid, cube by cube of the world (50 cm unless told): where it is, how much, whether anybody sees
it, how long it has lain still, how thick, how much of it is held, on bodies or in a basin, and for how long it has been at rest (`AwayFor`) or awake again (`AwakeFor`). `Dry(Patches, Seconds, Most)`
has what is loose in some of those dry up: there is less and less of it to be seen, a film from its edge inward and a heap from the top down, and until it is gone it is liquid like any other. What
comes onto somebody meanwhile grows whole again. A puddle at rest is worked out again for as long as some of it dries, and what is put away and unseen is gone at once. Neither waits for the graphics chip.

**All that lies loose out of a level, in one call (experimental, since 2026-12-25): `USomaFluidBudgetComponent::DryLoose(World)`.** It is gone in that very frame,
whichever component it is of, so it is for a moment when nobody looks: the picture is dark, and the next attempt begins. It leaves what lies on a body and within
`Round` (60 cm) of that, so that somebody who stays behind keeps their coat and the puddle they lie in; what a pull holds; what is in a basin; and what is still in the air out of a spout or
an orb. A pool is no loose liquid. (It pays to call it. In one game what was left lying in the last rooms of a level spread the next attempt's liquid over 62 by 124 m, and a
basin that had taken the graphics chip 7 to 15 ms a frame took 170.) `ClearLoose(Stays)` (C++) does it for one component, and leaves what you want left.
A drop that gets out of the level, over a wall or through a crack, and has nothing under it for `DeepestFall` (cm; 10000: a hundred metres) is taken out
of the world once it falls as fast as liquid goes, which is some eleven metres down: else it would be worked out until it came to the world's `KillZ`, or
lay on whatever is under the level. Raise it if your game pours liquid down anything deeper; 0 leaves it to `KillZ` alone.

**Its steps.** A frame is worked out in one or more steps: as many as it takes for none of the liquid to go
further in one than four of its particles are wide (one or two for liquid that runs and creeps, more for a jet).
Up to one particle in two hundred may be quicker than that without all of them taking another step for it (`MayBeQuick`, 0.005; experimental, since 2026-12-27; 0: none may,
as it was), and what lies on something that moves counts by how much faster than that it goes. So a few drops that fly off, or somebody who runs with a coat of it on, no
longer double the work; a jet, or a thrown lump of more than that share, takes the steps that it took, and so does all of it as soon as a single particle is so quick that it
could pass through a hand or a sheet in one step (8.6 m/s with particles of 6 mm at 60 frames a second).
`MostSteps` (4) is the most it takes in a frame, and the first number to turn for speed: 3 is what we play with,
and 2, 4 and 8 look nearly the same. A frame that would need more goes on for less of its time: the liquid
runs slow for that frame, and stays whole (`GoesFor(DeltaTime)`: how long it goes on for in a frame of so long). Smaller particles need more steps for the same time.
If your game is meant to run at 60 frames a second and at times runs at 37 to 46, try `MayLag` 0.2 (0; experimental, since 2026-12-28): slow liquid then falls behind by up to a fifth in
such a frame rather than take one step more, just when there is too much to do as it is. What is thrown or poured takes the steps that it needs. Loose water may stand deep in steps
of that length (since 2026-12-28): 20 cm of water (particles of 8 mm) that a stream has stirred come to rest at 40 frames a second with one step in each (`LIQUID.md`, "Deep water in long steps"). Nothing in it goes
faster than 15 m/s (6 until 2026-12-24). While a thrown orb strikes it may take more: `OrbSteps` (8), unless
`soma.FluidMostSteps` holds it to fewer. Each step looks for the pressure in as many rounds as it needs, but no more than `MostPressRounds` (60; experimental, since 2026-12-25).
A stream needs a few, and what stands on itself the more the deeper it is. With 15 all comes out as well that is no deeper than some 5 cm, and a creature that a pull holds
together; a tank of 14 cm is pressed together a little and swings. So it bounds what the worst frames cost of a liquid that never stands deep.

**On what moves.** What lies on a body, or on a thing that moves, is taken along by the very place it lies on, an even
share of the way in each of a frame's steps. So thick liquid between something that moves and something that stays is
drawn out into a string and not cut off: honey hangs on to a ball of 3.6 cm that is lifted out of a pool of it at 30 cm/s
for some 9 cm, and between two plates drawn apart for 8, with particles of 4 mm (since 2026-12-24; both parted before they
were 2 cm apart). There is nothing to set.

**A liquid is a description** (`FSomaLiquid`, `SomaLiquids.h`): a name, how it moves (`Behaviour`, sixteen
numbers), how it looks (`Look`, some fifty) and whether it leaves a film on skin (`bLeavesFilm`). A spout pours
one (`Preset`, `Liquid`), a pool is of one, and `AddLiquidOf` gives the world one. Every number is a property:
set in the editor on a spout or a pool, from C++ and from Blueprint. **Or it is a file** (experimental): a
`USomaLiquidAsset` (`SomaLiquidAsset.h`; in the content browser Add, Miscellaneous, Data Asset), which a spout and a pool
take in `LiquidAsset`, picked from the list of them. One that is set there goes before `Preset` and `Liquid`. Without a name the liquid goes by
the file's name, so all that pours from one file is one liquid, and what is changed in the file while the game runs in the editor shows at once.
The plugin comes with eleven
(`ESomaLiquidPreset`; `USomaLiquids::Preset(Which)`, `PresetByName(Name, OutLiquid)`):

| Preset | How it moves | How it looks |
|---|---|---|
| `Water` | Thin: runs off a body about as fast as it comes, spatters, stops on skin as beads and trickles. | Clear. Skin it has been on is wet and glossy. |
| `Pearl` | As water. | White, with a sheen of colours that carries over on to the skin it has been on. |
| `Oil` | Thicker (2.5 cm2/s): most of it runs off in seconds, and what it has been on stays black with it. Slippery underfoot: it leaves a foot 0.05 of its grip. | Black and glossy, with a film of colours; skin it has been on is dark and glossy. |
| `Syrup` | Thick (50 cm2/s): runs where honey creeps, four times as fast. | Pale gold, clear. |
| `Honey` | Very thick (200 cm2/s, as a cold jar of it): lies as a layer and creeps, half a cm deep at 4 mm a second; stays on a body that walks; does not splash; lets itself down in strands that thin out until they part. | Deep amber, clear: thin on skin it is golden, and the skin is seen through it. |
| `Glue` | About as thick as syrup (67 cm2/s), and it holds harder to what it lies on. The stickiest of them; what comes of that is for whoever has the bodies ("Bodies of your own"). | Yellow and cloudy. |
| `Iridescent` | As water. | Clear, with a sheen of colours on it as petrol on a puddle has: next to none where it is seen straight on, and the more the more slantwise it is seen. |
| `Slime` | As honey, a seventh as thick (30 cm2/s) and a little lighter: it keeps together and stays where it comes down. Sticky, about a third as hard as glue. | See-through, deep blue, with a slight sheen of pearl. In another colour: `USomaLiquids::Tinted`. |
| `Cheese` | **Experimental.** As melted cheese: half as thick as honey (100 cm2/s), and it springs back ("Liquid that springs back" below), so that what is lifted out of it comes up in long strings. A little sticky, a fifth as hard as glue. | Yellow, and hardly seen through. |
| `Alabaster` | **Experimental.** As melted stone, and as heavy as stone is (2.7 g a cm3): a thick jet of it drives back whoever it strikes, or knocks them over ("What it pushes with" below). A third as thick as honey (60 cm2/s), so that it falls fast; it springs back as the cheese does and remembers for longer, so that jets and strands of it stay whole. Not sticky, for much of it stays on what it strikes. | White marble that runs: a few broad grey veins in it, dull as if honed. Light goes a little way into it, so that a thread and a thin edge let through what is behind them. |
| `Quicksilver` | A metal that runs: as thin as water, and thirteen and a half times as heavy (13.5 g a cm3). A litre of it thrown at somebody knocks them over, and a jet of it has them reel ("What it pushes with" below). It wets nothing: it draws itself into beads, runs off whatever it comes on to, and leaves no film. | A mirror of silver, dark where it is dark round it, and nothing is seen through it: a pool of it, a puddle and a drop alike. |

```cpp
#include "SomaLiquids.h"

// One of the game's own: start from a preset, give it a name, and change what should differ.
FSomaLiquid Sap = USomaLiquids::Preset(ESomaLiquidPreset::Syrup);
Sap.Name = TEXT("Sap");
Sap.Behaviour.Viscosity = 20.f;                                             // how it moves: any of sixteen numbers
Sap.Look = USomaLiquids::Tinted(Sap.Look, FLinearColor(0.2f, 0.85f, 0.3f)); // another colour
Sap.Look.Iridescence = 0.6f;                                                // how it looks: any of fifty
Spout->Preset = ESomaLiquidPreset::Custom;
Spout->Liquid = Sap;

// Changed while the game runs: all of that liquid that is out changes with it, and what it has left on skin.
USomaFluidComponent* Loose = USomaFluidComponent::Of(World);
const int32 Number = Loose->FindLiquid(TEXT("Sap"));
if (FSomaLiquid Now; Loose->GetLiquid(Number, Now))
{
	Now.Behaviour.Viscosity = 2.f;
	Loose->SetLiquid(Number, Now);
}
```

**Liquid of one name is one liquid.** What a second spout of the same name pours joins the first's, and a
description of that name with other numbers changes all of it that is out already. The log says so, once for a
name: `Sap is asked for with other numbers than it had (Viscosity, Iridescence)`. Where two parts of a game each
describe a liquid of one name, each changes it for the other whenever it asks, to and fro: let both take one
description, a preset or a file. With no name, two
descriptions are one liquid only if every number of them is the same. A world may have several liquids at a
time (`GetNumLiquids()`; 250 at the most, and whatever is asked for after that is taken for its first one, which the
log says once): they lie on and against each other as liquid does, do not mix, and
each keeps its own look, on skin too (a place on skin shows the film of the liquid that wetted it last).

A spout tells the world of its liquid when it first pours, and again whenever its own `Preset` or `Liquid` is
changed; not every frame. So what is changed on the world's liquid itself (`SetLiquid`, the console's
`soma.Liquid`) stays until the spout's own description is changed. A pool does the same, and what comes up out
of it is a liquid of its own beside a spout's of the same preset (`<Name>_Pool`): the pool draws what it
leaves on skin itself.

**How it moves: `FSomaLiquidBehaviour`.** `USomaLiquids::BehaviourOfThickness(Thick)` gives all of it for a
thickness from 0 to 1: water at 0, oil at 0.65, syrup at 0.91, thick honey at 1. That is what `Thick` on a
spout and a pool means, and `AddLiquid`'s first argument; `ThicknessOf(Behaviour)` goes back.

| | Water | Honey | |
|---|---|---|---|
| `Viscosity` | 0.01 | 200 | How hard it is to shear (cm2 a second; oil 2.5, syrup 50). What makes a liquid slow, and the true number: a coat of it runs down a wall at 330 cm/s times its depth (cm) squared over this, four times as fast for twice the depth. |
| `Coheres` | 0.16 | 0.55 | The pull of its surface: 1 is a surface tension of 109 cm3/s2 (over its density; real water has 72, honey about 50). What draws it into drops, rounds its edges, lets a bulge grow heavy before it hangs down and a strand neck before it parts. |
| `Clings` | 0.3 | 0.5 | How hard it is drawn to a solid it lies on (0 to 1): what lets it hang under one, and run on round a curve. |
| `Drags` | 6 | 0 | How hard the edge of a wetted patch holds back liquid that runs along a solid (per second): what makes thin liquid stop as beads and trickles on skin, where thick liquid is stopped by its own thickness. |
| `Pins` | 60 | 0 | What a drop of it on its own has to be pulled with before it runs at all (cm/s2; gravity is 980). |
| `Wets` | 0.85 | 1 | How far what lies thin on a solid is drawn as a film (0: each particle a drop of its own; 1: a film, however few particles are left of it). Down to -1: it stands on what it lies on as a ball does, its edge drawn in under it, as what is in a skin. |
| `Stays` | 0 | 1 | How much of it stays where it comes down on a solid (0: it comes off again and spatters; 1: none of it does). Oil 0.65. |
| `Density` | 1 | 1.4 | How heavy it is (g a cm3; quicksilver is 13.5). What it pushes a body with goes by it: "What it pushes with" below. |
| `Hits` | 1 | 1 | **Experimental.** How much harder it hits than a liquid as heavy as that does (0 to 10; 1, as hard as it really would). Only what it pushes with goes by this: it flies, runs and lies as it did. |
| `Slips` | 0.2 | 0.25 | The share of its grip a part of a body loses on ground covered with it (0 to 1; oil 0.95, syrup 0.4; the `Slime` preset 0.1, `Glue` 0). |
| `Sticks` | 0 | 0.0125 | How sticky it is (0 to 1; syrup 0.007; the `Glue` preset 1, `Slime` 0.35, `Cheese` 0.2). The liquid keeps how sticky it has left each place of a body, and tells it; what comes of that is for whoever has the bodies ("Bodies of your own"). |
| `bRinses` | on | off | Experimental. Whether this liquid takes the film of a stickier one away where it runs over it. Water does: skin that had glue on it is wet with water from then on. Oil, syrup, honey, `Slime`, `Cheese`, `Alabaster` and `Quicksilver` don't: a film with more `Sticks` stays where it is, and the liquid runs over it. `BehaviourOfThickness` turns it on up to a thickness of 0.3. |

One number is the world's and not a liquid's: `USomaFluidComponent::Rubs` (0.1), how hard a solid brakes
liquid that runs along it fast, by the square of its speed: what keeps water that runs down a body from
running away with itself. 0: it does not.

**Liquid that springs back (experimental, since 2026-12-24).** Melted cheese, a stringy slime, jelly: there are long strands in
such a liquid. They are drawn out with it, pull it together again, and let go in time. Five more numbers of `Behaviour` say how.
`Springs` is the switch: it is 0 in every preset but `Cheese` and `Alabaster`, and a liquid without it moves as it did before there was one, at no cost.

| | Cheese | Alabaster | |
|---|---|---|---|
| `Springs` | 400 | 400 | How hard it springs back when it is drawn out, bent or slid (cm2/s2: how stiff the strands are, over its density; a stringy slime 1000, a skin round something 150000). 0: not at all, and the four below count for nothing. |
| `Remembers` | 0.5 | 1 | For how long it remembers how it was drawn out (seconds; a jelly 1000000). The one to turn for longer strings. |
| `Stretches` | 9 | 12 | To how many times its length it can be drawn out until its strands are taut: what evens a string out. 0: however far. |
| `Tears` | 0 | 0 | To how many times its length it can be drawn out until its strands break (a skin 2). 0: they never do, and a string parts by getting thin. |
| `Knits` | 0 | 0 | How long what has broken takes to hold together again (seconds). 0: it never does. |

How far it is drawn out in one piece, tried outside the engine with particles of 4 mm at 60 frames a second: 14 cm by a ball of
3.6 cm that is lifted out of a pool of it at 30 cm/s (honey 9), 24 cm between two boards that are drawn apart (honey 6), 22 cm between
two balls (honey 7); with particles of 6 mm 14, 16 and 18 cm. A thin layer that is pulled apart parts sooner, at 3 to 8 cm. No string is
thinner than a particle. A spout pours it, an orb can be of it, and it lies on bodies and on things as any other liquid does. A pool at
rest (`USomaLiquidComponent`) is a surface and doesn't spring back itself; what comes up out of it does.

One number of it is the world's and not the liquid's: `USomaFluidComponent::StrandsShut` (1), how hard such a liquid draws together
where it lies loosely. It stands for the air, which presses on a string from all sides, and it is fitted and not derived: at 0 the string out
of the pool gets 4 cm long.

**How it looks: `FSomaLiquidLook`.** Four ways to a look: a preset's; `USomaLiquids::Tinted(Look, Through)`,
a look in another colour, where `Through` is the colour of white light that has come through a cm of the
liquid (honey as it comes is 0.80/0.31/0.008), and the liquid, the coat it leaves, a pool of it and its beads
all take the colour, while how cloudy, glossy and iridescent it is stays;
`USomaLiquids::InMetal(Look, Colour, Rim, Gloss)` (experimental), any look as a polished metal, a mirror in the colour told, in which whatever is round it is seen and
nothing of what is behind it, while it moves as it did (in a dark place give it some `Gleam` too, below); and
`USomaLiquids::MakeLook(Through, Milky, Iridescence, Gloss)`, a look from nothing: a colour, how cloudy (0,
clear as water or honey; 1, as milk), how much of a sheen of colours, how glossy. Then any number of it by
itself. A preset that your game wants in another look everywhere (its pools, its streams, a creature that is made of it) gets that once, before a level is built, with
`USomaLiquids::SetPresetLook(Which, Look)` (experimental): whoever asks for that preset from then on, by its name too, has it so, and it moves as it did; `ForgetPresetLook` takes that back, and `HasPresetLook` tells whether there is one. What is
there already keeps the look that it was made with. `SomaLiquids.h` says what each number is; by what they are for:

| For | Numbers |
|---|---|
| Everything | `Iridescence` (0 to 2: how much of a sheen of colours, as a film of oil on water has, on the liquid, on what it leaves on skin, on a pool of it and on its beads alike; the pearl 1, oil 0.5, the slime 0.3, the others 0), `SheenOwn` (0 to 1: how much of that sheen goes over into shades between the liquid's `Colour` and its `RimColour`, in the same bands. The sheen has pale colours of its own, and beside a warm lamp a deep blue liquid with much of it was pink, yellow and green, and so is one whose `RimColour` has much red; the slime 0.8, the others 0. Materials that were made before 2026-12-26 pass over it), `Glows` (how much it glows, against what its kind does), `Metal` (experimental: 1, it mirrors as quicksilver does, in its own colour. With more than 0.5 it is drawn as a solid metal, loose, in a pool and as a creature's skin, in materials of their own: nothing is seen through it, and it mirrors right up to the floor that it lies on and to whoever stands in it. The film that it leaves on somebody is that metal too, as far as it hides them. How bright a metal is is how much of what is round it its colour throws back: in a room lit by a few lamps a deep blue one (0.10/0.32/0.95) is dark lacquer, and silver (0.72/0.73/0.75) a mirror. A mirror in a dark place is dark however bright its colour is, for there is little to be seen in it. A bead, and what is drawn as one with other liquids (`bDrawnAsOne`), is a metal by seven tenths. Give it `Shows` and `PoolCovers` 1 with it), `Gleam` (experimental, for a metal in a dark place, loose, in a pool and as a creature's skin: a bright sky with a level edge and a few tall windows that only it sees, under what is truly round it, so that it is seen to be polished where there is hardly any light. 1 is as bright as white stone there: it goes by the level's sky light, with a quarter of that light's colour, and is nothing where there is none. What of it lies level, as a puddle or a pool does, stays an honest mirror: an even sky in it looks like pale paint. Every look comes with 0). |
| The liquid where it runs, pours and lies | `Colour`, `RimColour`, `RimBy` (its own colour straight on and slantwise); `Takes`, `Scatters` (what a cm of it takes and scatters of red, green and blue: clear or cloudy, and of what colour in depth); `ScattersOn` (how much of that goes on nearly the way it came: 0 as it comes, the alabaster 0.84. The more, the less it glows in the air with a lamp behind it, and least where it is thin, a splash or a drop); `Shows`, `ShowsInAir`, `ShowsThin` (how much of its own colour shows over what is seen through it: 0, only what the light it takes leaves; 1, paint. `ShowsThin` is for what is thin and round, a drop or a thread; what is thin and flat goes by `ShowsInAir`. For a liquid that is to be clear leave the first two next to nothing, as water has them, 0.015: the engine lights that colour without shadows, and in a dark room a twentieth of a pale one is white paper. What is clear and round in the air, a drop or a strand, shows the lamps behind it as well, as a lens does: the less of its own colour it has there, the more); `Roughness`, `Shine`, `ShineInAir`; `SheenStraight`, `SheenSlant`, `SheenPower`, `SheenInAir` (how the sheen lies on it); `DeepensInAir`. |
| What it leaves on skin | `CoatColour` (black: only wet, darker and glossy), `CoatShows` (how much a pool's coat hides of the skin), `CoatShowsLeft` (the same where loose liquid has run), `CoatTints` (how many cm of the liquid the skin is seen through: honey's 0.3 tints it golden and hides next to nothing; 0, the coat only paints), `CoatRoughness`, `CoatRoughnessOnCloth` (no smoother than this on what is worn: a film there follows the weave; 0.35 as it comes, thick liquids less), `CoatShine`, `CoatSheen`, `CoatGlow`; `CoatSpreads` (how far a drop of it goes: 1, as far as the drop wets; glue 10, for it is pressed out flat where it lies), `CoatSplat` (how thick, in cm, what an orb of it leaves where it bursts lies; glue 0.4; 0, only what its drops come to); and, experimental: `CoatThick`, `CoatRuns`, `CoatRests`, `CoatRoughnessThick`, `CoatShineThick` (a coat with a thickness on top of the film: "A coat with a thickness", below). |
| The surface of a pool | `PoolColour`, `PoolRimColour`, `PoolRimByRides`, `PoolRimBySlant`, `PoolBrokenColour`, `PoolBrokenBy`; `PoolSheenStraight`, `PoolSheenSlant`, `PoolSheenPower`, `PoolSheenLevel`, `PoolPatchy`; `PoolGlowColour`, `PoolGlowStraight`, `PoolGlow`; `PoolRoughness`, `PoolShine`; `PoolCovers`, `PoolCoversShallow`, `PoolCoversBroken`, `PoolCoversBrokenShallow` (how much of the surface's own colour shows over what is seen down through it); `PoolSeenInto`, `PoolSeenIntoShallow` (how far one sees down into it, cm), `PoolTakes`, `PoolScatters`; `PoolShimmer`; and, experimental: `PoolNet` (0 to 4: how strongly small ripples run all over it, always and from every side; 0 as it comes, 0.4 a surface at rest that is alive; from 0.5 on they hide the rings that somebody strikes in it), `PoolNetWide` (how wide the widest of them are, cm; 22 as it comes), `PoolGlowDeep` (cm: so far behind the surface lies the light that it glows with, `PoolGlow`, as in a pool with its lamps on, seen through every wave; 0 as it comes, in the surface itself. For a pool that stands on its side: one in a floor glows evenly whatever this says). Materials that were made before 2026-12-26, 19:00 UTC, pass over these three. |
| A bead | `BeadColour`, `BeadRoughness`, `BeadSheen`, `BeadGlow`. |
| Veins in it, as marble has | `Veins` (how strongly they are drawn: 0, none; the alabaster 1), `VeinColour`, `VeinsApart` (cm), `VeinsWide` (cm). |

**Veins (experimental, since 2026-12-25).** They lie in the liquid, not on it. It is poured as if it had been cut out of a stone, each particle keeps where in that stone it was as it
left its mouth, and a vein is drawn wherever the liquid passes a certain value of that. So the veins go where the liquid goes: drawn out along a string, folded where it folds, as sharp close
up as from afar; what is stirred, as where it splashes on a body, has them closer together and more winding. `VeinsApart` counts as the liquid leaves its mouth (changed later, only for what is poured from then on), and is never
less than two and a quarter particles: 3 cm particles have them 7 cm apart whatever it says, and as much wider. The rest can be turned at any time. A pool has a pattern of its own by the place, three times as far
apart, which creeps by a hand's breadth a minute; what comes up out of it with a body has veins of its own. They are drawn on the loose liquid, on a pool and on both in mirrors, not on beads and
not in the film on skin. A material of the game's own finds them in the skin's second texture coordinate (`M_SomaLiquidMixed`: the sixth), two numbers from -1 to 1 for where the point lies among them, and in
the scalar parameter `Veined`, 1 where the liquid has any; a liquid without them has neither that coordinate nor its cost.

**The materials** are the plugin's own content, `Plugins/SomaLiquid/Content/Liquid` (`/SomaLiquid/Liquid/` to the engine):
`M_SomaLiquidLoose` (the liquid itself), `M_SomaLiquidMixed` (several liquids drawn as one: `bDrawnAsOne`),
`M_SomaLiquidFilmMap` (what up to four liquids leave on a mesh, by a map over its texture space),
`M_SomaLiquidThick` (the same film together with the thick coat of a viscous liquid on top of it),
`M_SomaLiquidFilm` and `M_SomaLiquidFilmOver` (the same by the mesh's vertices, and as a coat over a whole mesh:
where there is no map), `M_SomaLiquidPool` (a pool's surface) and `M_SomaLiquidBead`; `M_SomaLiquidMetal` and `M_SomaLiquidMetalPool` (what runs and a pool's surface once more, for a liquid that is a metal); `M_SomaLiquidWorn` (the liquid as the skin of a creature, on its mesh with bones), `M_SomaLiquidWornMetal` (the same of a metal) and `M_SomaLiquidRime` (rime over such a mesh, which goes by no look); and three that only mirrors show
(`M_SomaLiquidTwin`, `M_SomaLiquidTwinMixed`, `M_SomaLiquidTwinPool`: this guide, "In mirrors and in light by rays"). Each takes every number of a
look as a scalar or vector parameter of the same name, and each liquid is drawn in instances of them with its look set
(`USomaLiquidMaterials::MakeMaterial(Outer, Surface, Look)`, `ApplyLook(Instance, Look)`, `BaseMaterial(Surface)`, for
a game that draws something of its own in a liquid's look. `MakeMaterial` takes the solid one for a metal, and `MaterialFor(Surface, Look)` says which it takes: an instance stays what it was made of, so where a look goes over from
one to the other a new one is needed, as the plugin's own parts make one; `MakeMixed(Outer, Looks)` for up to eight looks on one mesh, whose
second to fifth texture coordinates say how much of each is where). They are made by code: the editor commandlet
`-run=SomaLiquidLooks` (`SomaLiquidLooksCommandlet.cpp` in the `SomaLiquidEditor` module) writes all of them again
(`-run=SomaLiquidLooks -Only=Twin`: only those whose names go on so), and that file is where their graphs are to
be read. After every change to the properties of `FSomaLiquidLook` run it without `-Only`: `M_SomaLiquidMixed` and `M_SomaLiquidTwinMixed` read the looks
from a table (`USomaLiquidMaterials::LooksOf`), in which the position of a number follows the order of the properties. A new property shifts all
later ones, and a mixed material generated before the change then reads the wrong numbers without an error message.
`-run=SomaLiquidTry -Only=Materials` checks the positions in a few seconds. Only code asks for the materials, so the plugin's `Config/Game.ini` has them put into every packaged game (one has been packed and
run: "What has been run", below). A material of the game's own
goes in place of any of them: `Material`, `WetMaterial` and `WetOverMaterial` of the description (or of the
spout), and a pool's five.

**A creature's skin (experimental, since 2026-12-26).** `ESomaLiquidSurface::Worn` is the look of the loose liquid for a mesh with bones. `USomaLiquidMaterials::PushWorn(Instance, Joints)` has whoever is inside push it out: up to 20 joints in rows, each with where it is for as long as it
pushes nothing, by how much it is somewhere else now, and how thick they are there, all in the mesh's own space. What a limb is away from its place by, that part of the skin goes along by which it pushes against, and between there and what stays the skin is drawn out. The red of the mesh's vertex colours says how
much of that a part of the skin does: 0 stays whatever pushes. For a look that is a metal `MakeMaterial` takes `WornMetal` in its place, which is solid and does the same. `CutWorn` lays flat, 2 cm behind it, what is behind a wall.
What it costs goes by the mesh's corners and not by the picture's size: the push is worked out at each of them, several times a frame. So `PushWorn` tells the material only of limbs that are out of their place, with how far each can reach, and a corner that none reaches is done at once; and a mesh that is seen from near is best drawn on a lighter
level of detail for as long as somebody pushes.

**Rime on a creature (experimental, since 2026-12-26).** For something with bones that is cold all through and stiff with it: an instance of `ESomaLiquidSurface::Rime`, laid over its mesh with `SetOverlayMaterial`, whatever that wears. Its number `Frozen` says how cold it is: feathers of
frost creep over it from 0 on, and at 1 they have met and it is white, thinner between them, where what it wears is seen through ice. They go along with its limbs. Over the skin of the last paragraph call `USomaLiquidMaterials::GoesWithWorn(Rime, Skin)` in each frame, and the rime is pushed out
and cut as that is. Its feathers are read from a picture, `T_SomaLiquidFeathers`, that the same commandlet works out (`-Only=Feathers`): a creature can fill the screen, and reckoned at each point of it, as
they were until 2026-12-26, they took four times as long as all the rest of the rime (a large animal 1.2 m from the camera, 794 by 496 points, M2 Max: 9.9 ms of the graphics chip's time, and 2.5 since, 1 of it for the lamps' light on it).

**From the console,** while the game runs: `soma.Liquid` lists the world's liquids, each with its number, its
name and how it moves; `soma.Liquid <name or number> <a number's name> <value>` sets one number of one of
them, of its behaviour or its look (`soma.Liquid Honey Viscosity 20`; a colour as `r/g/b`:
`soma.Liquid Honey Tint 0.9/0.2/0.5`, or as a polished metal of that colour, `soma.Liquid Honey InMetal 0.9/0.2/0.5`; `Thick`, a thickness for all of how it moves; `Look`, a whole look made
from a colour as `MakeLook` makes it: `r/g/b[/cloudy[/sheen[/gloss]]]`). `USomaLiquids::SetByName` is the same
for a game's own console or table.

On a body the liquids show what they are: water runs off about as fast as it comes and leaves it wet. Honey
lies as a layer and creeps: running down a body it keeps to it, and where the body gives it nowhere lower to go
it gathers, hangs down, and draws out into one strand that thins by its own weight until it is a few particles
thick, and parts. (Nothing makes a strand but the liquid's own weight, thickness and surface. The finer the
particles, the thinner it draws out: it parts at about two of them, which is 12 mm with particles of 6 mm, and
4 mm with particles of 2.)

**What is solid to it** is found by itself, every frame, round where the liquid is:

- the skeletal meshes of pawns, and others that say so ("Bodies of your own"), posed for the liquid on the processor at a coarse level of detail: what of them is drawn solid, by materials
  whose blend mode is Opaque, or Masked where that is most of the mesh, as on Epic's own mannequins (lashes and hair that are cut out of cards are nothing to the liquid);
- everything else by its collision as the engine has it: the boxes, balls, capsules and hulls of any component
  that stops a physics body, and the triangles of a mesh that is solid as it is drawn. Of an instanced mesh
  (`UInstancedStaticMeshComponent`) that is each instance where it stands (since 2026-12-24: before, liquid fell through
  all of them, and lay on nothing at the place of the component itself). A landscape is read by its heights, only round where there
  is liquid (since 2026-12-25: before, liquid fell through it); a hole in it is a hole. What has no collision, liquid falls
  through; the log says once where any has fallen out of the world;
- **experimental:** any `UProceduralMeshComponent` that carries the component tag `USomaFluidComponent::LiesOnTag` (below), as it is drawn that frame.

What moves carries the liquid on it along: liquid that lies on something goes with the place under it, and
takes up that place's changes of speed the more the thicker the liquid and the thinner the layer. Honey poured
on a body stays on it when it walks off, and water mostly does not. When something solid jerks, glue slips on it at
0.3 m/s at the most and stays on it, while water flies off as fast as the solid was.

A solid holds the liquid that lies on it: next to the solid it goes as the solid goes, so that a thick liquid is
held by its own thickness, and a film of it hangs on under a curve as long as its surface can carry it. Thin liquid
that runs fast along a solid is braked by the square of its speed (`Rubs`). Liquid that strikes a solid fast
spreads over it by its own pressure, as far as its thickness and the pull of its surface let it, and thin liquid
breaks up into spatter at the rim. (A blob 5 cm across shot at a wall at 2.5 m/s spreads as wide as the textbook's
formula says to within 5% for liquids of 10 and 100 cm2/s, and 13 to 27% wider than it says for one of 1, nearest
with the finest particles.)

**Through bars and gratings (experimental, since 2026-12-24).** The collision of bars, a grating or a fence is as a rule one plain box, and
liquid stands before it as before a wall. A component that carries the tag `USomaFluidComponent::PoursThroughTag`
(`"SomaLiquidPoursThrough"`) lets liquid through and stops bodies as before:

```cpp
Bars->ComponentTags.Add(USomaFluidComponent::PoursThroughTag);   // any primitive component; also in the editor, under Component Tags
```

It can be put on and taken off at any time.

**On a mesh that the game shapes itself each frame (experimental)**: a cloth, a rubber skin, a tarpaulin that sags. A `UProceduralMeshComponent` that
carries the component tag `USomaFluidComponent::LiesOnTag` (`"SomaLiquidLiesOn"`) is solid to the liquid as it
is drawn each frame: its corners, and places between corners more than 1.5 cm apart, each with the way the
mesh faces there. Liquid lands on it, runs on it, gathers in its hollows, goes with it when it moves, and
falls from it; what is under it stays dry.

```cpp
Mesh->ComponentTags.Add(USomaFluidComponent::LiesOnTag);   // a UProceduralMeshComponent, with normals
ComponentTags.Add(USomaFluidComponent::LiesOnTag);         // and the component that shapes it: the liquid takes its turn after it
```

It is solid from the side its normals face, and it has to have normals. A sheet that is drawn from both sides cannot
be marked: liquid goes through it.

How a place on it moves is taken from where it was drawn over the last four frames: its speed over all four,
as far as every one of them bears that out. What is drawn is not the thing itself, and a corner may be drawn
at another place from one frame to the next where nothing has moved (a sheet that is drawn over something does that along its outline). A corner that
jumps once, or back and forth, does not move at all to the liquid, which is then pushed by the shape alone;
what really moves under the liquid carries it along four frames late; and a mesh that is given other corners
(their number changes) is still to the liquid for four frames. With `soma.FluidTrace 1` a `fluidd t=` line a
second says how many sections and points of drawn meshes are solid to the liquid, and how fast the fastest of
those moved as it was drawn and as the liquid took it.

Such a mesh takes no
wetness: thin liquid runs off it and leaves it as it was (no beads, no wet look), and honey stays on it as the
layer of particles it is. Marked meshes are found twice a second, while there is liquid.

It costs: the mesh's points are found and handed over each frame as a skin's are, all of them that lie in the box
the liquid spans, and the skin of whoever is under it still is too (on a build before the graphics chip, 135,000 to
155,000 points under a sheet where without it there were 55,000 to 65,000, and some 4 ms a frame more; not
measured since). Leaving it off: `bLiesOnDrawn = false` on the world's
`USomaFluidComponent`, and liquid falls through all such meshes.

**Where it comes from and where it goes.** In: what comes up out of a pool (`USomaLiquidComponent`, `bLoose`),
a spout, `Pour` (C++ also `AddParticle`, and `AddLying(Liquid, At, Velocity, Off, Mesh, Vertex)` for a particle on a surface that moves: `Off` is
where that surface is from the particle's middle, and with the vertex of a skinned mesh the particle goes along with that vertex from its first step on), `Throw` (next). A particle whose place or speed is not a number, that is more than 100 km from where the liquid began, or that is
faster than 100 km/s is refused: `AddParticle` returns false, and the log has one warning. (The solver works in single precision, which is a whole centimetre at that distance.) Out: into any pool it falls into, which takes it as a ring on its
surface; down a drain (`AddDrain(Middle, HalfSize, Yaw)`: a box in the world, turned about the upright, that
takes out the loose liquid that comes into it, for a spout that keeps pouring; `SetDrain(Drain, Middle, HalfSize, Yaw)` with the
number it gave puts it somewhere else, in every frame if it is to go with something, and `RemoveDrain(Drain)` takes it away); and to make room or to dry up, above. `Clear()` takes all of it away.

**Thrown as an orb (experimental): `Throw(Liquid, From, Velocity, Volume, Kind, By)`** puts so much of a liquid (cm3) into
the air as a ball that holds together until it comes to something, bursts there, and from then on is liquid like any other: glue
stays where it bursts and sticks, oil runs off and leaves the floor slippery. What is as thick as glue leaves a splat about the place that it struck as well, on the side of the body that it came from, and off the
floor or a wall it splashes up on whoever stands near (`FSomaLiquidLook::CoatSplat`, how thick it lies there). It is as wide as it takes for three fifths of the liquid to lie on skin that had none (for a litre of glue some 20 to 30 cm all
about, 9 % of a body), so one more on the same place goes out beyond the first and covers as much again. That is film, however coarse or fine the drops are. It gives the orb's number, or 0 if there
was no room for any of it. `GetOrbRadius(Volume)` says how large the ball is (a litre: 6.2 cm), for what is drawn as it swells;
nothing solid may be where it is put, nor in its way as it leaves. The game is told twice, each time once for every body and
once for the level: `OnOrbStruck`, as it strikes, and `OnOrbBurst`, a tenth of a second later, when what of it was to fly past has
flown past. `FSomaOrbStruck` has the orb, the name it was thrown under (`Kind`) and who threw it (`By`), whose body it struck (`Body`; none: the
level, or a thing), the component that took most of it (`Mesh`: of that body, or a door, a crate, the floor; none: liquid), the bone that did and all that took some (`Bone`, `Bones`), where, which way the surface faces and how the orb came
(`At`, `Faces`, `Going`), and how much of it was stopped there (`Share`, 0 to 1: 0.3 and more is a hit, less a graze; `Volume`, cm3).
It pushes nobody by itself: what it carried is its density times `Volume` times `Going`. A character of the game's own gets as much of that as the game wants.

**What you see** (`bDraws`; off, draw your own from `GetParticles`, C++) is one smooth skin over each liquid,
worked out again every frame, in the liquid's material. Liquid that lies on something no deeper than about three
particles is drawn as a layer as thick as it is there, evened out over the particles round each place; deeper
liquid, and liquid in the air, as its particles lie: a stream a few particles thick (a jet) is one body, a
single file of particles far apart is a file of drops. A layer thinner than about a third of a particle does not
lie closed and is not drawn: what is seen there is the film it leaves. The skin casts no shadow.
A layer is flat as far as one particle of it reaches, some two spacings. On a body's limb with a radius below about
that (a shin under particles of 4.5 cm, a finger under ones of 0.8) it would stand out on both sides, so liquid is
drawn there as drops, each on the point of the skin that is nearest to its particle.

**Several liquids as one body (experimental): `bDrawnAsOne`** (off). Each liquid has a skin of its own and closes
itself off from the next. On, all of them are drawn as one body, and where two meet the look of the one goes over into that of
the other with no edge between them: for eight liquids with looks of their own at the most, and any number that lie
part way between two of those (`AddBetween(One, Other, Part)`, `USomaLiquids::Between`; between one that springs back and one that doesn't
lies one that springs back the less, with the strands of the first; between a metal and one that is none it is a metal that gets darker, black glass half way, and then the other as it clears up; `USomaLiquids::MixLooks` gives the look that lies between two by its numbers alone). A spout can change what
it pours as it pours, with `Into` (another liquid) and `PartInto` (0 to 1, how far it has gone over to that): what
is out already stays what it was. They are drawn in the plugin's own material (`M_SomaLiquidMixed`) then.

The first texture coordinate of each point of the skin says what is behind it, for a material that takes
light by how thick the liquid is: x, how much liquid is behind that point (cm, up to 4); y, what is behind
the liquid there (1: something solid; 0: the liquid's own far side, as in a stream in the air). The plugin's
`M_SomaLiquidLoose` is such a material: the engine's Single Layer Water, with what it absorbs and scatters
scaled down to the liquid's own thickness. Left alone, that shading model takes water to reach as far as the
scene behind it, and draws a thread of honey in the air nearly black.

**How fast it goes (experimental, since 2026-12-26).** Where Unreal smooths the picture over several frames (TSR, and TAA) it has to know where each point of it was in the last one. What it isn't told of it takes to stand still, and most small drops that fly are then left out: before a stone floor hardly any are left of a splash that is full of them in each
picture by itself. So each point of the skin says how fast the liquid goes there, in the blue and the alpha of its vertex colour, and `M_SomaLiquidLoose`, `M_SomaLiquidMixed` and `M_SomaLiquidMetal` pass that on. There is nothing to set. The skin that the graphics chip makes says it, the one that the processor makes (`soma.FluidGpu 0`) does not.
A material of your own reads it with `SomaLiquidGoes(Blue, Alpha)` (`/Plugin/SomaLiquid/Private/SomaLiquidGoes.ush`, in a *Custom* node: cm/s, in the world, and nothing on any other mesh), and passes it on by its *World Position Offset*: a `PreviousFrameSwitch` with 0 for the current frame, and for the previous one what that gives times minus the frame's time.
**With TSR `r.TSR.Resurrection 0` is better.** 1, which the engine's second level of smoothing sets, takes pieces of the picture from frames that are a while ago, and where clear liquid moved before something bright a fine dark grid was in it, on a software Vulkan at least. With 0 there is none.

**A layer of a liquid on a mesh of your own (experimental): `ESomaLiquidSurface::Layer`.** Something that is not loose and is not simulated here, but is to look like the liquid that is: a coat on a cloth, a glaze on a pot. It is
drawn on the mesh itself, as something laid over it, in the liquid's own look, as deep at each place as a texture over the mesh's first texture coordinates says (its red, in cm). How it gets there is yours.

```cpp
UMaterialInstanceDynamic* Layer = USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Layer, USomaLiquids::Preset(ESomaLiquidPreset::Honey).Look);
Layer->SetTextureParameterValue(TEXT("LayerMap"), Depths);                                  // how deep (cm), a float a place: PF_R16F
Layer->SetVectorParameterValue(TEXT("LayerSize"), FLinearColor(Along, Across, 0.f, 0.f));   // how many places it has
Mesh->SetOverlayMaterial(Layer);
```

Its edge is round (`LayerRound`, the cm over which it comes up to its depth), it is left out where it is thinner than `LayerEdge` (cm), and `LayerLifts` (cm) holds it off the mesh. It is shaded as the engine's Single Layer Water, like the loose liquid. On a procedural mesh of the engine's
(`UProceduralMeshComponent`) the engine, 5.8, doesn't count what is laid over it for the passes the mesh is drawn in, and the layer is seen only while other such water is in the picture; static and skeletal meshes have no such trouble.

What a liquid leaves on skin it has lain on is a film in its own look (`CoatColour` and the numbers with it),
unless `bLeavesFilm` of its description is off. At its edge a liquid thins out to its film, and one that leaves none
to nothing; one that leaves none itself, on skin that something else shows as wet, thins out to a film with `bOnFilm`
on (a pool sets that on what comes up out of it). The film of the plugin's own liquids is painted, on the graphics
chip, into a map over the mesh's own texture space: it lies where the liquid lay, to a couple of millimetres
(`soma.WetTexel`), and keeps up to four liquids apart on somebody's skin. Of all the liquids that a level has, up to
sixteen are painted in one frame: those that lie against somebody's skin just then, however many had come up before them.

**Somebody of several meshes** (a body, and a head or hands that are meshes of their own) is wetted as if they were one: liquid runs from the one on to the other,
what lies on the one by where they meet wets the other as far as it reaches, and all of them go by the same four liquids, so that each looks the same on both sides. Nobody has to say which
meshes those are or where they meet: they are all that the actor shows and doesn't wear, and one goes on where another lies beside it and faces the same way
(`soma.FluidFilmCrosses`, 1; 0: each is wetted by what lies on it alone, and the film ends in a line at a neck). Whether what is drawn on your own characters is one film can be had in numbers: set
`soma.FluidFilmSeams 1` before anything is wetted, and once a second the log says for each two meshes of somebody that meet how wet both are along the line between them, every half centimetre
(`film seam t=`): how far apart they are there on the average and at the most, at how many places the film is to be seen, and at how many of those on one side alone. Of two with no place at the edge of
one within 3 mm of the other, as they are made, it says so once, and no more: the film can still go over a gap wider than that.

**Materials that share their texture's places.** On many characters each material has the whole square of the texture to itself, so that a point of the chest and a point of a leg have the same place in it, or
the left and the right of a body share one half of a texture, mirrored: Epic's mannequins do both. The map then has a page for each, side by side in one texture, and the film is as fine there as on anybody. There is
nothing to set up; the meshes and their materials stay as they are. A page is as large as its part of the mesh asks for (`soma.WetTexel`), up to 2048 by 2048, and where all of them together would come to more than 48 MB they are made coarser; Epic's
Manny takes 16 MB in four, 4096 by 1024, as much as a map of one page of 2048 by 2048. When the map is made the log says how large it is, in how many pages, and how many of the mesh's materials show it. A small part whose place is taken (less than a tenth of the mesh, and less than 500 cm²: teeth in a
head) gets no page, and no film. `soma.FluidFilmPages 0`, set before anything is wetted, has one page for everything, as it was before 2026-12-26.

What can have no map: a mesh of which more than a twentieth has its place in the texture taken by another part of the same material that lies there the same way round, and any mesh below shader model 5. The film goes by the mesh's vertices there
(`soma.FluidFilmMap 0`: everywhere; on what is worn there is none then), and over a head that is a mesh of its own as a
coat that is wet where liquid has lain (`bWetByPlace`, on; off, the whole head alike, as wet as the share of it
that has been wetted), in the look of the liquid that lay on it last.

With materials of the game's own it is set with `SetLiquidFilm(Liquid, WetMaterial, WetOverMaterial)` (a spout's
`WetMaterial` and `WetOverMaterial` do it for the spout's liquid): the same two materials as a pool's, given the
same things (the red of the vertex colour; the scalar parameter `Wet`), and with none set a liquid added by a
thickness leaves nothing. Skin stays wet until `DryOff(Actor)` (no actor: every body); the liquid itself stays, and what of it still lies on them has them wet again a frame later.
`TakeOff(Actor)` takes that out of the world as well, and gives how much it was (cm3); `TakeOff(Actor, false)` only that, and they stay as wet as they are. A body that is to be rid of
every liquid at once, what lies on it as well: `USomaLiquids::CleanBody(Actor)`.

**A coat with a thickness: `CoatThick` (experimental).** The film changes the colour and the gloss of the skin and has no thickness. A viscous liquid such as glue lies 0.5 to 2 cm thick on somebody who has fallen into a pool of it, and loose liquid alone needs 10,000 to
20,000 particles for that. With `FSomaLiquidLook::CoatThick` above 0 the film of the liquid is drawn with a thickness instead: the mesh is drawn once more in the look of the loose liquid (`M_SomaLiquidThick`, as the mesh's overlay material), with each point moved outward by the thickness of the coat there.
The coat takes no particles and almost no work on the game thread. Of the presets, glue has one.

| Number | Meaning | Glue |
|---|---|---|
| `CoatThick` | Mean thickness of a fresh coat, cm. 0 (the default): a film only. | 1.3 |
| `CoatRuns` | How fast a coat of 1 cm runs down an upright wall, cm/s. The speed goes with the square of the thickness. | 1.8 |
| `CoatRests` | The share of the thickness that stays where it is and does not run off. | 0.36 |
| `CoatRoughnessThick`, `CoatShineThick` | Roughness and specular of the coat's surface. They replace `Roughness` and `Shine`, which apply to the loose liquid. A coat has ridges 1 to 2 cm wide, and at a roughness below 0.2 the highlight of a lamp on such a ridge is narrower than a pixel: the coat then looks like dull wax. | 0.28, 0.9 |

How it works: the surface of the mesh in its reference pose is divided into cells that are at least `soma.ThickCoatCell` (0.7 cm) apart, with runs laid out over them: paths down the surface, about one for every 95 cm² of skin, over which the coat is thicker.
In each tick a compute shader (`SomaThickCoat.usf`) moves liquid between neighbouring cells. The flow depends on the thickness and on the direction of gravity at the bone that moves the cell, so the runs change direction when somebody lies down or raises an arm.
A second pass writes the thickness into a volume texture over the reference pose (voxels of `soma.ThickCoatVoxel`, 0.6 cm), from which the material reads how far each point stands out. On a body the coat is up to 1.6 cm thicker in hollows (between fingers, in creases, where two pieces of a mannequin meet), as a viscous liquid fills them. A mesh counts as cloth if a third of its surface has the other side of the cloth within 7 mm behind it: both sides of it get the mean thickness of the two, and within 1.4 cm of a hem the coat gets thinner, so that a strip of cloth has a coat with a round edge. Where the surface of a pool crosses the skin the coat is drawn up into a collar.
The coat follows the film: where the film dries or is washed off, the coat gets thinner and disappears, and so do the runs over that place. A run that has lost the film under a third of its path fades within half a second, and starts again at the top of the path if there is still a coat there.

**When a coat is laid out.** Dividing a mesh into cells takes 1.5 to 3.5 s on four cores that two games share, so it begins before the liquid reaches anybody: a `USomaFluidComponent` that contains such a liquid, or a pool of it in the same level, starts the layout for the body, the garments and the separate head of every character, at most 2 s after the character has entered the level.
Up to four background threads do the work. The game thread only reads the mesh, about 1 ms for each. The last twelve layouts are kept, and components with the same mesh share one, so a second character with the same body has a coat at once.
A character that touches the liquid earlier than that has the film alone until the layout is ready. In a level with a pool and without a `USomaFluidComponent`, the layout begins at the first touch; `USomaFluidComponent::Of(Pool)` at the start of play creates the component and avoids the delay.
`soma.ThickCoatAhead 0` switches the early layout off: a coat is then laid out for a mesh when the first of the liquid lies on it.

**Hard edges.** At a hard edge of a mesh several vertices lie in the same place and have different normals. The mannequin that comes with the engine (`TutorialTPP`) has 687 such places, for example down the front of the pelvis and along the inside of the legs. If each of these vertices moved along its own normal, the coat would open there and show a line of bare skin.
All vertices in one place that belong to the same piece of surface therefore move along one direction, so the coat stays closed. This direction is the mean of their normals if every triangle at that place faces it. At the hem of a thin cloth, where the outside and the lining meet and have opposite normals, no such mean exists, and the direction leads outward in the plane of the cloth.
The places are found when the coat is laid out, in every level of detail of the mesh, and the log states how many there are ("places at creases of the mesh"). Their directions are stored in a small texture, in which the vertex shader finds a vertex by its position in the reference pose, and on a mesh that its bones do not move, such as cloth, also by its texture coordinate. The shader searches once for each vertex, and at least three quarters of the texture are empty, which keeps the search short. A mesh without such places is drawn as it would be without this step, and has no additional cost.
What turns a direction depends on what moves the mesh. On a mesh that its bones move, the two bones with the largest skin weights at that place turn it, and the game thread writes the rotations of the bones into a second small texture in every frame in which the pose has changed. On a mesh that a cloth simulation or other code moves, the direction is stored along the tangent, the binormal and the normal of each vertex, and turns with them. The game has to update the normals and tangents of such a mesh in every frame. The coat of a vertex whose normal points into the cloth lies behind the cloth and is not visible: that happens if the normals are computed as the sum of the adjacent triangles' normals, because at a hem the outside and the lining cancel each other out in that sum.

**Cloth that is visible from both sides.** If one of the mesh's own materials is two-sided, the coat of the parts with that material is drawn on both sides of the triangles. This applies to a cloth of one layer, such as a flag, and to one of two layers in which the lining comes through the outside in places.
On such parts the coat stands out toward the camera, by at most 2 cm, and not along the normals of the vertices as it does on a body. The reason is that cloth folds more sharply than its triangles can follow. In a fold, the normal of a vertex can point toward the camera while one of its triangles shows its back. A coat that was moved along the normal was behind that triangle, and a strip of bare cloth was visible for a moment.
A vertex that moves toward the camera keeps its position in the picture. Each triangle of the coat therefore covers exactly the pixels of the triangle of cloth under it, and is in front of it. The lumps and runs of the coat look the same, because they come from the shading, but the outline of a fold is that of the cloth. Where the normal of a vertex points away from the camera the coat lies on the cloth.
A hem keeps its thick edge: there the coat leads outward in the plane of the cloth and leans by a fifth of its thickness toward the side that the camera sees.
On such parts the whole coat is also moved 8 mm toward the camera (`ThickNears` of `M_SomaLiquidThick`), because of an engine limit: Unreal renders the coat and the loose liquid as Single Layer Water, and where one such surface covers another, only the nearer one is drawn, with the opaque mesh behind it. Loose liquid that lies one particle deep on a thin coat would therefore show the bare cloth in place of the coat, as a dark patch. The 8 mm are for particles of about that size (`ParticleSize`); with 3 mm such patches were still visible.
On a body a coat of full thickness covers such liquid without that. Where the coat may only be thinner (`FSomaThickCoats::OnLays()`, below), it is moved toward the camera by the missing share of `ThickNears`: by 6.4 mm where a fifth of the thickness is permitted. Where no coat is permitted, as on a face, the film stays on the skin.
This displacement decides only which surface of liquid is in front. The material reads the depth of the opaque scene at each pixel, and leaves the coat out where something opaque, such as the cloth over a body or a hand in front of the cloth, is nearer to the camera than the coat would be without the displacement. On two-sided materials the first 3 mm are excepted from that, because the coat has to cover the back of its own cloth there.
`soma.ThickCoatSides 0` switches all of this off: the coat is then drawn on the outward side only, and stands out along the normals. The variable can be changed during play.

What closed hard edges, both sides and the displacement toward the camera cost together was measured on a Mac with an M2 Max (Metal), in a picture of about 1280 by 800, against a coat that has none of them. With a cloth mesh that lies close to a body the graphics chip takes 0.17 ms (± 0.04) longer. With a wide one there is no measurable difference. The time of a whole frame is the same in both cases.
Most of the additional time is the search for hard edges in the vertex shader. In a picture much larger than 1280 by 800 it takes 0.20 ms with the close cloth mesh (timed with a trial version of the shader). Drawing the second side of the cloth had no measurable cost (0.01 ms less, ± 0.08, with an earlier version and the wide cloth mesh).

The coat is visual only. Nothing collides with it, and the functions that measure how much of somebody is covered (`GetWetShare`, `GetFilm`) return the same as without it. It exists only where there is a renderer with shader model 5 or higher.

To keep it off parts of a character, a face for example, add a listener to `FSomaThickCoats::OnLays()` (`SomaThickCoats.h`). It gets the vertices of the mesh when the coat is laid out, and lowers the permitted share of the thickness for each of them. Where that share is between 0 and 1 the coat is thinner and even, without runs.
Because the layout begins early, it can come before a listener knows whose mesh it is. The listeners are therefore asked again about 512 of the vertices, up to twice a second while nothing thick lies on the mesh and once more at the first touch. If an answer has changed, the coat is laid out anew. A listener has to give the same answer for the same mesh and vertices as long as nothing about the character changes.
`soma.FluidThickCoat 0` switches all such coats off at any time, and `CoatThick` 0 in a liquid's look switches it off for that liquid.

One coat takes about 25 MB of graphics memory on a body 1.8 m tall, most of it for the volume texture (40 MB on `TutorialTPP`, whose arms are stretched out in the reference pose), and a cloth mesh over it 10 MB (if it lies close to the body) to 30 MB (if it is wide) more. That memory is in use from the first touch until 30 s after the last of the liquid has gone from the mesh; the log states the amount when it is taken. A layout takes 5 to 12 MB of main memory. `soma.ThickCoatTrace 1` logs twice a second how thick each coat is and how much of the game thread it takes, and the statistic `SomaThickCoat` of `stat gpu` shows the time of the compute shaders on the graphics chip.
Larger values of `soma.ThickCoatCell` and `soma.ThickCoatVoxel`, set before a coat is laid out, make it coarser and cheaper.

**Which way it falls** (`Gravity`, experimental, since 2026-12-26; 0/0/-980 cm/s2 as it comes): for liquid whose gravity is turned, or weaker, as that which flies out of a pool on its side. It may change from one frame to the next, and holds for all of a component's liquid, so give such liquid a component of its own (`bByItself`).

**Liquid that is held together and moved: a pull (experimental, since 2026-12-24, C++).** What draws liquid to a place besides
its weight, as magnets draw a magnetic liquid (`FSomaFluidPull`, `SomaFluidPull.h`): it gathers round the pull's rods and goes
where they go. One ball for a rod makes it an orb, the bones of an animal the animal, somebody's legs a coat that closes over them, and a
slack pull a flat lens that stays together. It is one more force, the same for every particle; all else the liquid does because it
is the liquid it is. A creature made of liquid is this and something that says each frame where the rods are. (`title`, a scene of `SomaLiquidLab`, is an example: letters of liquid whose rods go where their own liquid goes, and whose pulls fade bit by bit.)

```cpp
// A creature's own liquid is a component of its own: all liquid in one has one size of particle.
Own = CreateDefaultSubobject<USomaFluidComponent>(TEXT("Own"));
Own->bByItself = true;                       // not the world's loose liquid: Of() passes it over (set it before it is registered)
Own->ParticleSize = 1.f;                     // 11.5 litres are 11,500 particles so, and 53,000 at 0.6 cm
Own->MostParticles = 12000;

const int32 Which = Own->AddLiquidOf(Its);   // an FSomaLiquid with a name of its own
Own->Pour(Which, At, FVector::ZeroVector, 11500.f);
FSomaFluidPull Pull;
Pull.SetOnNone();
Pull.SetOn(Which);                           // which liquids it draws, by their numbers in this component
const int32 Number = Own->AddPull(Pull);

// Each frame, before the component ticks (an actor's own tick is; its tick group: TG_PostUpdateWork, when the body lies as it is drawn).
// (FVector3f, all four; the widths are float)
Pull.Rods = { { FVector3f(A), FVector3f(B), FVector3f(GoesA), FVector3f(GoesB), WideA, WideB } };   // the world: where its ends are at the end of this frame, how each goes (cm/s)
Pull.Worth = 450.f * WideA * WideA;                            // an orb; 1.75 times that square: a lens 3 cm high
Own->SetPull(Number, Pull);
const float Holds = Own->GetPulled(Number, &Middle, &Going);   // cm3, where the middle of it is, and how that goes: as the last steps left it
Own->TakePulled(Number, 700.f);                                // so much of it is gone at the next tick, the innermost first
Own->RemovePull(Number);                                       // what it held is loose liquid from then on
```

| `FSomaFluidPull` | | |
|---|---|---|
| `Rods` | none | `A`, `B` (one place: a ball), `GoesA`, `GoesB`, and `WideA`, `WideB`: how thick the liquid is to lie round it (cm from its axis). Each particle is drawn to the rod it is nearest to for how wide that is. |
| `Worth` | 88,000 cm2/s2 | How hard: what it is worth to the liquid to come from a rod's surface to its axis (980 times so many cm of falling). |
| `Most` | 12,000 cm/s2 | Never harder than this. |
| `Drag` | 12 /s | How the liquid's going is brought to that of the rods. |
| `Carries` | 0 | How much of its weight is carried, 0 to 1. |
| `Loses` | 4 | What is further from every rod than so many times how wide it is, is let go of. |
| `bHolds` | on | **Experimental, since 2026-12-28.** Off: the pull is a force and nothing else, like a gravity that points to the rods. What it pulls on is loose liquid all the same: it dries up, goes into pools and down drains, makes room, and `TakeWhere`, `ClearWhere` and `Dry` take it out. `GetPulled` and `TakePulled` find nothing in it. The columns of liquid above have it off, for they take their drops back themselves. |
| `bToItsMiddle` | off | **Experimental, since 2026-12-25.** It has no place of its own, and draws what it holds toward the middle of that, reckoned afresh in each step: it moves none of it anywhere and holds it together as a skin would that is round it. One rod, a ball as large as the blob is, put where its middle is at first; from then on it goes along by itself. What it holds has to be a liquid that nothing else pulls on (`AddApart`). `USomaBlobComponent` is one, and below is what it can do and what it costs. |

**Lead it by its own time.** In a frame that is too long for its steps the liquid goes on for less than the frame took. Move the rods by `Own->GoesFor(DeltaTime)`
and not by `DeltaTime`, and say how fast they go by that too. A heart that goes for the whole frame runs ahead of its body, and leaves a part of that behind with every
hop: at 15 frames a second one of 11.5 litres has 3.9 left after 19 s of hopping, and 11.0 after 14 s when it goes by its liquid's time.

What a pull holds (`bHolds`) does not dry up, is not cleared away to make room, goes into no pool it lies in and down no drain it passes over. What it does to a
body, it does as any liquid does: it wets, slips and sticks by its numbers.
It costs next to nothing beside the liquid itself: a few sums for each particle that is pulled, in each step.

**What it pushes with (experimental): `bPushes`** (on). What the liquid loses in speed and in direction at something
solid is what it pushes that with. It is worked out for each part of a body and for each thing by itself, and goes

- **to a character** (`bPushesBodies`, on): to that part of it as physics has it, where physics moves it: somebody who has gone limp. A body that only follows its animation gets nothing by itself: the game is told ("What it tells
  the game");
- **to things that physics moves** (`bPushesThings`, on): a ball, a crate;
- **to whoever listens** (`OnPushed`, below). As long as anybody does, whatever can move is told of, whether physics moves
  it or the game does: a door, a wheel that a jet is to turn, a character with a body of the game's own.

It goes by how much of the liquid there is, how heavy it is and how fast it comes, and by nothing else: nothing in it
knows a thrown orb from a jet, or a jet from a trickle. On a body of 68 kg that stands on its own legs and keeps its balance by them:

| What strikes it on the chest, at 6 m/s | What it gets | What it does |
|---|---|---|
| A litre of glue in one blob | 8 kg m/s | Next to nothing. |
| Half a litre of quicksilver (`Density` 13.5) | 30 kg m/s | It reels a little. |
| A litre of it | 55 kg m/s | It reels hard, and keeps its feet. |
| A jet of water, 2.5 litres a second | 15 N | Nothing. |
| The same of quicksilver | 200 N | It reels as the jet begins, and then stands against it. |

**What a part can't take goes on into the one behind it.** A part takes no more of a blow than brings it, and what goes along with it, to the speed the liquid came at: a hand doesn't stop an orb.
What is left goes on the same way into whatever part of the body the struck one would run into within that frame, by the same measure, and from that into the next: an arm that hangs at
somebody's side is driven into their ribs. An arm that is held out has nothing behind it, and is swept aside.
`soma.PushGoesThrough 0` leaves it off, to compare.

**Jets of something heavy (the `Alabaster` preset) from 10 m off**, from a metre above the chest they strike. The newtons are the even part of a jet's push at its
most, what the legs are given to stand against; "reels" is how far the balance is thrown, where 1 is a fall. The first four leave the mouth at 12 m/s, in particles of
15 mm, the last two at 10.5 m/s, in particles of 30 mm:

| Litres a second | How thick | `Density` 2.7, as heavy as stone: the preset | `Density` 5.4 |
|---|---|---|---|
| 1.9 | 1.4 cm | 75 N; reels 0.1 | 150 N; reels 0.22 |
| 2.5 | 1.6 cm | 106 N; reels 0.11 | 208 N; reels 0.25 to 0.38 |
| 3.8 | 2 cm | 164 N; reels 0.18 | 328 N; reels 0.39 to 0.74 |
| 7.5 | 2.8 cm | 349 N; reels 0.38 to 0.55 | 613 N; reels 0.78 |
| 20 | 4.9 cm | 590 N; reels 0.93 | knocks it over |
| 40 | 7 cm | knocks it over | |

That is about 1.3 times what the liquid that comes in a second weighs times how fast it leaves the mouth. A stream that is to be as thick as an arm to look at and is not to
knock anybody over has `Hits` for that: with 0.3 the one of 40 litres pushes with 375 N and has the body reel by half, with 0.35 with 430 to 470 N and by two thirds, and it is as heavy as before where it lies. How thick
a jet is goes by the two numbers it is poured with: across it there is as much as leaves in a second over how far that gets in one. One that is to stay whole on its way wants to
be thicker than a particle: at 2.5 litres a second and more, with particles of 14 to 16 mm, it does for 10 m and most often for 16, and 20 to 40 litres in particles of 30 do for 16;
thinner, it comes apart into beads from 8 m on.

(From a small program with the plugin's own code, and not from a game.) How hard a liquid should hit is a
matter of taste as well, and that is what `Hits` of its description is for: a litre and a half of honey that comes at
6 m/s is no more than a slap, and with `Hits` 10 it floors the same body. It flies and lies as honey does either way.

**A coat is no blow.** A part of a body gives way to the liquid as soon as the liquid pushes it, but from one frame to the next, and what lies on the part goes by how it went a
frame ago. Struck by something heavy it is brought to that liquid's speed within the frame, and that is as it should be. With a thick coat on it that weighs more than the part, the same would have
the two change places in every frame, harder each time if the coat springs back. So a part that gets less than all of its push for more than a frame or two has a coat on
it, and goes a fifth of the way to the liquid's speed in each frame, until a second after the last of that; and what it then can't take doesn't go on into the part behind it. There is nothing to set.

`CoatWeighs` (0) is how much of the weight of what lies on a body it has to carry: as it comes a body feels what comes at it
or is dragged along it, and not its coat. None of all this is worked out while every bit of the liquid is slower than
`PushesFrom` (100 cm/s; a litre a second that comes at 100 cm/s pushes with one newton), nor with `bPushes` off, nor with
the first two off and nobody listening. It costs nothing then.

```cpp
// Somebody whose body is the game's own, and a door: the liquid says how hard, and the game does what it likes with that.
USomaFluidComponent* Loose = USomaFluidComponent::Of(World);
Loose->OnPushed.AddDynamic(this, &AMyGame::OnPushed);

void AMyGame::OnPushed(const FSomaLiquidPush& Push)   // (a UFUNCTION)
{
	// Push.Body, Push.Mesh, Push.Item: whose, which mesh, and which piece of a mesh of many instances.
	// Push.Impulse: what all of it got in this frame (kg cm/s); Push.Blow: how much of that was a blow.
	// Push.Bones, Push.Impulses: each part that was pushed and what it got, the one pushed hardest first.
	// Push.At, Push.Came: where that was, and how fast the liquid came at it (cm/s).
}
```

Where it stops: like all that the liquid tells, it is a frame old. What is solid to it as it is drawn (a mesh by its triangles) is not told of. What draws liquid together and moves it (`SetPull`) pushes nobody by that. Liquid that
is shut in between two things hands nothing on from the one to the other, and nothing floats in loose liquid. What lies
deeper than six particles on a part weighs on it, whatever `CoatWeighs` says. And a blow comes out harder the longer
a frame is: up to a quarter harder at 30 frames a second than at 60.

**What it tells the game.**

| | |
|---|---|
| `GetNumParticles()`, `GetParticleVolume()`, `GetLooseVolume()` | How many particles there are, how much liquid each stands for and how much is loose in all (cm3). |
| `GetNumAway()` | How many of those are at rest and put away, and cost nothing but their drawing ("Liquid at rest" below). |
| `GetWhere(OnBodies, OnThings, InAir)` | How many particles touch a character, how many something else that is solid, and how many neither: what is in the air, and what lies on other liquid (in a puddle most of it, though none of it flies). |
| `GetGone(IntoPools, ForRoom)` | How many have gone out of it since it began: into pools, and to make room. |
| `GetDrained()` | How many have gone down drains since it began. |
| `GetDried()` | How many have dried up since it began (`Dry`, `DriesIn`, and what sank away to make room). |
| `GetPatches(Patches, Across)` | What there is, cube by cube of the world ("Or by hand" above). |
| `GetWetShare(Actor)` | How much of a body's skin loose liquid has left wet (0 to 1). |
| `DryOff(Actor)`, `TakeOff(Actor)`, `Clear()` | Dries skin of what loose liquid left on it; the same, and takes away what lies on them; takes all the liquid away. |
| `GetParticles(At, Liquid)` (C++) | Where each particle is and which liquid it is of, for a game that draws them itself. It waits for the steps that are on the graphics chip, which can take most of a frame. |
| `ForEachIn(Box, Each)` (C++) | The particles in a box, as they were when the last steps began, a frame ago at most: nothing is waited for. For whoever looks for liquid round itself every so often, as hair does. |
| `GetTouched(Mesh)` (C++) | The vertices of a body's skin mesh, or of something worn, that liquid lay on in the last frame, and which liquid on each. |
| `FindTouch(Liquid, To, Within, Touch)` (C++, experimental) | The nearest place to a point where some of that liquid lies against something solid, as the last steps left it: where, which way that faces, how it goes, and whose skin, clothes or sheet it is (none: the level's, or a thing's). |
| `Stirs(Box, Speed, Within, But)` (C++, experimental) | Whether any liquid (but that one) that goes faster than so is in a box, or will be within so many seconds. |
| `OnBeforeSteps` (C++, experimental) | Said in each frame that there is any liquid, when all that the last steps left is known and before the next are taken: for whoever leads or watches some of it (`SetPull`, `GetPulled`, `FindTouch`). |
| `OnPushed` (an event) | It pushes a body or a thing with more than 5 N: said once for each of them in every frame that it does, with what each part got ("What it pushes with" above). |
| `GetCostMs()` | How long its work took in the last frame, on the game thread. |

**On the graphics chip (`soma.FluidGpu 1`, as it comes).** The liquid's steps and the skin drawn over it are worked
out by compute shaders of the plugin's own (`Plugins/SomaLiquid/Shaders/Private`, the module `SomaLiquidShaders`). The game
finds what is solid to the liquid and sends it with the steps; the chip takes them and draws that frame's liquid
from them; and what they leave is taken up at the next frame. So what a game is told of the liquid (what is wet, how
much lies where, grip, what sticks, eyes) is a frame old. `soma.FluidGpuWaits 1` waits for it within the frame,
which costs the game what the chip takes.

It has to have shader model 6. **It has been run on Metal** (an M2 Max, macOS), and on Vulkan only with the processor in
the graphics chip's place (Mesa's lavapipe on Linux, compared with the processor's own version in three scenes); nothing
of it has been tried on Direct3D 12, or on a graphics chip through Vulkan. Where nothing is rendered (a dedicated server, `-nullrhi`) and where there is no shader
model 6, the same steps are taken on the processor, and the log says once why: `the loose liquid is worked out on
the processor, which takes many times as long`. Where nothing is rendered no skin is made over it either, since nobody can see it; a test that looks
at that skin sets `soma.FluidSkinUnseen 1`. **Shaders that fail to compile** (another graphics interface,
another engine version) are the engine's to report: an editor build stops at its own shader-error message, and an
unattended run ends there. Started with `-dpcvars=r.AreShaderErrorsFatal=0` it goes on, and the liquid is worked
out on the processor then too. Send us what the message says. `soma.FluidGpuCheck <n>` takes one step
in every n frames both ways and writes how far apart they come out (`fluid check:`): a thousandth of a millimetre
here with 5000 particles, a few hundredths with 120,000.

**What it costs** goes by how many particles there are, not how many litres: `ParticleSize`, `MostParticles` and
`MostSteps` set it, and time grows a little more slowly than their number. Whole frames by the clock at 1600 by 900 on
an M2 Max laptop (30 graphics cores), nothing holding the frame rate back, one take alone, a character runs and turns under the streams; particles of 4 mm where nothing else is said, `MostSteps` 3, the picture set as below:

| Scene | Liquid on the average | Frames a second |
|---|---|---|
| The level of Epic's Game Animation Sample, twelve streams of four liquids over a character | 19,000 particles (1.2 litres) | 77 |
| | 36,000 (2.3) | 61 |
| | 60,000 (3.8) | 44 |
| | 82,000 (5.3) | 35 |
| the same, particles of 6 mm | 15,000 (3.3) | 80 |
| | 22,000 (4.7) | 70 |
| Five streams of five liquids over a character in two pieces of clothing | 18,000 (1.2) | 62 |
| | 32,000 (2.1) | 54 |
| | 44,000 (2.8) | 47 |
| A stone hall lit by torches, which takes 16 ms a frame with no liquid in it | 20,000 (1.3) | 44 |
| | 38,000 (2.4) | 39 |

All measurements in the table use level 2 for `sg.GlobalIlluminationQuality`, `sg.ReflectionQuality`, `sg.ShadowQuality` and `sg.PostProcessQuality`, and `r.AntiAliasingMethod 2`. Epic Games designed level 3 for 30 frames per second and level 2 for 60 frames per second. On the test machine, `r.AntiAliasingMethod 2` (temporal anti-aliasing with upscaling) is about 3 ms per frame faster than temporal super resolution and produces slightly rougher edges on fast-moving objects.

**Liquid at rest is put away (experimental, since 2026-12-25, on as it comes).** It is taken out of the simulation until somebody or something comes to it, and no time
passes for it meanwhile. Nothing has to be called. There are two kinds, each with a switch of its own on the world's `USomaFluidComponent`:

- `bRestsUnseen`, **what nobody sees**: what lies still, or pours on as it has poured for a while, once it has been well out of every player's view for a second and nobody
  is near it. It is back in the frame in which a view comes within a metre and a half of it, so a pour runs before it is seen.
- `bRestsSeen`, **what lies still, seen or not**: a puddle, a pool, what has run down a wall, once its edge has gone nowhere faster than 3 mm a second for two seconds, and
  none of it has flowed faster than a centimetre a second. It is drawn on as it lies. A splash of water gets there in about six seconds, honey in seven, oil in twelve, a
  pool as soon as its ripples are gone.

It is back, as it was, before anything can come of it that it was away:

| When | |
|---|---|
| it may be seen, and does not lie still | Each player's camera counts, to a metre and a half outside its picture. What a wall hides counts as seen if it would be in the picture without the wall, unless your game says that it can't be: `OnMaySee`, below. |
| somebody is near it | A character, half a metre off, or as far as they go in a fifth of a second; whoever says so for a place (`Wake`: something of yours that gets wet or drinks), at once; a pull; a mesh of the game's own that is solid to it (above). |
| something solid beside it moves, or comes to it | A door, a lift, a crate, a limp body. What goes out of the game without having moved is no reason while nobody sees it (the floor of a part of the level that is streamed out): the liquid waits, and lies on that floor when it is there again. |
| other liquid comes to it | A gob that is thrown there, a stream that is turned to it, a drop that falls on it. |
| a drain is added or taken away, a spout that pours into it is changed, moved or turned off, or the gravity is changed, or the numbers of a liquid that it has some of | |
| you say so: `Wake(Box)` | For somebody of yours whom the liquid cannot know of and who is to find it awake. It holds for a second: say it again while they are there. |

It goes and comes by whole pieces, all that lies or hangs together. A spout that pours into one that is away waits with it (one of your own
that pours by `Pour`: ask `IsPourAway`). `GetNumAway()` is how many particles are away; everything else that counts, finds or
takes away liquid takes them in (`GetNumParticles`, `GetLooseVolume`, `GetParticles`, `Clear`, `ClearLiquid`, `DryLoose`, `DriesIn`).

**How much may lie about.** What rests counts toward `MostParticles` like what moves, and goes first when room is needed. With `MostAtRest` (0 as it comes) so many
particles at rest do not count: puddles stay where they are while new liquid comes. When somebody comes to them they are worked out again, and until they rest once
more there may be as many as both numbers together: nothing goes to make room for that. **A budget of your own should go by `GetNumParticles() - GetNumAway()`:** that
is what is worked out, and what it costs goes by it. (`USomaFluidBudgetComponent` does, with `MostInSight`.)

```cpp
// A game that knows which of its rooms can be seen from where says what its walls hide. It is asked in every frame, for each piece of liquid
// that would be in the picture without them. Say yes when in doubt: what is seen while this says no is not there. The box can be much larger than
// your level if a drop has been flung out of it: a listener that goes over the box in steps cuts it to the level first. (C++.)
USomaFluidComponent::Of(World)->OnMaySee.BindWeakLambda(this, [this](const FBox& Box) { return Rooms.MaySee(CameraAt, Box); });
```

What to know of it: a basin that fills or empties slowly (less than a fiftieth of it a second) stops where it is while nobody looks; what
drips, creeps on, or has a loose thing lying in it stays awake; where a stream pours into a pool that is seen, all of that pool stays awake; a shadow or a light that liquid out of the picture
throws into it goes with it; a second camera that draws into a texture is no player's view (`Wake` what it looks at); and with reflections that are
traced by rays what nobody sees is not put away. Off: the two switches, at any time (all of it is back in the next frame), or `soma.FluidAway 0` for both and `soma.FluidStill 0` for what is seen.

On the processor (`soma.FluidGpu 0`) a step takes about nine times as long: 167 ms against 18 with 123,000 particles.

Console variables: `soma.FluidTrace 1` writes once a second how much liquid there is, where it lies and what
its work took (`fluid t=`, and `fluids t=` for each part of it and the whole frame by the clock; the one on the pressure ends in how many times
some of the liquid was `shut in with no way out`: poured into the inside of a wall or a step, or into a full tank whose lid presses. It
throws nothing about, but costs all the rounds there are, so pour where there is room), and for each
body and thing it pushed, how hard (`fluidf t=`: the most newtons that went on, and all that was a blow);
`soma.FluidMostSteps <n>` is `MostSteps` for the whole world whatever its component says (0: as that says; a component that asks for a single step keeps that);
`soma.FluidMayBeQuick <share>` is `MayBeQuick` for the whole world (-1: as each component says; 0: the quickest decides, as before 2026-12-27);
`soma.FluidMayLag <share>` is `MayLag` for the whole world (-1: as each component says; 0: slow liquid takes the step);
`soma.FluidStepRate <n>` takes n steps a second at the least, for trying;
`soma.FluidRoom` (1) is what of a body's skin, of what it wears and of a drawn cloth the liquid looks at: what a drop is near (0: all that is in one box round all of the
liquid, which gives the same and costs more; 2: that too, and the trace says what 1 would have missed, `fluidr t=`);
`soma.FluidSpeaks` (0.35) is how many of a skin's, a garment's and a drawn cloth's points say where it is, for a mesh is often much finer than a liquid
can tell: of those that face about the same way no two lie closer together than this share of what one speaks for, which is twice the liquid's `ParticleSize`.
The coarser the liquid, the fewer (0: all of them, which costs the graphics chip more; marks on the skin and what touches it go by all of them either way);
`soma.FluidBetween` (1) leaves out the places between a skin's or a garment's vertices that speak for nothing (0: they are looked at in every tick, as until 2026-12-26);
`soma.FluidHangs` (1) looks for cloth that hangs far from its bones where it hung last (0: as far round its bones on every side as any of it has been, which has nearly all of it looked at for a few drops);
`soma.FluidUnder` (1) leaves out what is known to lie under something else that is drawn there (a plugin with bodies of its own says so, `GetUnder` and `SkinUnder`; 0: all of it is solid, as before 2026-12-25; the trace says
how many points it is, `fluidu t=`);
`soma.FluidTogether` (1) has what is solid to several components' liquid found side by side, for all of them as the first one ticks (0: for each by itself, one after the other; the same comes out);
`soma.FluidBeside` (1) has the game's thread wait for less of that: what stands in the level is looked for side by side as well, sorting and packing go on beside the rest of the tick, and skins that are only drawn are begun afterwards (0: as before; the same comes out);
`soma.FluidTakesBeside` (1), with `soma.FluidBeside`, has each liquid take over what the chip has left on whichever thread gathers for it (0: one after the other on the game's thread; the same comes out);
`soma.FluidFilmBeside` (1) has the vertices of a wetted mesh laid out for its film on another thread, which the drawing thread waits for (0: on the game's thread; the same comes out);
`soma.FluidSkinWaits` (-1: as each component says, `bWaitsForSkin`) is whether the game's thread waits until a skin and clothes that somebody else works out (`ISomaFluidSkinSource`) are there
for this frame where drops lie on them or something is washed off them (1), or goes by the last frame's, taken along by what moves them (0; 2: that too, and the trace says how far off they were, `fluidw t=`);
`soma.FluidGpu`, `soma.FluidGpuWaits`, `soma.FluidGpuCheck` as above, `soma.FluidGpuSkin 0` makes the skin on the
processor; `soma.FluidGpuParts 1` has `ProfileGPU` tell the parts of a step apart, and `soma.FluidGpuTimes 1` logs when each
piece of work was sent, begun and done; `soma.FluidGpuBeside 0` has several liquids of a level worked out one after the other on the chip, and not side by side (the same comes out, and it takes longer);
`soma.FluidCell` (1) is how fine the skin is worked out, as a share of the particles' spacing (0.25 to 2; 0.75 has twice
the triangles and looks no better). `SkinCell` on a component is the same for its liquid alone, on top of that: at its grain of 0.6 cm there is nothing to gain by it, but a
stream in a grain of 3 cm is drawn with steps and twists at 1, and as a smooth strand at 0.6, for a good twice the work of drawing it;
`soma.FluidBeads 1` draws a bead for each particle instead of the skin (2: both), for looking at the simulation itself;
`soma.FluidParts` and `soma.FluidEven` are for looking at how the skin is made; `soma.FluidFilmMap` and
`soma.WetTexel` are the film's map, `soma.FluidFilmPages` (1) is whether it has a page for each material where these share their texture's places, `soma.FluidFilmCrosses` (1) is whether it goes on from one mesh of somebody to the next, and `soma.FluidFilmSeams 1` logs how alike it is on both where they meet
("What you see", above); `soma.FluidThickCoat` (1) is whether a film may have a thickness, `soma.ThickCoatAhead` (1) is whether that coat is laid out before the liquid reaches a mesh, `soma.ThickCoatSides` (1) is whether it is drawn on the back of a mesh with a two-sided material as well, `soma.ThickCoatCell` (0.7 cm) and `soma.ThickCoatVoxel` (0.6 cm) are how fine it is, read when it is laid out for a mesh, and `soma.ThickCoatTrace 1` logs twice a second how thick each coat is (it is read
back from the graphics chip for that, so everything waits for it: for tests only). Two commands: `soma.Liquid` (above), and `soma.LiquidThrows <Honey, Water, Oil, ...> [cm ahead] [cm a second] [cm3]`, an orb across
the picture from left to right, to look at one. `soma.PushGoesThrough` (1): what a part of a body can't take of a blow goes on into the part it is driven against, an arm into the ribs.

## A blob in a skin: `USomaBlobComponent` (experimental)

**Experimental, since 2026-12-25.** Some liquid in a skin that holds it together, as a water balloon is. It lies on the floor as a ball that has sunk in a little, gives when it is touched, is pushed aside, flies whole when it is thrown, and bursts when
something presses in on it far enough: a foot that comes down on it, a wall that it is thrown at. Then what was in it is the world's loose liquid, and does what that does. Until then nobody is wet with it, nothing sticks to it, and it is counted as nobody's
glue or oil.

```cpp
#include "SomaBlobComponent.h"
#include "SomaLiquids.h"

// Half a litre of glue on the floor before a door. (Or add the component to an actor in the editor, where it is seen as it will lie.)
USomaBlobComponent* Blob = USomaBlobComponent::Put(Door, FloorBeforeIt, USomaLiquids::Preset(ESomaLiquidPreset::Glue), 0.5f);
Blob->OnBurst.AddDynamic(this, &AMyDoor::BlobBurst);              // (USomaBlobComponent* Blob, AActor* By, FVector At): on whose body; none: on the level, on a thing, or it was told to

Blob->Throw(From, FVector(600.0, 0.0, 200.0));                    // it flies from there, whole, and bursts on what it strikes
Blob->Burst();                                                    // or now, where it is
Blob->PutBack();                                                  // and there is a new one where it was put at first
```

| `USomaBlobComponent` | | |
|---|---|---|
| `Preset`, `Liquid`, `LiquidAsset` | glue | What is in it, as with a spout or a pool. |
| `Litres` | 0.5 | How much (0.05 to 4). Half a litre lies there 11 cm wide and 7 high, one 14 and 9, two 18 and 11. |
| `Tight` | 1 | How tight its skin is against the weight of what is in it: 0.25, as flat as a cushion; 4, as good as round. |
| `Gives` | 0.75 | How deep something can press into it before it bursts, as a share of the way to its middle. As it comes it can be nudged, pushed aside and dropped from a hand's breadth (it stays whole up to about 110 cm/s, and has burst at 150). 1: only `Burst` bursts it. |
| `bLookOfItsOwn`, `Look` | off | While it is whole it looks so, and not as its liquid does. |
| `WakesWithin` | 80 cm | How near somebody comes before it is liquid (below). For whoever is on the way there it is so much more as they go in a third of a second. |
| `bDraws` | on | It is drawn as it lies there. Off: draw something of your own (`GetMiddle`, `GetRadius`, `IsAwake`). |
| `PoursInto` | none | Into which loose liquid it goes: none, the world's. |

**What it costs.** While nobody is near, a blob is a picture of itself: a small mesh, no liquid, and a look round itself ten times a second (once a second where every player is thirty metres off). When somebody comes near, or a thing that moves, or liquid
that does, it is liquid in that same frame, in the same shape: as many particles as so much liquid has anywhere (half a litre: 980 of 8 mm, 2,000 of 6 mm). They count toward `MostParticles`: where there is no room for all of them it stays a picture, and
`GetWhyNot()` says so. A second after everybody has gone it is a picture again, wherever it has come to lie. The shape it has at rest is worked out once for all the blobs of that size, in the
background, by the liquid itself: some tenths of a second of one thread. Until then its picture is not seen, but the blob is there for whoever comes, in the shape that is reckoned for it.

What to know of it. There is no skin stretched over what goes into it, as rubber would be: a thin bar goes some way in before it bursts. On a slope it slides more than it rolls. Whatever has burst stays when the component goes; what is whole goes with it. It
may be put in and taken out at any time, and `Clear()` on its liquid takes it away too (`IsWhole()` is false then and so is `HasBurst()`: `PutBack()`). For a part of your own that is to have some liquid told from the rest for a while, as a blob does: `AddApart(Of, As)`
gives some a number of its own that looks as the liquid `Of` does, and `RemoveApart(Number)` makes all of it that liquid again; `PourAt(Liquid, Places, Velocities, bAllOrNone)` puts a whole shape of it down at once. (C++, experimental.)

## Anything solid that melts: `USomaMeltComponent` (experimental)

**Experimental, since 2026-12-26.** A mesh of a level that turns into liquid: a slab of its floor, a door, a chair, a pillar. Until it is told to it is what it was, with its own material and its own collision, and costs nothing. Then the shape that
it had is filled with liquid, and that is drawn with the thing's own look, stone with its joints, wood with its grain, which runs, folds and is drawn out as the liquid goes. Where nothing has moved yet nobody can tell the two apart.

```cpp
#include "SomaMeltComponent.h"

USomaMeltComponent* Melt = USomaMeltComponent::PutOn(Door->GetStaticMeshComponent());      // or Add Component, "Soma Melt", on the actor
Melt->OnLiquid.AddDynamic(this, &AMyDoor::IsLiquid);                    // (USomaMeltComponent* Melt): the first picture without the door

Melt->StandBy();          // somebody is near: it may come to that soon. All that takes time is done, a little in each frame
Melt->Melt();             // it melts
Melt->Harden(0.5f);       // it sets where it has run to, within half a second, and looks like stone or wood again
Melt->PutBack();          // it is the door again
```

| `USomaMeltComponent` | | |
|---|---|---|
| `Thing` | the mesh it hangs on, or the actor's first | What melts. From code: `SetThing(Mesh)`. |
| `Shape`, `Thick`, `Under`, `Lower` | `Mesh` | What of it becomes liquid: what its triangles enclose, or (`Box`) the box that it fits into, so many cm thick from its upper side down. A slab of a floor, and whatever is a plain sheet with nothing inside, is a `Box`. |
| `Preset`, `Liquid`, `LiquidAsset` | `Cheese` | What it melts into: how it moves, that is. Cheese hangs in strings; honey runs, water falls apart. |
| `bLooksOfLiquid` | off | It looks as that liquid does from the first, and not as the thing did: a door that turns into honey. |
| `Grain`, `MostParticles` | 2.5 cm, 10,000 | How coarse it is. Half as much is eight times as many particles; a thing that would take more than the most is made of larger ones. |
| `SoftensIn` | 1 s | From as stiff as wax to as thick as its liquid. 0: liquid at once. |
| `Spreads` | 0 | It melts on from one place, `MeltFrom(At)`, at so many cm a second, and what has not melted yet stands as it stood. For what is tall: a door melted all at once has fallen in on itself after half a second; at 95 cm/s from where a hand touched it one 1 m by 2 m opens after a second, and is all liquid after two. Its collision goes once three quarters of it have. 0: all of it at once, which is what a floor wants, and a chair with somebody on it. |
| `Settles` | 0 s | What it lies in is there already, as the pit under a floor: so long it comes to rest in that, out of sight, while it stands by. |
| `bGivesWay` | on | Its collision goes as it begins to melt. Whoever sat on it falls. |
| `Rough`, `RoughMolten`, `DarkMolten`, `ReliefMolten`, `JointsDeep` | 0.85, 0.6, 0.9, 0.45, 5 cm | How it looks solid and molten: what has not moved is as dry as ever, what has gone looks wet. Dark stone with a `RoughMolten` of 0.3 flares up in gold wherever a lamp stands behind it. |
| `LightMolten` | 0.2 | How light what has come out of it is at the least: on somebody's legs, as a splash, and as the coat that it leaves. Dark stone is black there, for it is seen from the side and not by the light from above. 0: as dark as the thing. |
| `Likely` | grey stone | Its colour all over until its photographs tell, some ten pictures after they were taken, for what splashes out of it before that. |
| `Material` | the plugin's | A material of your own to draw it in, in place of `M_SomaLiquidMelted`. It is told the same photographs and numbers by the same names, so begin with a copy of that one. |
| `bLeavesFilm` | on | It leaves a coat on whoever has been in it, of the colour that the thing has all over (`GetTone`). |
| `bFromAbove`, `PointsACm`, `MostPoints`, `Around`, `Neighbours` | off, 8, 1024 | The photographs that its look is made of: from its six sides, or only from above, which is enough for a floor. |
| `Freezes` | 1 | How readily cold sets it (`USomaColds`, above), for as long as it is loose. What has been told to set stays so: cold is seen on it as frost, and goes again. |
| `bSticky` | off | On: what stays of it on a body is as sticky as that liquid is (`Sticks`). Off: it only weighs and shows there. |
| `bStays` | on | What it has melted into stays where it has run to. Off: it is loose liquid like any other, and a level's budget (`USomaFluidBudgetComponent`) has it dry up. |
| `Passes` | none | What else doesn't stop its liquid, besides the thing itself: a frame that a door fills, a slab that bears others. |

**How it comes to look like the thing.** As it stands by, or melts, the thing is photographed for a few frames, by itself and without any light on it: colour, roughness, relief, and how deep its joints are where its material draws them under the
mesh's own face. Each particle knows where in the thing it was, so each point of the liquid's skin is painted with what was seen there, and what has not gone from its place is lit, shaded and cut by its joints as the thing was. What none
of the pictures sees (the inside of a bowl from the side) is painted with what is nearest. The photographs need a renderer; without one it melts all the same. They are kept for as long as the thing is there, and take some 23 bytes a point with their smaller versions:
up to 147 MB of the graphics chip's memory for a thing with six sides, up to 25 for one that is only seen from above. With half of `MostPoints` it is a quarter of that.

**When it is told matters.** `Melt()` without `StandBy()` before it: the thing stands for a frame or two more while its liquid is made. With it, some ten frames ahead, the liquid is there in the very frame, which is what a floor needs that is to
give under a foot. While it stands by it costs nothing, and what stands free doesn't sink into itself: it is set, just as the thing stands, until it is told. If the thing has been moved meanwhile, all of it is made once more.

**What it needs of you.** Something for the liquid to lie on: a door melts onto the floor under it by itself, a slab of a floor needs a pit. And triangles that enclose something. They are the mesh's complex collision, and where it has none, what is
drawn of it: in a packaged game that is there only of a mesh with *Allow CPU Access*. With neither, what melts is the box round the thing, and the log says so. What of it stands in something else that is solid, as a door's edge does in its frame, is left
out, for it was never seen there. Who sets it off, and what for, is the game's business. Its liquid is one of its own beside the level's
(`GetFluid()`, `bByItself`): it wets, sticks, freezes and is told of as all liquid is, but doesn't run together with the level's. How far it is: `GetMelted()` and `GetSoftness()` (0 to 1 each), `IsMolten()`, `IsHard()`.

**Part of a liquid set.** `USomaFluidComponent::SetAll(Liquid, For)` sets all of one of its liquids for so many seconds (below 0: for good; 0: it thaws), `SetWhere(Liquid, For, Which)` what of it lies where a function of yours says so, both without any cold; `HasSet()` tells whether anything is
set, `GetSet(OutPlaces)` where. That is how `Harden` and `Spreads` do it, and anything else can: a wall of wax that softens where a torch comes near. `ClearWhere(Liquid, Which)` takes what lies there out of the world, set or not: what has run up somebody and set
round them stands there in their shape once they are gone, unless it goes with them (`USomaMeltComponent::ClearWhere(Which)` does it for a thing that has melted, and has it drawn anew). `TakeWhere(Which)` (new) does the same for all of its liquids and asks by how each particle goes as well: drops that fall into something else,
which takes them in.
What of that somebody has on their hands as it sets would hang in the air once they draw them out of it, and so would drops on their way: `LeaveLiquid(Which, For)`, called from `OnHard`, leaves it liquid for so many seconds more, and it runs off and sets below.
`USomaMeltComponent::StayLiquid(Which)` leaves a hole in a thing that sets: whatever of the liquid lies where your function returns true stays liquid when `Harden` sets the rest, for example round an object that is still in there. If the liquid has set already, it is liquid again in that place. Called with `nullptr` the hole sets as well, as it lies then. The thing is drawn as set all over, so the surface in the hole looks dry.
While the hole flows, all of the thing's liquid is computed, including what has set. `USomaMeltComponent::LetLie()` ends that: the hole stays as it lies at that moment and is only drawn, and the whole thing costs as little as one that has set all over. Nothing moves the liquid in the hole any more, and characters fall through it as before. Drops in the air or on a body would hang there, so remove those first (`ClearWhere`). After another `StayLiquid` the hole flows again.

### To stand on liquid that has set: `USomaFluidFootingComponent`

What has set, by cold or because it was told to (`Harden`, `USomaFluidComponent::SetAll`), is solid to other liquid of its own and to nobody else. A frozen puddle needs nothing more: the floor bears whoever treads on it. Where there is depth
under it, a tub that has frozen, a floor that is stone again, this bears them.

```cpp
USomaFluidFootingComponent* Firm = NewObject<USomaFluidFootingComponent>(Tub);
Firm->Fluid = Melt->GetFluid();      // none: the level's own liquid
Firm->RegisterComponent();
```

It lays boxes over what has set, as few as cover it, as high as it is, solid to all that a floor is solid to, and looks again a few times a second at the most while anything of it changes. It bears where half of a block of 10 cm has set
(`Block`, `Share`) at least 4 cm thick (`Thin`). Round whoever stands in it deeper than a step there is none (`Step`, `KeepsOff`), so nobody is thrown out of it as it sets; and round actors in `Spares` none however little of them is in it, for whoever something else bears meanwhile. With `Only` it bears no further than so from what it is attached to: what somebody carries out of a basin on their legs and leaves lying sets as well, round their feet. With `OnlyUnder` nothing higher over that than so bears anybody: what has run up somebody who stands in it is no step for whoever comes by. `GetFooting(At, Within, Height)` says whether it bears at a place.
A slab of 4.5 m2 came to 33 boxes. `soma.FootingTrace 1` tells of each look at it in the log.

## The film on somebody, as it is, on somebody else: `USomaFilmCopy` (experimental)

`USomaFilmCopy::Take(Mesh)` keeps what lies on a mesh at that moment: how wet each place is, and with which of up to four liquids. `ShowOn(Other)` draws it on another mesh of the same asset, where it stays as it is: for a likeness of a character that goes on without them. A mesh that liquid comes to by itself (one that the
world's loose liquid wets) is not for `ShowOn`: it has a film of its own. It is a picture as large as the film has, about 16 MB for all of a body's skin, however many meshes show it, and goes with the last of them; `TakeOff(Mesh)` takes it off one. Nothing is kept in a run that draws nothing.

## In mirrors and in light by rays: `USomaLiquidMirrors` (experimental)

What a ray meets is not lit anew, and liquid needed something of its own for that. Loose liquid (`USomaFluidComponent`) has a skin that is made on the graphics chip and drawn
in the engine's water shading, and rays know neither: a body that ran with honey had none in the mirror, and a pool
(`USomaLiquidComponent`) was black there. `USomaLiquidMirrors`, a world subsystem as well, gives each of them near a camera a twin
that is on no screen and throws no shadow, and that rays meet: the same skin, from the same memory of the chip, or the same
surface, in a solid look made of the liquid's own numbers (`M_SomaLiquidTwin`, `M_SomaLiquidTwinMixed`, `M_SomaLiquidTwinPool`). It
sees to every liquid of the plugin by itself, and without rays there is no twin.

```cpp
#include "SomaLiquidMirrors.h"

if (USomaLiquidMirrors* Mirrors = USomaLiquidMirrors::Of(this))    // none in a run that cannot trace rays
{
    Mirrors->bShows = false;                    // liquid is in mirrors as the engine has it, from the next picture on
    Mirrors->Within = 1500.f;                   // how near to a camera a liquid has a twin (cm; 2500 as it comes)
    Mirrors->SeenThrough = 1.f;                 // clear liquid that lies on something as well (0.5 as it comes: see below)
}
```

`USomaLiquidMirrors::GetWhyNot(this)` says why none is shown; `soma.LiquidMirrors 0` takes them out. Rays do not see through a
thing, and what a mirror shows of it is the same from wherever it is seen. So both are reckoned. What would be seen through the liquid
is something pale where it lies on that, a dim room where it hangs in the air, a stone floor under a pool (clear water in a black
trough is too light in a mirror). And a pool looks as it does from some way off, slantwise. Loose liquid that lies on something is
left out where more than `SeenThrough` of what is under it is seen through it: clear water, and any liquid where it has thinned
out to a film. In the air clear liquid is a pale grey. Not shown: the films that liquid leaves on a body, and a liquid whose skin
the processor makes (`soma.FluidGpu 0`). A solid material of your own on a liquid or a pool is shown as it is. A pool's own
surface is kept from the rays (`SetVisibleInRayTracing`) while it has a twin, and given back after. While a loose liquid has a twin
it gets a new skin in every tick, whether or not a camera has it in view: a stream behind somebody runs smoothly in the mirror before them.

## Metals where the engine has no mirrors: `USomaLiquidHall` (experimental)

A polished metal (`Metal`, `USomaLiquids::InMetal`) is nothing but what is round it. With Lumen's reflections, by rays or without, that is your level. Without them (`r.ReflectionMethod` 0 or 2, a low level of quality, a machine that can't do
them) all that the engine gives it is the level's sky light, the same from everywhere, and the lamps' glints. Out of doors that will do. In a dark hall it is grey plastic. For a level like that there is a hall of the plugin's own to mirror: a floor of
slabs under whatever is of metal, walls with pillars some metres off, a vault in the dark, and a little haze, all of it in the light of the lamps that truly burn near it, from where they truly are. So the bright places run over a body that turns as the real hall's would, and
a lamp that moves or goes out does so in the mirror too.

```cpp
#include "SomaLiquidHall.h"

if (USomaLiquidHall* Hall = USomaLiquidHall::Of(this))    // none in a run that draws nothing
{
    Hall->bShows = true;         // this level is a dark hall. Off as it comes, for under an open sky it would be wrong
    Hall->Bright = 1.f;          // how bright it is in them, against what the lamps would make of it
    Hall->Far = 700.f;           // how far off its walls stand (cm)
    Hall->Slab = 95.f;           // how large the slabs of its floor are (cm)
    Hall->Stone = 0.09f;         // how much of the light its stone throws back
    Hall->Haze = 0.004f;         // how much of the light a metre of its air throws aside
}
```

All else goes by itself: it comes where the engine's mirrors are missing and goes where they are there, also while the game runs (`IsSeen()`; `GetWhyNot(this)` says why it isn't there). `soma.LiquidHall 0` takes it out, and `1` shows it whether a level has asked
for it or not and beside the engine's mirrors too, to look at it: that is how to see it in a level that doesn't ask for it. The liquid itself has it, a pool and the skin of a creature (`M_SomaLiquidMetal`, `MetalPool`, `WornMetal`), in place of the sky light and of the look's own `Gleam`; frost on a metal is lit as before. It isn't the
real level: nothing of that is in it but its lamps, and nobody who stands before it. Each lamp in the engine's list for that piece of the picture costs one more look, at the points that show such a metal and nowhere else.

**For a material of your own** that is a mirror, too: a custom node that includes `/Plugin/SomaLiquid/Private/SomaLiquidHall.ush` and calls `SomaLiquidHall`, into what the material glows with, and one that calls `SomaLiquidHallLeaves`, into its colour
and its roughness, with the two numbers of the collection `MPC_SomaLiquidHall` (`USomaLiquidHall::Collection()`). The shader says what each of them is. (Why its colour: Unreal throws the sky light off everything that is lit and can't be told to leave out
one thing. With a material's ambient occlusion at 0 what it glows with is gone as well, where there is no bounced light: the engine lays both over that together.)

## Bodies of your own

**Experimental, C++.** By itself the liquid knows of a character what the engine knows: its skeletal mesh, with the physics asset that goes with it.

- **Whom it lies on.** Every skeletal mesh of a pawn that is to be seen (one that is hidden, by itself or with its actor, is let go of within half a second, and is dry when it comes back), and any other that carries the component tag `USomaFluidComponent::LiesOnTag` (on the mesh, or on its actor). The liquid poses such
  a mesh for itself, on the processor, at a coarse level of detail. The tag `PoursThroughTag` leaves a mesh out. Of a mesh, those parts are solid whose materials are opaque; and those with a mask too where they are most
  of it, as on Epic's mannequins (lashes and hair cards are masked as well, and nothing lies on them).
- **What it leaves on them** is a film in its own look where it has lain, painted by place. `GetWetShare(Actor)`, `DryOff(Actor)`.
- **What it pushes.** With `bPushesBodies`, those of the mesh's bodies that physics moves (a limp body, a physical animation) get what the liquid gives them. A body that only follows its animation is not
  moved; `OnPushed` and `OnOrbStruck` tell the game of all of them, by bone, for it to do something with it.
- **Something that washes** what lies on a body, a shower, a wave, a towel: `USomaLiquids::WashBody(Actor, By)` with a line that clean water comes down along (`FSomaLiquidWash`), and `CleanBody(Actor)`. For a waterfall or another flow of a liquid that is no particle liquid itself: `USomaFluidComponent::RunsOver(Actor, Liquid, By)`, which the columns with radial gravity call.

A plugin whose characters are more than that (a skin that is worked out by itself, clothes that are fitted, muscles, a sense of balance) has them known to the liquid without a change in it:

1. Derive from `USomaFluidComponent`, and from `USomaLiquidComponent` for pools, and override what your bodies have more of (the protected functions; each says what it is for): `FindSkins` (who is there; call the parent's as well, and everybody else is found as before), `MayLieOn` (whether somebody is one of those: say no to your own), `MovedFor` (how far
   a body was moved in a frame), `LimbsOf` and `PartsOf` (what of it is pushed, and who hears of it), `GetUnder` and `SkinUnder` (which points of a drawn mesh, and of a skin, lie under something else and are to be left out), `ShowsWetOn` (how wetness is shown on it), `TellGrip`, `Stick`, `TellEyes` and more; in a pool `FindBodies`,
   `TendBodies`, `SoakBodies`, `DripBodies`, `DrawBodies`. Several loose liquids look round side by side: `LimbsOf`, `PartsOf`, `GetLaidOut`, `GetUnder` and `SkinUnder`, and all of a skin source of your own (2.), are asked
   on other threads than the game's, by more than one liquid at once. The game's thread waits meanwhile, so read whatever you like of the engine there, but make and change nothing of it, and put a lock round what you keep of your own.
2. Give the liquid a skin of your own through `ISomaFluidSkinSource` (`SomaFluidSkinSource.h`; set `Keeps` in `GetRest` to whatever holds on to the points at rest, so that they may be read on another thread, `soma.FluidFilmBeside`): the points of a frame, the points at rest with what moves them, and where it was a frame ago; and who it belongs to through
   `FSomaFluidSkinOwner`. If it takes you a while to work out, begin it aside in `Begins`, and say in `GetLastMoved` what the last one was and by what it was moved: then the game's thread doesn't wait for it
   (experimental; `bWaitsForSkin` on the component has it wait all the same).
3. When your module starts: `USomaFluidComponent::SetClassToMake(YourClass::StaticClass())`, and the same for pools. From then on whoever asks for the liquid of a world gets yours, whatever plugin they are from.

Such a module reaches into the liquid's `Private` folder for the types that those functions pass (`PrivateIncludePaths` in its `Build.cs`): it goes with one version of the liquid, and is built with it.

## What has been run, and what has not

- **By itself** (`Tools/try.py`, on Linux, without a renderer, so by the processor's solver): 332 checks, all right with Unreal 5.8.4 and 5.9.0 (2026-12-31). `SomaFluidTextbook`, 23 of them: honey and water come to rest in a box; water 18 cm deep comes to rest after a stream has stirred it, at 40 frames a second with one step in each, and so does water in a shaft two particles wide; a few quick particles do not raise the number of steps, unless one of them could pass through something thin (`MayBeQuick`); a coat on a wall, a drawn-out drop, a ball shot at a wall and a thin stream go as the formulas for real liquids say, to within a tenth; and on rods as thick as a chest, a shin and a finger, and on a cloth, liquid is drawn as a layer where one fits, and as drops on the skin where it doesn't. `SomaBlobTest`, 108 (below). `SomaLiquidTry`, 95: the eleven liquids by their names and with their materials, and the positions from which the mixed materials read a look; half a litre
  each of water and of honey, poured, that comes to lie on the floor, the water run four times as far; a litre and a half, thrown, that moves a box of 10 kg by 20 cm and tells the game so, and which thing it was; a pool that takes in what is poured on it and lies
  smooth again after 8 s; honey that lies on somebody and wets their skin, is gone from them while they are hidden, and is dried off again; somebody drawn by masked materials alone; two litres thrown at somebody whom physics moves, the speed that gives them, and that the game is told whom it struck; a spout that lets out as
  much as it says, and a drain that takes it away; a pool and a spout with nothing set; water that runs down a landscape into its hollow; that what is pushed keeps its number while others come and go; what a pool and a spout
  show before play, and not in a game; and the map of the film on a mesh whose two materials, and whose left and right, have one place in the texture. And, since they came: that without a renderer it has no skin and goes the same way; a box that falls into deep water, into honey and into a pool that is too shallow, boxes that are shot into a pool and through an upright one, let go close by and far off, an oar, a ball that bursts out, dives in and slips out, what the surface does beside it, and somebody who falls in and
  bursts out (`USomaSplashComponent`); and what cold does (`USomaColds`): a pool of water and one of glue set and bear, one of oil only gets thicker, one that isn't to freeze stays as it is, water that falls on a floor sets as a heap and lies still, and all of it thaws; that water which no cold sets, told to be set for a second, runs on after it; that whoever hears of the ice can take the pool, or the loose liquid, away there and then, and a drain's number is nobody's in the next liquid; and that `Clear` leaves nothing of what was only just poured; that quicksilver is drawn as a solid metal, loose, in a pool and in an upright one, and water after it isn't; an upright pool of a gel that two poles press out: it lies
  round over them, four pictures after they are gone nothing shows that there were two, and a second and a half later it is flat (`USomaUprightPoolComponent`); and that a particle whose place or speed is not a number, has no end or is far too large is left out (`-Only=Wild`). `SomaRestsTest`, 54: liquid that has come to rest is put away,
  and is back as soon as something touches it, moves what it lies on, or asks. `SomaMeltTest`, 52: how much liquid a shape that melts is filled with, also one of many metres that is thin; a cone that melts, runs flat, sets, bears a block and stops water,
  melts once more and is put back as it was; a slab over a pit that is liquid in the frame in which it is told, and that cold sets; things that the game hides, puts back or melts again in between, and out of their own events; and the ground that bears somebody on what has set, and lets go of them once it is told to. The materials written anew on 5.8.4 (`Tools/try.py looks`).
  Eight of those of `SomaLiquidTry` are newer: an upright pool of water that is struck rings, and comes to rest; what flies out of one that keeps its drops falls back into it, and none of it lands on the floor; an oval one's edge; one that
  is set solid in the middle of a swing rests until it thaws; and whoever goes through one takes none of its drops along, and a jet shoots out where it closes behind them;
  a liquid told to be a polished metal, which moves as it did; what such a metal throws back in the dark; and a preset with a look of the game's own.
  Four of them came on 2026-12-28 and run alone with `-Only=Pulls`. Three are about pulls (`FSomaFluidPull`). Liquid in the reach of a pull stays in the air above a drain, while all other liquid dries up and is cleared away. With `FSomaFluidPull::bHolds` off a pull draws liquid just as hard, but the
  liquid counts as loose, and a drain and `ClearWhere` remove it. The last one is about `MayBeQuick`: of a frame of 100 ms, longer than its steps can cover, water is simulated for 97 ms, also if 8 quick drops come to it, and for 81 ms if 60 come.
  Seven more came on the same day and run alone with `-Only=Creases`. They test the thick coat along hard edges and hems, on meshes that the commandlet builds. On a beam with six flat sides, bent by 70 degrees with two bones, the coat has no gap at any of the 188 places where the sides meet; with each vertex moved along its own normal, the gap would be 1.41 times as wide as the coat is thick.
  On the same beam turned inside out the coat has no dent in the hollows. On a beam with a second piece close round it, which another bone moves, each edge turns with the bones of its own piece. A mesh with smooth normals has no table of such places at all. On a sheet without a thickness the coat of both sides goes round the edge. On a twisted strip of cloth with two layers, whose normals at the hem point in arbitrary directions, the coat has no gap, lies on both layers and reaches past the hem. The same holds if both layers lie beside each other in the texture and the texture coordinates of two vertices at one position differ by only 1/4096.
  Three more came on 2026-12-29 and run alone with `-Only=Films`: 5 mm of oil that are to look like 1 mm are seen into five times as far; the patches of a film's sheen cover as much of the floor as they are told to, however thin the film looks, while the coat on skin stays the oil's own; and a film that lies on a floor is drawn anew once its `Sheen` changes, its pattern as fine as `Patches` says.
  Three more came on 2026-12-30. Two of them run alone with `-Only=Waves`: a ring travels at 95 cm/s over water 60 cm deep and at 65 cm/s over water 5 cm deep, where real waves 60 cm long have 97 and 67 cm/s, and at 194 cm/s with a `WaveSpeed` of 200; and a dent of 4 cm in honey is 1.7 cm deep after one second and causes no ring. The third is part of the full run: poured water makes a pit 15 cm deep in a pool, which is the limit.
- **On a graphics chip against the processor** (`Tools/try.py chip --in`, 2026-12-25, in a larger project on a Mac with an M2 Max, Unreal 5.8.4): the 30 of `SomaLiquidTry` right with the liquid on the chip as well, and 152 steps taken both ways came out at most 0.00007 cm apart on average. (Cold came after that: it has yet to be run on a Mac.)
  The same in an empty project on Linux, with a processor in place of the chip (Vulkan, shader model 6): 30 right, 159 steps, less than 0.00001 cm apart on average, and no particle more than 0.001 cm.
  Cold in the same way there, in a game (2026-12-26): water and oil that were poured, cleared, set by word, frozen and thawed again, 228 steps, no particle more than 0.00002 cm apart.
- **In a new game with nothing else in it** (2026-12-25, Unreal 5.8.4, Epic's Blank template for C++, made by this guide alone): a pool in a basin, three spouts (two of the plugin's liquids, one that lies in the game's content as a file), a liquid of the game's
  own, an orb of marble against a crate that physics moves, an orb of glue against Epic's mannequin, who then wades through the pool, and honey poured onto a landscape. Played as the editor's program and as a packaged game (Development, shader model 6; 605 MB),
  both drawn with Vulkan by a processor in place of a graphics chip: the pictures of the two are the same to look at. And in the editor's own window, before play: pools and spouts put
  on actors with Add Component, changed and picked.
- **A blob in a skin** (`-run=SomaBlobTest`, 2026-12-25, 5.8.4 and 5.9.0, Linux, without a renderer): 27 checks each with particles of 6.3 and of 8 mm, at 60 and at 30 frames a second, all 108 right. It lies still and is a picture; what comes near wakes it, and it does not stir
  as it does (its middle goes 0.4 mm at the most); pushed at 40 cm/s it goes aside whole; a sole that comes down on it bursts it once it is well into it, and then all of it is glue like any other; thrown at 9 m/s it flies whole and bursts on the wall; let fall by 5 cm it
  stays whole, by 150 it bursts; two pushed into each other stay two; taken out, put back, and without room for it. Drawn, and worked out by the graphics chip's version of the solver, with a processor in place of a chip (Vulkan): in 503 steps, at rest, two beside each other and
  trodden on, no particle further than 0.003 mm from where the processor's version has it. **Not run** on a real graphics chip yet, nor with Metal.
- **A coat with a thickness** (`CoatThick`; 2026-12-28, 5.8.4, Linux, drawn with Vulkan by a processor in place of a graphics chip): a character falls into a pool of glue 14 cm deep, gets up and wades out of it, as a body mesh alone and with two different cloth meshes over it, filmed and looked at in stills;
  and the film and the coat copied onto another mesh (`USomaFilmCopy`). On the body the coat was 1.1 cm thick on average as the character got up, and 0.9 cm 5 s later. One coat took 0.03 to 0.07 ms of the game thread a frame on average there, with two games on four cores, and reading a mesh for it took 0.8 to 4.6 ms once.
  Laid out ahead, the coats of a body and of the larger cloth mesh were ready 2.5 s before the first foot was in the glue. It compiles for 5.9.0 without a warning, its shaders too.
  Hard edges, in the plugin's own lab: two mannequins with such edges (`TutorialTPP` and the one of Epic's Game Animation Sample) with glue all over them, walking and turning. In sixteen pictures of `TutorialTPP`, 6,918 pixels of the bare mesh were visible with each vertex moved along its own normal, and none are since vertices in one place have a common direction.
  The same with a film and a coat copied onto three more of these mannequins, two of which walked on, and with two mannequins whose coats begin in the same frame. Laying out the coat of `TutorialTPP` took 0.95 s, its table of 687 places included.
  Cloth: two cloth meshes with hems, a lining and two-sided materials, coated in a pool of glue, with the cloth in test colours and the camera going round them (14 pictures of 864 by 540 each). Before the changes of 2026-12-28 up to 9,558 pixels of a picture showed bare cloth. With the coat moved along the normals of the cloth, 26 of the 28 pictures had at most 2 such pixels, and two had 134 and 115 of them. Since the coat of cloth stands out toward the camera, 40 pictures from closer by, taken while the cloth moved, show 22 such pixels in all, against 668 with the coat along the normals.
  Timed on a Mac with an M2 Max (Metal, 1280 by 800; an earlier version of its material): the graphics chip took 0.27 ms a frame less with the coat than without it on a body mesh alone and 0.38 ms less with a wide cloth mesh over it, because the material of the coat replaces that of the film, and the difference on the game thread (0.14 ms more, ± 0.15) lies within the error of the measurement. **Not run:** Direct3D 12.
- **In a game** it has been in play since December 2026, on characters, on what they wear and as creatures made of it: on 5.8.4, on a Mac with an M2 Max (Metal), and drawn on Linux with Vulkan by a processor in
  place of a graphics chip, in a packaged game as well.
- **Not run:** Windows and Direct3D 12; a console; a game over a network (nothing of the liquid is replicated); more than one player on a screen. A new game on 5.9.0, or on a Mac, has not been drawn.

## Known gaps

- **A pool is a surface, not a volume** (`USomaLiquidComponent`). Nothing flows, pours or runs over an edge, and nothing splashes up out of it but what `USomaSplashComponent` throws; the level does not rise or sink by what is put in, nothing floats in it by itself, and its waves push nobody.
  It is stirred by what comes into it and leaves it at the surface, not by what moves wholly under it. A frame longer than a tenth of a second is taken as a tenth.
- **The loose liquid is experimental, and one graphics chip has run it** (`USomaFluidComponent`). Its steps and
  its skin are worked out on that chip, and only an M2 Max with Metal has done so. Vulkan has too, by a
  processor in place of a chip, in a packaged game as well ("What has been run", above): that it runs and is right, not how fast it is. Direct3D 12 has not been tried. What the game is told of the liquid is a frame old. Its cost grows with how many
  particles there are that are awake (see what it costs, in this guide). Nothing in it is finer than its particles (6 mm as it comes): a strand parts at
  about two of them, so honey lets itself down in a strand that parts as thick as a finger, where real honey
  thins to a hair; a film thinner than a third of one is no longer liquid but the wetness it leaves, which stays
  where it is and runs no further; and thin liquid that strikes something hard breaks into single particles.
  Ripples on water die down sooner than real ones: one as long as a hand within a second or two, where a real one goes on for many.
  Water as it comes has a quarter of real water's surface tension (`Coheres` 0.16, where 0.66 would be the true
  one). It does not soak into anything: it lies on what is worn as on
  anything solid, and leaves its film there as on skin; cloth that is wet hangs and clings as it did dry. It pushes what it runs into (`bPushes`,
  since 2026-12-24); what that leaves out stands with it in this guide, and nothing floats in it. It leaves no mark on a floor or a prop where it has lain and
  gone. The skin of a liquid casts no shadow, and it has none on the side where it lies against something solid:
  seen through glass, liquid that stands against the glass looks open. Where loose liquid stands deep against a
  wall, a pale band shows about a cm up the wall. Liquids do not mix: two that meet lie against each other, each
  in its own look (`bDrawnAsOne` runs the looks together where they meet; the liquids stay apart), and skin
  shows the film of the one that wetted it last. What comes up out of a pool is a liquid of its own beside a
  spout's of the same preset.
- **The wet film on skin is not in a mirror that is made with rays** (Lumen with hardware ray tracing; above, "In mirrors and in light by rays"). Loose liquid and pools are in it, by a solid twin (`USomaLiquidMirrors`), but not where most of
  what is seen is what lies behind: clear water on something, and any liquid that has thinned out to a film. So whoever honey was
  poured over is clean in the mirror once the honey has run off them. A mesh of your own in one of the liquid looks (Single Layer Water)
  has no twin and is black in it. The liquid itself does mirror what is round it.
- **Liquid does not stick things together, make a floor slippery or shut an eye by itself.** `Sticks` and `Slips` of a liquid say how much it would; what that does is for whoever has the bodies ("Bodies of your own").

## Changing it

- The loose liquid's solver, its version on the graphics chip, what makes it fast, what was tried and thrown out, and how to check a change to it: [LIQUID.md](LIQUID.md), beside this file. Read it before changing
  `SomaFluidSolver.cpp` or the shaders: the two are one method written twice and have to stay the same.
- `python3 Tools/try.py` after every change, and `python3 Tools/try.py chip` after one to a step or a shader, on a machine with a graphics chip; they say what is wrong. `python3 Tools/unity_names.py` before a new file goes in.
- If a tick uses the result of a task on another thread (`UE::Tasks::Launch`), let it use the result in the first frame in which the task is complete, and with a fixed time step (`FApp::UseFixedTimeStep()`: a test, a film) let it wait for the task. Otherwise the same test gives a different result in each run, depending on how
  busy the machine is. `FSomaWetMap::IsReady`, `USomaFluidFootingComponent::TickComponent`, `USomaMeltComponent` (`Readies`) and `FSomaBlobShape::IsAtRest` do this.
- The materials in `Content/Liquid` are written by code (`-run=SomaLiquidLooks`, `Source/SomaLiquidEditor/Private/SomaLiquidLooksCommandlet.cpp`): change them there, not in the editor.
- Its log lines come under the category `LogSomaLiquid`, those of its tests under `LogSomaLiquidTest`.
